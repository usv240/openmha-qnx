/*
 * tone.c - play a sine tone through io-snd with QNX's ALSA-compatible libasound.
 *
 * Usage: tone [seconds, default 3] [level in dBFS, default -20] [frequency in Hz, default 1000] [device]
 * Build: qcc -Vgcc_ntox86_64 -Wall -Wextra -Werror -o tone tone.c -lasound -lm
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "labpcm.h"

#include <math.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    double secs = argc > 1 ? atof(argv[1]) : 3;
    double dbfs = argc > 2 ? atof(argv[2]) : -20;
    double freq = argc > 3 ? atof(argv[3]) : 1000;
    const char *dev = argc > 4 ? argv[4] : "default";
    if (dbfs > 0)
        dbfs = 0; /* 0 dBFS is the loudest a 16-bit sample can be */

    snd_pcm_t *pcm = lab_open(dev, SND_PCM_STREAM_PLAYBACK);
    if (!pcm)
        return 1;

    static int16_t buf[LAB_PERIOD * LAB_CHANNELS];
    const double amp = 32767.0 * pow(10.0, dbfs / 20.0);
    const double step = 2.0 * M_PI * freq / LAB_RATE;
    const long blocks = (long)(secs * LAB_RATE / LAB_PERIOD);
    double phase = 0;
    long played = 0, underruns = 0;

    for (long b = 0; b < blocks; ++b) {
        for (int i = 0; i < LAB_PERIOD; ++i) {
            const int16_t s = (int16_t)lrint(amp * sin(phase));
            phase += step;
            if (phase >= 2.0 * M_PI)
                phase -= 2.0 * M_PI;
            for (int c = 0; c < LAB_CHANNELS; ++c)
                buf[i * LAB_CHANNELS + c] = s;
        }
        int err = lab_xfer(pcm, buf, 0);
        if (err == -EPIPE) { /* underrun: the device ran out of samples; prepare it and go on */
            ++underruns;
            snd_pcm_prepare(pcm);
            continue;
        }
        if (err < 0) {
            fprintf(stderr, "tone: write failed: %s\n", snd_strerror(err));
            break;
        }
        ++played;
    }

    snd_pcm_nonblock(pcm, 0); /* blocking again, so drain waits until the last block has played */
    snd_pcm_drain(pcm);
    snd_pcm_close(pcm);
    printf("tone: played %ld of %ld blocks (%.2f s) at %.1f dBFS, %.0f Hz; underruns %ld\n", played, blocks,
           (double)played * LAB_PERIOD / LAB_RATE, dbfs, freq, underruns);
    return played == blocks ? 0 : 1;
}
