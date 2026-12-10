/*
 * guard-probe - connect to hearing-guard the way openMHA does, and say whether it would be served.
 * Used by target/test-hearing.sh: any user but openMHA's must be refused (EPERM), and a second client
 * must be refused while openMHA is connected (EBUSY).
 *   -f seconds   flood instead: two threads send messages the guard must refuse, as fast as they can,
 *                for that long, to check that a full message queue cannot silence the speaker.
 *   -x seconds   be a broken openMHA instead: answer every block in time, with NaN in every sample,
 *                for that long (a common-mode fault, when both openMHAs are replaced by this).
 *
 * Usage: guard-probe [-f seconds | -x seconds] [name]   exit 0 served (or flooded), 1 refused, 2 no guard
 * Build: qcc -Vgcc_ntox86_64 -Wall -Wextra -o guard-probe guard-probe.c
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "guard_msg.h"

#include <errno.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#include <time.h>

static int flood_coid;
static double flood_until;
static long flood_sent[2];

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static void *flood(void *arg)
{
    long *sent = arg;
    struct guard_hdr junk = { 0x7777, 2, 768, 0, 0 }; /* wrong magic: refused at once */
    while (now() < flood_until) {
        MsgSend(flood_coid, &junk, sizeof junk, NULL, 0);
        ++*sent;
    }
    return NULL;
}

int main(int argc, char **argv)
{
    double flood_s = 0, broken_s = 0;
    if (argc > 2 && !strcmp(argv[1], "-f")) {
        flood_s = atof(argv[2]);
        argv += 2;
        argc -= 2;
    } else if (argc > 2 && !strcmp(argv[1], "-x")) {
        broken_s = atof(argv[2]);
        argv += 2;
        argc -= 2;
    }
    const char *name = argc > 1 ? argv[1] : "hearing-guard";
    int coid = name_open(name, 0);
    if (coid == -1) {
        printf("guard-probe: no %s: %s\n", name, strerror(errno));
        return errno == EPERM ? 1 : 2;
    }
    if (flood_s > 0) {
        pthread_t t[2];
        flood_coid = coid;
        flood_until = now() + flood_s;
        for (int i = 0; i < 2; ++i)
            pthread_create(&t[i], NULL, flood, &flood_sent[i]);
        for (int i = 0; i < 2; ++i)
            pthread_join(t[i], NULL);
        printf("guard-probe: sent %ld messages in %.0f s\n", flood_sent[0] + flood_sent[1], flood_s);
        return 0;
    }
    struct guard_hdr h = { GUARD_MSG_HELLO, 2, 768, 0, GUARD_MAGIC }, rh;
    static float block[768 * 2];
    iov_t s[1], r[2];
    SETIOV(&s[0], &h, sizeof h);
    SETIOV(&r[0], &rh, sizeof rh);
    SETIOV(&r[1], block, sizeof block);
    if (MsgSendv(coid, s, 1, r, 2) == -1) {
        printf("guard-probe: refused: %s\n", strerror(errno));
        return 1;
    }
    if (broken_s > 0) { /* answer each input block in time, with NaN: the guard must not play it */
        struct guard_hdr bh = { GUARD_MSG_BLOCK, 2, 768, 0, GUARD_MAGIC };
        long sent = 0;
        double until = now() + broken_s;
        iov_t bs[2];
        SETIOV(&bs[0], &bh, sizeof bh);
        SETIOV(&bs[1], block, sizeof block);
        while (now() < until) {
            for (int i = 0; i < 768 * 2; ++i)
                block[i] = NAN;
            bh.seq = rh.seq;
            if (MsgSendv(coid, bs, 2, r, 2) == -1) {
                printf("guard-probe: block refused after %ld: %s\n", sent, strerror(errno));
                return 1;
            }
            ++sent;
        }
        printf("guard-probe: sent %ld broken blocks in %.0f s\n", sent, broken_s);
        return 0;
    }
    printf("guard-probe: served (input block %u)\n", rh.seq);
    return 0;
}
