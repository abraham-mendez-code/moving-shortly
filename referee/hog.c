/*
 * hog.c : CPU load for the stress test. NOT part of the referee.
 *
 * Starts <threads per CPU> x <number of CPUs> threads that spin forever at
 * QNX's default priority 10 (round robin), like any busy ordinary program.
 * It never raises its own priority, so the comparison is fair: the only
 * thing that differs between the two referee modes is the referee's own
 * priority. Exits by itself after 300 seconds as a safety net.
 *
 * Build:  qcc -Vgcc_ntox86_64 -o hog hog.c
 * Run:    ./hog [threads_per_cpu]     (the referee starts it on STRESS ON)
 */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <pthread.h>
#include <sched.h>
#include <string.h>

static volatile unsigned long work;

static void *spin(void *arg)
{
    (void)arg;
    for (;;) work++;          /* burn CPU, never block */
    return NULL;
}

int main(int argc, char **argv)
{
    /*
     * A spawned program starts with the priority of whoever started it, and
     * the referee runs at real time priority 60. So the very first thing we
     * do is drop ourselves to the normal priority 10, round robin. Threads
     * created afterwards inherit this.
     */
    struct sched_param sp;
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = 10;
    int err = pthread_setschedparam(pthread_self(), SCHED_RR, &sp);
    if (err) { printf("hog: could not lower priority (%s), exiting\n", strerror(err)); return 1; }

    int per_cpu = argc > 1 ? atoi(argv[1]) : 8;
    long cpus = sysconf(_SC_NPROCESSORS_ONLN);
    if (cpus < 1) cpus = 1;
    int total = (int)(per_cpu * cpus);
    printf("hog: %d threads (%d per CPU x %ld CPUs) at default priority\n", total, per_cpu, cpus);
    fflush(stdout);
    for (int i = 0; i < total; i++) {
        pthread_t t;
        pthread_create(&t, NULL, spin, NULL);
    }
    sleep(300);
    return 0;
}
