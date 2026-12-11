/*
 * referee.c : MovingShortly safety referee for QNX 8.0.
 *
 * THIS FILE IS THE MEASUREMENT. Everything in sim/ (train, hazards, fake AI)
 * is scenery that only feeds it inputs. The number that matters is the
 * decision time measured here, on QNX, with ClockCycles(): from the moment
 * a detection arrives to the moment the reply is handed to the network.
 *
 * Listens on TCP port 5555 for lines:
 *     DET <seq> <type> <confidence 0-1> <distance_m> <speed_mps> <age_ms>
 *     HB  <seq>
 *     CFG <name> <value>        train physics and the decision budget
 *     MODE <RT|NORMAL>          real time or normal priority for the decider
 *     STRESS <ON|OFF>           start or stop the CPU hog program
 *     RESET, TICKSTATS          benchmark: start a clean run, report tick stats
 * and answers with:
 *     DEC <seq> <IGNORE|ALERT|SLOW|STOP> <decision_time_us> <reason> <MET|MISS> <time_to_impact_ms>
 *     WD  <FALLBACK|OK> [silent_ms]
 *     MODE ..., STRESS ...      confirmations
 *     TICK <ticks> <worst_tick_lateness_us>   every 5 seconds
 *
 * Three threads:
 *   receiver  (main thread, always top priority) reads the network and
 *             stamps every line with ClockCycles() the moment it arrives.
 *   decider   computes stopping distance and time to impact, decides,
 *             replies, and checks the reply against the budget.
 *             MODE switches only this thread and the ticker.
 *   ticker    a QNX timer pulse every 10 ms: watchdog and tick lateness.
 *
 * Every decision is printed and appended to decisions.csv in the current folder.
 *
 * Build:  qcc -Vgcc_ntox86_64 -o referee referee.c -lsocket
 * Run:    ./referee       (as root, with the hog program in the same folder)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <signal.h>
#include <spawn.h>
#include <time.h>
#include <unistd.h>
#include <pthread.h>
#include <sched.h>
#include <sys/wait.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <sys/neutrino.h>   /* QNX: channels, pulses, ClockCycles() */
#include <sys/syspage.h>    /* QNX: system page, gives the CPU clock rate */

#define PORT              5555
#define TICK_MS           10
#define WATCHDOG_MS       500
#define PULSE_CODE_TICK   (_PULSE_CODE_MINAVAIL + 0)
#define LINE_MAX_LEN      256

/* Priorities. QNX runs ordinary programs at priority 10, round robin. Higher wins. */
#define PRIO_RECEIVER     60   /* always on top, so arrival stamps are honest */
#define PRIO_RT           50   /* MODE RT: decider and ticker, SCHED_FIFO */
#define PRIO_NORMAL       10   /* MODE NORMAL: same as every other program */
#define HOG_THREADS_PER_CPU "8" /* the hog runs at the normal priority 10 too */

/* ---------- physics and budget: defaults; sim/config.js sends the real values ---------- */
static double brake_mps2    = 1.43;  /* emergency braking rate */
static double brake_delay_s = 1.0;   /* command to brakes fully applied */
static double stop_margin_s = 1.0;   /* extra margin, in seconds of travel */
static double budget_ms     = 20.0;  /* each decision must finish within this */

/* ---------- clock helpers ---------- */

/*
 * ClockCycles() (QNX) returns a free running 64 bit counter of CPU clock
 * ticks. It is very cheap to read, so it is ideal for measuring how long
 * something took. cycles_per_sec from the system page says how many of
 * those ticks make one second.
 */
static uint64_t cycles_per_sec;

static uint64_t cycles_to_us(uint64_t cycles) { return cycles * 1000000ULL / cycles_per_sec; }
static uint64_t now_us(void)                  { return cycles_to_us(ClockCycles()); }

/* ---------- shared state ----------
 * A mutex ("mutual exclusion" lock) makes sure only one thread at a time
 * touches the variables below. Lock, change, unlock.
 */
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static uint64_t last_hb_us;
static int      hb_seen;
static int      fallback;
static int      last_was_stop;
static int      mode_rt = 1;
static pid_t    hog_pid = -1;
static char     hog_path[512] = "./hog";
static FILE    *csv;
static unsigned long met_count, miss_count;
static int      stats_reset;      /* set by RESET, read by the ticker */
static uint64_t run_ticks, run_worst_late_us;   /* since the last RESET */

/* Sending has its own lock so two threads never mix their lines. */
static pthread_mutex_t send_lock = PTHREAD_MUTEX_INITIALIZER;
static int client = -1;

static void send_line(const char *line)
{
    pthread_mutex_lock(&send_lock);
    if (client >= 0) write(client, line, strlen(line));
    pthread_mutex_unlock(&send_lock);
}

/* ---------- queue from receiver to decider ----------
 * A condition variable lets the decider sleep until the receiver says
 * "there is work". The queue is a ring of slots.
 */
#define QSIZE 256
struct det_msg { char line[LINE_MAX_LEN]; uint64_t arrived; };
static struct det_msg queue[QSIZE];
static int q_head, q_tail, q_count;
static unsigned long q_dropped;
static pthread_cond_t q_cond = PTHREAD_COND_INITIALIZER;

static void queue_push(const char *line, uint64_t arrived)
{
    pthread_mutex_lock(&lock);
    if (q_count == QSIZE) {                 /* full: drop the oldest */
        q_head = (q_head + 1) % QSIZE;
        q_count--;
        q_dropped++;
    }
    strncpy(queue[q_tail].line, line, LINE_MAX_LEN - 1);
    queue[q_tail].line[LINE_MAX_LEN - 1] = '\0';
    queue[q_tail].arrived = arrived;
    q_tail = (q_tail + 1) % QSIZE;
    q_count++;
    pthread_cond_signal(&q_cond);
    pthread_mutex_unlock(&lock);
}

static void queue_pop(struct det_msg *out)
{
    pthread_mutex_lock(&lock);
    while (q_count == 0) pthread_cond_wait(&q_cond, &lock);
    *out = queue[q_head];
    q_head = (q_head + 1) % QSIZE;
    q_count--;
    pthread_mutex_unlock(&lock);
}

/* ---------- scheduling ----------
 * SCHED_FIFO ("first in, first out") is a real time policy: a thread runs
 * until it blocks or a higher priority thread needs the CPU, so nothing at
 * a lower priority can delay it. SCHED_RR is QNX's default round robin
 * policy, where threads at equal priority take turns in short time slices.
 */
static void set_priority(pthread_t thread, int policy, int prio)
{
    struct sched_param sp;
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = prio;
    int err = pthread_setschedparam(thread, policy, &sp);
    if (err) printf("pthread_setschedparam(%d): %s\n", prio, strerror(err));
}

static pthread_t decider_thread, ticker_thread;

static void apply_mode(int rt)
{
    mode_rt = rt;
    set_priority(decider_thread, rt ? SCHED_FIFO : SCHED_RR, rt ? PRIO_RT : PRIO_NORMAL);
    set_priority(ticker_thread,  rt ? SCHED_FIFO : SCHED_RR, rt ? PRIO_RT : PRIO_NORMAL);
    printf("mode: %s (decider and watchdog at priority %d)\n",
           rt ? "RT, SCHED_FIFO" : "NORMAL, SCHED_RR", rt ? PRIO_RT : PRIO_NORMAL);
}

/* ---------- the CPU hog (stress) ---------- */

static void hog_start(void)
{
    if (hog_pid > 0) return;
    char *argv[] = { hog_path, HOG_THREADS_PER_CPU, NULL };
    /* posix_spawn starts another program as a new process. By default it
     * would inherit our real time priority, so we ask for normal priority
     * 10, round robin (hog.c also lowers itself, as a second guard). */
    posix_spawnattr_t attr;
    posix_spawnattr_init(&attr);
    struct sched_param sp;
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = PRIO_NORMAL;
    posix_spawnattr_setschedpolicy(&attr, SCHED_RR);
    posix_spawnattr_setschedparam(&attr, &sp);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSCHEDULER);
    int err = posix_spawn(&hog_pid, hog_path, NULL, &attr, argv, NULL);
    posix_spawnattr_destroy(&attr);
    if (err != 0) {
        printf("could not start %s: %s\n", hog_path, strerror(err));
        hog_pid = -1;
        return;
    }
    printf("stress: hog started, pid %d\n", (int)hog_pid);
}

static void hog_stop(void)
{
    if (hog_pid <= 0) return;
    kill(hog_pid, SIGKILL);
    waitpid(hog_pid, NULL, 0);
    printf("stress: hog stopped\n");
    hog_pid = -1;
}

/* ---------- decision rules ---------- */

struct verdict { const char *decision; const char *reason; double tti_s; };

static struct verdict decide(const char *type, double conf, double dist_m,
                             double speed, double age_s, int degraded)
{
    struct verdict v;

    /* The camera saw the hazard age_s ago; the train has moved since. */
    double dist_now = dist_m - speed * age_s;
    /* Distance needed to stop: travel while the brakes apply, then braking. */
    double d_stop  = speed * brake_delay_s + speed * speed / (2.0 * brake_mps2);
    double d_alarm = d_stop + speed * stop_margin_s;
    v.tti_s = (speed > 0.1 && dist_now > 0) ? dist_now / speed : 99.0;

    int small = strcmp(type, "rat") == 0 || strcmp(type, "trash") == 0;
    int person = strcmp(type, "person") == 0;
    int sure = (person && conf >= 0.5) || (!person && !small && conf >= 0.6);

    if (small) {
        v.decision = degraded ? "ALERT" : "IGNORE";
        v.reason   = degraded ? "small_object_ai_degraded" : "small_object";
        return v;
    }
    if (dist_now <= 0)                    { v.decision = "STOP";  v.reason = "already_reached"; return v; }
    if (sure || degraded) {
        if (dist_now < d_stop)            { v.decision = "STOP";  v.reason = "cannot_stop_in_time"; }
        else if (dist_now <= d_alarm)     { v.decision = "STOP";  v.reason = "in_stop_zone"; }
        else if (dist_now <= 2 * d_alarm) { v.decision = "SLOW";  v.reason = "approaching"; }
        else                              { v.decision = "ALERT"; v.reason = "far"; }
        return v;
    }
    /* Low confidence person or unknown thing. */
    if (dist_now <= d_alarm)              { v.decision = "SLOW";  v.reason = "low_conf_close"; }
    else                                  { v.decision = "ALERT"; v.reason = "low_conf_far"; }
    return v;
}

static void handle_det(struct det_msg *m)
{
    long seq;
    char type[32];
    double conf, dist, speed = 11.2, age_ms = 0.0;
    int n = sscanf(m->line, "DET %ld %31s %lf %lf %lf %lf", &seq, type, &conf, &dist, &speed, &age_ms);
    if (n < 4) { printf("bad line: %s\n", m->line); return; }

    pthread_mutex_lock(&lock);
    int degraded = fallback;
    pthread_mutex_unlock(&lock);

    struct verdict v = decide(type, conf, dist, speed, age_ms / 1000.0, degraded);

    /* THE MEASUREMENT: arrival stamp to now, just before the reply goes out. */
    uint64_t took_us = cycles_to_us(ClockCycles() - m->arrived);
    int met = took_us <= (uint64_t)(budget_ms * 1000.0);

    char reply[LINE_MAX_LEN];
    snprintf(reply, sizeof reply, "DEC %ld %s %llu %s %s %.0f\n", seq, v.decision,
             (unsigned long long)took_us, v.reason, met ? "MET" : "MISS", v.tti_s * 1000.0);
    send_line(reply);

    pthread_mutex_lock(&lock);
    last_was_stop = strcmp(v.decision, "STOP") == 0;
    if (met) met_count++; else miss_count++;
    unsigned long met_c = met_count, miss_c = miss_count;
    int rt = mode_rt, stressed = hog_pid > 0;
    pthread_mutex_unlock(&lock);

    /* Logging happens after the reply, so it never counts against the budget. */
    printf("DET %ld %-6s conf=%.2f dist=%.0fm v=%.1fm/s age=%.0fms -> %-6s %6llu us %s tti=%.1fs %s [met %lu miss %lu]\n",
           seq, type, conf, dist, speed, age_ms, v.decision, (unsigned long long)took_us,
           met ? "MET " : "MISS", v.tti_s, v.reason, met_c, miss_c);
    if (csv) {
        fprintf(csv, "%ld,%s,%.2f,%.0f,%.1f,%.0f,%s,%llu,%s,%.2f,%s,%s,%s\n",
                seq, type, conf, dist, speed, age_ms, v.decision, (unsigned long long)took_us,
                met ? "MET" : "MISS", v.tti_s, v.reason, rt ? "RT" : "NORMAL", stressed ? "STRESS" : "CALM");
        fflush(csv);
    }
    fflush(stdout);
}

static void *decider_main(void *arg)
{
    (void)arg;
    struct det_msg m;
    for (;;) {
        queue_pop(&m);
        handle_det(&m);
    }
    return NULL;
}

/* ---------- ticker: QNX timer pulses, watchdog, tick lateness ---------- */

static void *ticker_main(void *arg)
{
    (void)arg;
    /*
     * A channel is a QNX mailbox a thread can wait on. A pulse is a tiny
     * message (a code and a value) that never blocks the sender. We ask
     * the kernel to send a pulse to our channel every TICK_MS; this thread
     * waits for pulses, so one pulse = one tick.
     */
    /* _NTO_CHF_FIXED_PRIORITY: receiving a pulse must not change this
     * thread's priority. Without it, QNX runs the receiver at the pulse's
     * priority, which would undo the MODE setting. */
    int chid = ChannelCreate(_NTO_CHF_FIXED_PRIORITY);
    int coid = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    struct sigevent ev;
    SIGEV_PULSE_INIT(&ev, coid, SIGEV_PULSE_PRIO_INHERIT, PULSE_CODE_TICK, 0);
    timer_t timer;
    timer_create(CLOCK_MONOTONIC, &ev, &timer);
    struct itimerspec its;
    its.it_value.tv_sec = 0;
    its.it_value.tv_nsec = TICK_MS * 1000000L;
    its.it_interval = its.it_value;
    timer_settime(timer, 0, &its, NULL);

    uint64_t last_tick = now_us(), stats_at = last_tick, worst_late_us = 0, ticks = 0;
    for (;;) {
        struct _pulse pulse;
        if (MsgReceivePulse(chid, &pulse, sizeof pulse, NULL) < 0) continue;
        if (pulse.code != PULSE_CODE_TICK) continue;

        uint64_t now = now_us();
        pthread_mutex_lock(&lock);
        if (stats_reset) {            /* RESET: start fresh, forget older windows */
            stats_reset = 0;
            last_tick = now;
            stats_at = now;
            worst_late_us = 0;
            ticks = 0;
            run_ticks = 0;
            run_worst_late_us = 0;
        }
        uint64_t gap = now - last_tick;
        uint64_t late = gap > TICK_MS * 1000ULL ? gap - TICK_MS * 1000ULL : 0;
        if (late > worst_late_us) worst_late_us = late;
        if (late > run_worst_late_us) run_worst_late_us = late;
        run_ticks++;
        pthread_mutex_unlock(&lock);
        last_tick = now;
        ticks++;

        /* Watchdog: has the AI gone quiet for too long? */
        pthread_mutex_lock(&lock);
        int fire = 0, hold_stop = 0;
        uint64_t silent_us = 0;
        if (hb_seen && !fallback) {
            uint64_t t = now_us();
            silent_us = t > last_hb_us ? t - last_hb_us : 0;
            if (silent_us > WATCHDOG_MS * 1000ULL) {
                fallback = 1;
                fire = 1;
                hold_stop = last_was_stop;
            }
        }
        int rt = mode_rt, stressed = hog_pid > 0;
        pthread_mutex_unlock(&lock);
        if (fire) {
            char msg[64];
            snprintf(msg, sizeof msg, "WD FALLBACK %llu\n", (unsigned long long)(silent_us / 1000));
            send_line(msg);
            /* Cautious fallback: never release a STOP already given,
             * otherwise slow every train until the AI is back. */
            send_line(hold_stop ? "DEC 0 STOP 0 watchdog_fallback_hold_stop MET 0\n"
                                : "DEC 0 SLOW 0 watchdog_fallback MET 0\n");
            printf("watchdog: no heartbeat for %llu ms, WD FALLBACK, %s\n",
                   (unsigned long long)(silent_us / 1000), hold_stop ? "holding STOP" : "all trains SLOW");
        }

        if (now - stats_at >= 5000000ULL) {
            printf("timing: %llu ticks, worst tick lateness %llu us, mode %s%s\n",
                   (unsigned long long)ticks, (unsigned long long)worst_late_us,
                   rt ? "RT" : "NORMAL", stressed ? ", STRESS" : "");
            char msg[96];
            snprintf(msg, sizeof msg, "TICK %llu %llu\n",
                     (unsigned long long)ticks, (unsigned long long)worst_late_us);
            send_line(msg);
            stats_at = now;
            worst_late_us = 0;
            ticks = 0;
        }
        fflush(stdout);
    }
    return NULL;
}

/* ---------- receiver: everything except detections is handled right here ---------- */

static void handle_line(char *line, uint64_t arrived)
{
    if (strncmp(line, "DET ", 4) == 0) {
        queue_push(line, arrived);
        return;
    }
    if (strncmp(line, "HB", 2) == 0) {
        pthread_mutex_lock(&lock);
        last_hb_us = cycles_to_us(arrived);
        hb_seen = 1;
        int was_fallback = fallback;
        fallback = 0;
        pthread_mutex_unlock(&lock);
        if (was_fallback) {
            send_line("WD OK\n");
            printf("watchdog: heartbeat back, WD OK\n");
        }
        return;
    }
    if (strncmp(line, "CFG ", 4) == 0) {
        char name[32];
        double value;
        if (sscanf(line, "CFG %31s %lf", name, &value) == 2) {
            if (strcmp(name, "brake_mps2") == 0)    brake_mps2 = value;
            if (strcmp(name, "brake_delay_s") == 0) brake_delay_s = value;
            if (strcmp(name, "stop_margin_s") == 0) stop_margin_s = value;
            if (strcmp(name, "budget_ms") == 0)     budget_ms = value;
            printf("config: %s = %g\n", name, value);
        }
        return;
    }
    if (strcmp(line, "MODE RT") == 0 || strcmp(line, "MODE NORMAL") == 0) {
        int rt = strcmp(line, "MODE RT") == 0;
        pthread_mutex_lock(&lock);
        apply_mode(rt);
        pthread_mutex_unlock(&lock);
        send_line(rt ? "MODE RT\n" : "MODE NORMAL\n");
        return;
    }
    if (strcmp(line, "STRESS ON") == 0 || strcmp(line, "STRESS OFF") == 0) {
        int on = strcmp(line, "STRESS ON") == 0;
        /* Not under the lock: starting or stopping a process can take a
         * while, and the watchdog must never wait for it. Only this thread
         * changes hog_pid. */
        if (on) hog_start(); else hog_stop();
        int running = hog_pid > 0;
        send_line(running ? "STRESS ON\n" : "STRESS OFF\n");
        return;
    }
    if (strcmp(line, "RESET") == 0) {
        /* Benchmark: start a clean run. Zero the counters, throw away any
         * detections still queued from the previous run, restart tick stats. */
        pthread_mutex_lock(&lock);
        met_count = miss_count = 0;
        q_dropped += q_count;
        q_head = q_tail = q_count = 0;
        stats_reset = 1;
        pthread_mutex_unlock(&lock);
        send_line("RESET\n");
        return;
    }
    if (strcmp(line, "TICKSTATS") == 0) {   /* benchmark: tick stats since RESET */
        char msg[96];
        pthread_mutex_lock(&lock);
        snprintf(msg, sizeof msg, "TICKSTATS %llu %llu\n",
                 (unsigned long long)run_ticks, (unsigned long long)run_worst_late_us);
        pthread_mutex_unlock(&lock);
        send_line(msg);
        return;
    }
    printf("unknown line: %s\n", line);
}

static void serve_client(int fd)
{
    char buf[LINE_MAX_LEN * 4];
    size_t len = 0;
    for (;;) {
        /* read() blocks until bytes arrive. This thread has the highest
         * priority, so it runs the instant they do. */
        ssize_t n = read(fd, buf + len, sizeof buf - 1 - len);
        if (n <= 0) return;
        uint64_t arrived = ClockCycles();   /* arrival stamp for every line in this read */
        len += n;
        buf[len] = '\0';
        char *start = buf, *nl;
        while ((nl = strchr(start, '\n')) != NULL) {
            *nl = '\0';
            if (nl > start && nl[-1] == '\r') nl[-1] = '\0';
            if (*start) handle_line(start, arrived);
            start = nl + 1;
        }
        len = strlen(start);
        memmove(buf, start, len + 1);
        if (len >= sizeof buf - 1) len = 0;     /* line too long: drop */
    }
}

static void on_exit_signal(int sig)
{
    (void)sig;
    if (hog_pid > 0) kill(hog_pid, SIGKILL);   /* never leave the hog running */
    _exit(0);
}

int main(int argc, char **argv)
{
    (void)argc;
    signal(SIGPIPE, SIG_IGN);
    signal(SIGINT, on_exit_signal);
    signal(SIGTERM, on_exit_signal);
    cycles_per_sec = SYSPAGE_ENTRY(qtime)->cycles_per_sec;

    /* The hog program lives next to this one. */
    const char *slash = strrchr(argv[0], '/');
    if (slash) snprintf(hog_path, sizeof hog_path, "%.*shog", (int)(slash - argv[0] + 1), argv[0]);

    csv = fopen("decisions.csv", "a");
    if (csv) {
        fprintf(csv, "seq,type,conf,dist_m,speed_mps,age_ms,decision,decision_us,budget,tti_s,reason,mode,stress\n");
        fflush(csv);
    }

    /* The receiver (this thread) always runs at the top. */
    set_priority(pthread_self(), SCHED_FIFO, PRIO_RECEIVER);
    pthread_create(&decider_thread, NULL, decider_main, NULL);
    pthread_create(&ticker_thread, NULL, ticker_main, NULL);
    apply_mode(1);

    int server = socket(AF_INET, SOCK_STREAM, 0);
    if (server < 0) { perror("socket"); return 1; }
    int yes = 1;
    setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(PORT);
    if (bind(server, (struct sockaddr *)&addr, sizeof addr) < 0) { perror("bind"); return 1; }
    if (listen(server, 1) < 0) { perror("listen"); return 1; }

    printf("referee: port %d, tick %d ms, watchdog %d ms, budget %.0f ms, hog at %s\n",
           PORT, TICK_MS, WATCHDOG_MS, budget_ms, hog_path);
    fflush(stdout);

    for (;;) {
        int fd = accept(server, NULL, NULL);
        if (fd < 0) continue;
        /* Send each short reply right away instead of letting TCP wait to
         * bundle it with the next one (Nagle's algorithm). */
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof yes);
        pthread_mutex_lock(&send_lock);
        client = fd;
        pthread_mutex_unlock(&send_lock);
        printf("client connected\n");
        fflush(stdout);

        serve_client(fd);

        printf("client disconnected\n");
        pthread_mutex_lock(&send_lock);
        client = -1;
        pthread_mutex_unlock(&send_lock);
        close(fd);
        hog_stop();
        pthread_mutex_lock(&lock);
        hb_seen = 0;
        fallback = 0;
        last_was_stop = 0;
        if (!mode_rt) apply_mode(1);
        pthread_mutex_unlock(&lock);
        fflush(stdout);
    }
}
