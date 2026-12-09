/* hog <seconds>: spin on the CPU for the given time, then exit. Start it with `on -p <prio>r` to load the
 * system at a chosen QNX priority; it ends on its own, so a starved shell or sshd recovers afterwards. */
#include <stdlib.h>
#include <time.h>
int main(int argc, char **argv)
{
    double secs = argc > 1 ? atof(argv[1]) : 10;
    struct timespec t0, t;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    volatile unsigned long x = 0;
    do {
        for (int i = 0; i < 100000; ++i) x += i;
        clock_gettime(CLOCK_MONOTONIC, &t);
    } while ((t.tv_sec - t0.tv_sec) + (t.tv_nsec - t0.tv_nsec) / 1e9 < secs);
    return 0;
}
