/*
 * proc.c - the "processing": a stand-in for a real audio algorithm. It gets each input block from the
 * guard by message passing, lowers its level, and sends it back. It owns no sound device.
 *
 * Usage: proc [gain, default 0.5]
 * Build: qcc -Vgcc_ntox86_64 -Wall -Wextra -Werror -o proc proc.c
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "labmsg.h"

#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    float gain = argc > 1 ? (float)atof(argv[1]) : 0.5f;
    struct sched_param sp = { .sched_priority = 50 }; /* below the guard (53) */
    pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);

    static struct lab_block b; /* the same buffer carries our output out and the next input back */
    long processed = 0;
    for (;;) {
        int coid = name_open(LAB_GUARD_NAME, 0);
        if (coid == -1) { /* no guard (yet): try again */
            usleep(100000);
            continue;
        }
        printf("proc: pid %d connected to the guard\n", getpid());
        fflush(stdout);
        b.type = LAB_MSG_BLOCK;
        b.seq = 0; /* "I am here" */
        /* Send our output, and stay blocked until the guard replies with the next input block. */
        while (MsgSend(coid, &b, sizeof b, &b, sizeof b) != -1) {
            for (int i = 0; i < LAB_MSG_SAMPLES; ++i) {
                float v = b.pcm[i] * gain; /* saturate: a gain above 1 must not wrap around */
                b.pcm[i] = (int16_t)(v > 32767.0f ? 32767.0f : v < -32768.0f ? -32768.0f : v);
            }
            /* b.seq already holds the number of the block we answer */
            ++processed;
        }
        printf("proc: guard gone (%s) after %ld blocks, reconnecting\n", strerror(errno), processed);
        fflush(stdout);
        name_close(coid);
    }
}
