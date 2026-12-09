/*
 * loopback.c - capture to playback, one 16 ms block at a time, and a count of the audio that was lost.
 *
 * Usage: loopback [seconds, 0 = until killed; default 30] [SCHED_FIFO priority, 0 = do not change; default 0] [device]
 * Build: qcc -Vgcc_ntox86_64 -Wall -Wextra -Werror -o loopback loopback.c -lasound
 *
 * Lost audio = blocks the wall clock says should have passed - blocks that went through.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "labpcm.h"

#include <pthread.h>
#include <sched.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

/* Start (or restart after an xrun) both directions: playback gets LAB_PERIODS blocks of silence first,
 * so it has something to play while the first captured block arrives. */
static void start(snd_pcm_t *in, snd_pcm_t *out)
{
    static int16_t silence[LAB_PERIOD * LAB_CHANNELS];
    snd_pcm_drop(in);
    snd_pcm_drop(out);
    snd_pcm_prepare(in);
    snd_pcm_prepare(out);
    for (int i = 0; i < LAB_PERIODS; ++i)
        lab_xfer(out, silence, 0);
    snd_pcm_start(in);
}

int main(int argc, char **argv)
{
    double secs = argc > 1 ? atof(argv[1]) : 30;
    int prio = argc > 2 ? atoi(argv[2]) : 0;
    const char *dev = argc > 3 ? argv[3] : "default";

    if (prio > 0) { /* this thread is the audio thread: run it at a fixed real-time priority */
        struct sched_param sp = { .sched_priority = prio };
        int err = pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
        if (err) {
            fprintf(stderr, "loopback: cannot set SCHED_FIFO %d: %s\n", prio, strerror(err));
            return 1;
        }
    }
    int policy;
    struct sched_param sp;
    pthread_getschedparam(pthread_self(), &policy, &sp);

    snd_pcm_t *in = lab_open(dev, SND_PCM_STREAM_CAPTURE);
    snd_pcm_t *out = in ? lab_open(dev, SND_PCM_STREAM_PLAYBACK) : NULL;
    if (!out)
        return 1;
    printf("loopback: pid %d, %s priority %d, %d-frame blocks\n", getpid(),
           policy == SCHED_FIFO ? "SCHED_FIFO" : policy == SCHED_RR ? "SCHED_RR" : "other", sp.sched_priority,
           LAB_PERIOD);
    fflush(stdout);

    static int16_t buf[LAB_PERIOD * LAB_CHANNELS];
    long processed = 0, restarts = 0, overruns = 0, underruns = 0, failed = 0;
    const struct timespec pause = { 0, 10000000 };
    double t0 = now(), next_report = t0 + 10;
    start(in, out);

    while (secs <= 0 || now() - t0 < secs) {
        int err = lab_xfer(in, buf, 1);
        if (err == -EPIPE)
            ++overruns; /* capture: we did not read in time */
        if (err == 0) {
            err = lab_xfer(out, buf, 0);
            if (err == -EPIPE)
                ++underruns; /* playback: the device ran out of samples */
        }
        if (err) {
            ++restarts;
            if (err != -EPIPE)
                fprintf(stderr, "loopback: %s, restarting the devices\n", snd_strerror(err));
            if (++failed > 50) { /* io-snd is gone or the device is broken: let the supervisor act */
                fprintf(stderr, "loopback: no audio after 50 restarts, exiting\n");
                return 2;
            }
            nanosleep(&pause, NULL); /* never spin, even when the device keeps failing */
            start(in, out);
            continue;
        }
        failed = 0;
        ++processed;
        if (secs <= 0 && now() >= next_report) {
            double el = now() - t0;
            printf("loopback: %.0f s, blocks %ld of %ld, restarts %ld\n", el, processed,
                   (long)(el * LAB_RATE / LAB_PERIOD), restarts);
            fflush(stdout);
            next_report += 10;
        }
    }

    double el = now() - t0;
    long expected = (long)(el * LAB_RATE / LAB_PERIOD);
    long lost_ms = expected > processed ? (expected - processed) * LAB_PERIOD * 1000 / LAB_RATE : 0;
    printf("loopback: %.1f s, blocks processed %ld of %ld expected, audio lost about %ld ms, "
           "restarts %ld (capture overruns %ld, playback underruns %ld)\n",
           el, processed, expected, lost_ms, restarts, overruns, underruns);
    snd_pcm_close(in);
    snd_pcm_close(out);
    return 0;
}
