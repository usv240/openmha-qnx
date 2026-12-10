/*
 * hearing-alert - asks hearing-guard to sound a safety chime (a car's seat-belt or door chime).
 *
 * The guard plays the chime itself, mixed into whatever it plays, so it sounds whether openMHA is
 * processing, hung or gone (guard_dsp.h). Only the user the guard was started with -a may ask; any
 * other, openMHA's user included, is refused with EPERM. If the guard is not there (it is being
 * restarted), this retries every 10 ms until it answers or the wait runs out, and reports how long
 * the alert waited, so a chime is late, never lost, while the guard restarts.
 *
 * Usage: hearing-alert [-n guard name] [-r repeats 1-8] [-w max wait ms]
 *   prints "alert delivered after N ms (M tries)"; exits 0, or 1 if refused, 2 if the wait ran out.
 * Defaults: hearing-guard, 1, 3000.
 * Build: qcc -Vgcc_ntox86_64 -Wall -Wextra -o hearing-alert hearing-alert.c
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "guard_msg.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#include <time.h>
#include <unistd.h>

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

int main(int argc, char **argv)
{
    const char *name = "hearing-guard";
    int repeats = 1, c;
    double wait_ms = 3000;
    while ((c = getopt(argc, argv, "n:r:w:")) != -1) {
        switch (c) {
        case 'n': name = optarg; break;
        case 'r': repeats = atoi(optarg); break;
        case 'w': wait_ms = atof(optarg); break;
        default:
            fprintf(stderr, "usage: %s [-n guard name] [-r repeats 1-8] [-w max wait ms]\n", argv[0]);
            return 2;
        }
    }
    struct guard_hdr h = { .type = GUARD_MSG_ALERT, .channels = 0, .frames = (uint32_t)repeats, .seq = 0,
                           .magic = GUARD_MAGIC };
    double t0 = now();
    int tries = 0, last = 0;
    const struct timespec pause = { 0, 10000000 };
    for (;;) {
        ++tries;
        int coid = name_open(name, 0);
        if (coid != -1) {
            int r = MsgSend(coid, &h, sizeof h, NULL, 0);
            last = r == -1 ? errno : 0;
            name_close(coid);
            if (r != -1) {
                printf("alert delivered after %.0f ms (%d tries)\n", (now() - t0) * 1000.0, tries);
                return 0;
            }
            if (last == EPERM || last == EINVAL) {
                printf("alert refused: %s\n", strerror(last));
                return 1;
            }
        } else {
            last = errno;
            if (last == EPERM || last == EACCES) {
                printf("alert refused: %s\n", strerror(last));
                return 1;
            }
        }
        if ((now() - t0) * 1000.0 >= wait_ms) {
            printf("alert not delivered in %.0f ms (%d tries): %s\n", wait_ms, tries, strerror(last));
            return 2;
        }
        nanosleep(&pause, NULL);
    }
}
