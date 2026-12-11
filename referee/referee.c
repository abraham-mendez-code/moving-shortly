/*
 * referee.c : MovingShortly safety referee for QNX 8.0.
 *
 * Listens on TCP port 5555 for lines from the simulator bridge:
 *     DET <seq> <type> <confidence 0-1> <train_distance_m>
 *     HB  <seq>
 * and answers with:
 *     DEC <seq> <IGNORE|ALERT|SLOW|STOP> <decision_time_us> <reason>
 *     WD  <FALLBACK|OK>
 *
 * Everything happens on a fixed 10 millisecond tick driven by a QNX timer.
 * Each tick we: read any new lines, decide, reply, and check the watchdog.
 *
 * Build:  qcc -Vgcc_ntox86_64 -o referee referee.c -lsocket
 * Run:    ./referee
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#include <netinet/in.h>
#include <netinet/tcp.h>    /* TCP_NODELAY */
#include <sys/socket.h>
#include <arpa/inet.h>
#include <sys/neutrino.h>   /* QNX: channels, pulses, ClockCycles() */
#include <sys/syspage.h>    /* QNX: system page, gives the CPU clock rate */

#define PORT              5555
#define TICK_MS           10     /* the referee wakes up every 10 ms */
#define WATCHDOG_MS       500    /* no AI heartbeat for this long means fallback */
#define PULSE_CODE_TICK   (_PULSE_CODE_MINAVAIL + 0)
#define LINE_MAX_LEN      256

/* ---------- small helpers ---------- */

/*
 * ClockCycles() (QNX) returns a free running 64 bit counter of CPU clock
 * ticks. It is very cheap to read, so it is ideal for measuring how long
 * something took. cycles_per_sec from the system page tells us how many
 * of those ticks make one second.
 */
static uint64_t cycles_per_sec;

static uint64_t cycles_to_us(uint64_t cycles)
{
    return cycles * 1000000ULL / cycles_per_sec;
}

static uint64_t now_us(void)
{
    return cycles_to_us(ClockCycles());
}

/* Make a socket "non blocking": read() returns at once instead of waiting
 * when there is no data. That lets one loop handle the timer and the network. */
static void set_nonblocking(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

static void send_line(int fd, const char *line)
{
    if (fd < 0) return;
    write(fd, line, strlen(line));
}

/* ---------- decision rules ---------- */

/* Returns the decision as text and fills in a short reason (no spaces). */
static const char *decide(const char *type, double conf, double dist_m,
                          int fallback, const char **reason)
{
    if (strcmp(type, "rat") == 0 || strcmp(type, "trash") == 0) {
        if (fallback) { *reason = "small_object_ai_degraded"; return "ALERT"; }
        *reason = "small_object";
        return "IGNORE";
    }

    if (strcmp(type, "person") == 0) {
        if (fallback)       { *reason = "person_ai_degraded";   return "STOP"; }
        if (conf < 0.5)     { *reason = "person_low_conf";      return "ALERT"; }
        if (dist_m < 400)   { *reason = "person_train_close";   return "STOP"; }
        if (dist_m < 800)   { *reason = "person_train_near";    return "SLOW"; }
        *reason = "person_train_far";
        return "ALERT";
    }

    /* "unknown" or anything we do not recognise: be careful */
    if (fallback || (conf >= 0.6 && dist_m < 400)) {
        *reason = "unknown_close";
        return fallback ? "STOP" : "SLOW";
    }
    *reason = "unknown";
    return "ALERT";
}

/* ---------- referee state ---------- */

static int      client = -1;              /* the bridge connection */
static char     inbuf[LINE_MAX_LEN * 4];  /* bytes not yet ending in \n */
static size_t   inlen;
static uint64_t last_hb_us;               /* when we last heard an HB */
static int      hb_seen;                  /* watchdog arms after first HB */
static int      fallback;                 /* 1 while the AI is presumed dead */
static int      last_was_stop;            /* last decision we sent was STOP */

static void handle_line(char *line)
{
    uint64_t start = ClockCycles();
    char reply[LINE_MAX_LEN];

    if (strncmp(line, "HB", 2) == 0) {
        last_hb_us = now_us();
        hb_seen = 1;
        if (fallback) {
            fallback = 0;
            send_line(client, "WD OK\n");
            printf("watchdog: heartbeat back, WD OK\n");
        }
        return;
    }

    if (strncmp(line, "DET", 3) == 0) {
        long seq;
        char type[32];
        double conf, dist;
        if (sscanf(line, "DET %ld %31s %lf %lf", &seq, type, &conf, &dist) != 4) {
            printf("bad line: %s\n", line);
            return;
        }
        const char *reason;
        const char *dec = decide(type, conf, dist, fallback, &reason);
        uint64_t took_us = cycles_to_us(ClockCycles() - start);
        snprintf(reply, sizeof reply, "DEC %ld %s %llu %s\n",
                 seq, dec, (unsigned long long)took_us, reason);
        send_line(client, reply);
        last_was_stop = (strcmp(dec, "STOP") == 0);
        printf("DET %ld %s conf=%.2f dist=%.0fm -> %s (%llu us) %s\n",
               seq, type, conf, dist, dec, (unsigned long long)took_us, reason);
        return;
    }

    printf("unknown line: %s\n", line);
}

/* Read whatever bytes arrived and call handle_line() once per full line. */
static void read_client(void)
{
    for (;;) {
        ssize_t n = read(client, inbuf + inlen, sizeof inbuf - 1 - inlen);
        if (n > 0) {
            inlen += n;
            inbuf[inlen] = '\0';
            char *nl;
            while ((nl = strchr(inbuf, '\n')) != NULL) {
                *nl = '\0';
                if (nl > inbuf && nl[-1] == '\r') nl[-1] = '\0';
                handle_line(inbuf);
                size_t used = nl + 1 - inbuf;
                memmove(inbuf, nl + 1, inlen - used + 1);
                inlen -= used;
            }
            if (inlen >= sizeof inbuf - 1) inlen = 0;  /* line too long: drop */
            continue;
        }
        if (n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) {
            printf("bridge disconnected\n");
            close(client);
            client = -1;
            inlen = 0;
            hb_seen = 0;
            fallback = 0;
            last_was_stop = 0;
        }
        return;   /* no more data for now */
    }
}

static void check_watchdog(void)
{
    if (!hb_seen || fallback) return;
    /* Read the clock fresh: an HB handled earlier in this tick is newer
     * than the tick's start time. */
    uint64_t silent_us = now_us() - last_hb_us;
    if (silent_us > WATCHDOG_MS * 1000ULL) {
        /* Cautious fallback: never release a STOP we already gave,
         * otherwise slow every train down until the AI is back. */
        fallback = 1;
        send_line(client, "WD FALLBACK\n");
        if (last_was_stop)
            send_line(client, "DEC 0 STOP 0 watchdog_fallback_hold_stop\n");
        else
            send_line(client, "DEC 0 SLOW 0 watchdog_fallback\n");
        printf("watchdog: no heartbeat for %llu ms, WD FALLBACK, %s\n",
               (unsigned long long)(silent_us / 1000),
               last_was_stop ? "holding STOP" : "all trains SLOW");
    }
}

/* ---------- main ---------- */

int main(void)
{
    signal(SIGPIPE, SIG_IGN);   /* a closed bridge must not kill the referee */
    cycles_per_sec = SYSPAGE_ENTRY(qtime)->cycles_per_sec;

    /* Network: same listening socket as the network test, but non blocking. */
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
    set_nonblocking(server);

    /*
     * QNX timer that delivers a "pulse" every TICK_MS.
     *
     * A channel is a QNX mailbox that a thread can wait on. A pulse is a
     * tiny message (a code and a value) that never blocks the sender. We
     * create a channel, connect to it, and ask the kernel to send a pulse
     * to that connection whenever our timer fires. The main loop then just
     * waits for pulses: one pulse = one tick.
     */
    int chid = ChannelCreate(0);
    int coid = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    if (chid < 0 || coid < 0) { perror("channel"); return 1; }

    struct sigevent ev;
    SIGEV_PULSE_INIT(&ev, coid, SIGEV_PULSE_PRIO_INHERIT, PULSE_CODE_TICK, 0);

    timer_t timer;
    if (timer_create(CLOCK_MONOTONIC, &ev, &timer) < 0) { perror("timer_create"); return 1; }
    struct itimerspec its;
    its.it_value.tv_sec = 0;
    its.it_value.tv_nsec = TICK_MS * 1000000L;   /* first tick */
    its.it_interval = its.it_value;              /* then repeat */
    timer_settime(timer, 0, &its, NULL);

    printf("referee: port %d, tick %d ms, watchdog %d ms\n", PORT, TICK_MS, WATCHDOG_MS);
    fflush(stdout);

    /* Timing evidence: how late each tick arrives compared to the plan. */
    uint64_t last_tick = now_us();
    uint64_t worst_late_us = 0, ticks = 0, stats_at = last_tick;

    for (;;) {
        struct _pulse pulse;
        /* Block here until the next timer pulse. */
        if (MsgReceivePulse(chid, &pulse, sizeof pulse, NULL) < 0) continue;
        if (pulse.code != PULSE_CODE_TICK) continue;

        uint64_t now = now_us();
        uint64_t gap = now - last_tick;
        if (gap > TICK_MS * 1000ULL && gap - TICK_MS * 1000ULL > worst_late_us)
            worst_late_us = gap - TICK_MS * 1000ULL;
        last_tick = now;
        ticks++;

        if (client < 0) {
            client = accept(server, NULL, NULL);
            if (client >= 0) {
                set_nonblocking(client);
                /* Send each short reply right away instead of letting TCP
                 * wait to bundle it with the next one (Nagle's algorithm). */
                int one = 1;
                setsockopt(client, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
                printf("bridge connected\n");
            }
        }
        if (client >= 0) read_client();
        check_watchdog();

        if (now - stats_at >= 5000000ULL) {   /* every 5 seconds */
            printf("timing: %llu ticks, worst tick lateness %llu us\n",
                   (unsigned long long)ticks, (unsigned long long)worst_late_us);
            stats_at = now;
            worst_late_us = 0;
            ticks = 0;
        }
        fflush(stdout);
    }
}
