/*
 * speech-lift - a second supplier's processing behind hearing-guard, written only against guard_client.h.
 *
 * It is not openMHA and shares no code with it: a fixed lift of the consonant range (a one-pole split at
 * 1.5 kHz, the part above raised by -g dB). It exists to show that the guard's guarantees are not about
 * openMHA: target/any-processor.sh runs two copies in openMHA's place, kills them, and reads the guard.
 *
 * Usage: speech-lift [-g lift dB] [-t seconds] [name]
 *   -g   lift above 1.5 kHz, 0 to 12 dB (default 6)
 *   -t   stop after this long (default: run until the guard goes away)
 * Exit 0 after -t, 1 refused or the guard went away, 2 bad arguments.
 * Build: qcc -Vgcc_ntox86_64 -std=gnu11 -O2 -Wall -Wextra -o speech-lift speech-lift.c -lm
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "guard_client.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define RATE 48000.0

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

int main(int argc, char **argv)
{
    double lift_db = 6, run_s = 0;
    int i = 1;
    for (; i + 1 < argc && argv[i][0] == '-'; i += 2) {
        if (!strcmp(argv[i], "-g"))
            lift_db = atof(argv[i + 1]);
        else if (!strcmp(argv[i], "-t"))
            run_s = atof(argv[i + 1]);
        else
            break;
    }
    if (lift_db < 0 || lift_db > 12 || run_s < 0 || (i < argc && argv[i][0] == '-')) {
        fprintf(stderr, "usage: speech-lift [-g lift dB, 0-12] [-t seconds] [name]\n");
        return 2;
    }
    const char *name = i < argc ? argv[i] : NULL;

    static float buf[GUARD_CLIENT_FRAMES * GUARD_CLIENT_CHANNELS];
    struct guard_client g;
    if (guard_client_open(&g, name, buf) != 0) {
        printf("speech-lift: refused: %s\n", strerror(errno));
        return 1;
    }
    const float k = (float)(pow(10.0, lift_db / 20.0) - 1.0);    /* extra gain of the high part */
    const float a = (float)exp(-2.0 * M_PI * 1500.0 / RATE);     /* one-pole low-pass at 1.5 kHz */
    float low[GUARD_CLIENT_CHANNELS] = { 0 };
    long blocks = 0;
    double start = now();
    for (;;) {
        for (int f = 0; f < GUARD_CLIENT_FRAMES; ++f)
            for (int c = 0; c < GUARD_CLIENT_CHANNELS; ++c) {
                float *x = &buf[f * GUARD_CLIENT_CHANNELS + c];
                low[c] = (1.0f - a) * *x + a * low[c];
                *x += k * (*x - low[c]); /* the guard limits whatever this sends */
            }
        if (guard_client_block(&g, buf, buf) != 0) {
            printf("speech-lift: the guard stopped serving after %ld blocks: %s\n", blocks, strerror(errno));
            return 1;
        }
        ++blocks;
        if (run_s > 0 && now() - start >= run_s)
            break;
    }
    guard_client_close(&g);
    printf("speech-lift: answered %ld blocks in %.1f s\n", blocks, now() - start);
    return 0;
}
