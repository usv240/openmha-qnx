/* hog <seconds> [sporadic low:budget_ms:period_ms]: spin on the CPU for the given time, then exit.
 * Start it with `on -p <prio>r` to load the system at a chosen QNX priority; it ends on its own, so a
 * starved shell or sshd recovers afterwards.
 * With a sporadic spec, it switches itself to SCHED_SPORADIC at the priority it was started with: it may
 * run there for budget_ms in every period_ms, and then drops to priority `low` until the budget is
 * replenished. That is QNX 8.0's way to cap a thread's share of the CPU at a high priority (adaptive
 * partitioning is not in QNX 8.0): a task allowed above openMHA cannot starve it for longer than its
 * budget. */
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static struct timespec ms(double v)
{
    struct timespec t = { (time_t)(v / 1000), (long)((v - (double)(time_t)(v / 1000) * 1000) * 1e6) };
    return t;
}

int main(int argc, char **argv)
{
    double secs = argc > 1 ? atof(argv[1]) : 10;
    if (argc > 2) {
        int low;
        double budget, period;
        if (sscanf(argv[2], "%d:%lf:%lf", &low, &budget, &period) != 3 || budget <= 0 || period < budget) {
            fprintf(stderr, "hog: sporadic spec is low:budget_ms:period_ms\n");
            return 1;
        }
        struct sched_param p;
        int pol;
        pthread_getschedparam(pthread_self(), &pol, &p);
        p.sched_ss_low_priority = low;
        p.sched_ss_max_repl = 8;
        p.sched_ss_init_budget = ms(budget);
        p.sched_ss_repl_period = ms(period);
        int e = pthread_setschedparam(pthread_self(), SCHED_SPORADIC, &p);
        if (e) {
            fprintf(stderr, "hog: SCHED_SPORADIC: %s\n", strerror(e));
            return 1;
        }
    }
    struct timespec t0, t;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    volatile unsigned long x = 0;
    do {
        for (int i = 0; i < 100000; ++i) x += i;
        clock_gettime(CLOCK_MONOTONIC, &t);
    } while ((t.tv_sec - t0.tv_sec) + (t.tv_nsec - t0.tv_nsec) / 1e9 < secs);
    return 0;
}
