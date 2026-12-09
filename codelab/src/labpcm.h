/*
 * labpcm.h - open and use an io-snd PCM device through QNX's ALSA-compatible libasound.
 *
 * The settings are the ones openMHA's MHAIOalsa plugin uses in this repository on QNX 8.0:
 *   48 kHz, 2 channels, S16_LE, interleaved, 768-frame (16 ms) periods, 2 periods,
 *   non-blocking PCM, and every wait for the device bounded to 1 s per block.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef LABPCM_H
#define LABPCM_H

#include <alsa/asoundlib.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>

#define LAB_RATE 48000
#define LAB_CHANNELS 2
#define LAB_PERIOD 768 /* frames per block: 16 ms at 48 kHz, the same as io-snd's period */
#define LAB_PERIODS 2
#define LAB_WAIT_MS 1000 /* longest wait for one block before we call it a dropout */

/* Opens a PCM for playback or capture with the settings above. Returns NULL and prints why on failure. */
static snd_pcm_t *lab_open(const char *dev, snd_pcm_stream_t dir)
{
    const char *what = dir == SND_PCM_STREAM_PLAYBACK ? "playback" : "capture";
    snd_pcm_t *pcm;
    int err = snd_pcm_open(&pcm, dev, dir, 0);
    if (err < 0) {
        fprintf(stderr, "cannot open %s for %s: %s\n", dev, what, snd_strerror(err));
        return NULL;
    }
    snd_pcm_hw_params_t *hw;
    unsigned int periods = LAB_PERIODS;
    int d = 0;
    snd_pcm_hw_params_malloc(&hw);
    if ((err = snd_pcm_hw_params_any(pcm, hw)) < 0 ||
        (err = snd_pcm_hw_params_set_channels(pcm, hw, LAB_CHANNELS)) < 0 ||
        (err = snd_pcm_hw_params_set_rate(pcm, hw, LAB_RATE, 0)) < 0 ||
        (err = snd_pcm_hw_params_set_period_size(pcm, hw, LAB_PERIOD, 0)) < 0 ||
        (err = snd_pcm_hw_params_set_format(pcm, hw, SND_PCM_FORMAT_S16_LE)) < 0 ||
        (err = snd_pcm_hw_params_set_access(pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED)) < 0 ||
        (err = snd_pcm_hw_params_set_periods_min(pcm, hw, &periods, &d)) < 0 ||
        (err = snd_pcm_hw_params_set_periods_first(pcm, hw, &periods, &d)) < 0 ||
        (err = snd_pcm_hw_params(pcm, hw)) < 0 ||
        (err = snd_pcm_nonblock(pcm, 1)) < 0) {
        fprintf(stderr, "cannot set up %s for %s: %s\n", dev, what, snd_strerror(err));
        snd_pcm_hw_params_free(hw);
        snd_pcm_close(pcm);
        return NULL;
    }
    snd_pcm_hw_params_free(hw);
    return pcm;
}

/* Moves one block (LAB_PERIOD frames) to or from the device.
 * Returns 0, -EPIPE for an underrun or overrun, -ETIMEDOUT if the device moved nothing for
 * LAB_WAIT_MS, or another negative error code from libasound. */
static int lab_xfer(snd_pcm_t *pcm, int16_t *buf, int capture)
{
    snd_pcm_uframes_t done = 0;
    long idle_ms = 0;
    while (done < LAB_PERIOD) {
        int16_t *p = buf + LAB_CHANNELS * done;
        snd_pcm_sframes_t n = capture ? snd_pcm_readi(pcm, p, LAB_PERIOD - done)
                                      : snd_pcm_writei(pcm, p, LAB_PERIOD - done);
        if (n == -EAGAIN || n == 0) {
            /* Nothing moved. Wait for the device instead of trying again at once: a SCHED_FIFO
             * thread that retries in a loop starves every lower priority, sshd included. */
            struct timespec t0, t1, pause = { 0, 1000000 };
            clock_gettime(CLOCK_MONOTONIC, &t0);
            if (snd_pcm_wait(pcm, (int)(LAB_WAIT_MS - idle_ms)) <= 0)
                return -ETIMEDOUT;
            clock_gettime(CLOCK_MONOTONIC, &t1);
            long ms = (t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000;
            if (ms < 1) { /* "ready" at once but no frames moved: do not spin */
                nanosleep(&pause, NULL);
                ms = 1;
            }
            idle_ms += ms;
            if (idle_ms >= LAB_WAIT_MS)
                return -ETIMEDOUT;
            continue;
        }
        if (n == -EINTR)
            continue;
        if (n < 0)
            return (int)n;
        /* io-snd may move fewer frames than asked (it works in its own period size).
         * That is not an xrun: move the rest of the block. */
        done += (snd_pcm_uframes_t)n;
    }
    return 0;
}

#endif
