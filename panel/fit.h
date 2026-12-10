/*
 * fit.h - a starting gain table from a hearing test, for the panel's "Start from your hearing test".
 *
 * Input: the hearing thresholds of an audiogram, dB HL, at 500, 1000, 2000 and 4000 Hz, for each ear.
 * Output: openMHA's gain table (the dc plugin's gtdata), dB of gain at 0, 40 and 80 dB input, for the
 * band below 2 kHz and the band above it, left ear then right: the same shape as the panel's programs.
 *
 * The rule is the oldest one in hearing-aid fitting, the half-gain rule (Lybarger, 1944): for speech,
 * give about half the hearing loss as gain. Softer sounds get more than that and loud sounds less, so
 * that loud sounds are not pushed up as far as soft ones (compression):
 *     loss L = the mean threshold of the band (500 and 1000 Hz below 2 kHz, 2000 and 4000 Hz above),
 *              0 if that is below 0 dB HL
 *     soft (0 dB in) 0.65 L, speech (40 dB in) 0.5 L, loud (80 dB in) 0.2 L, rounded
 * and every gain is then held to the range the chain allows ([lo, hi], the same limits /dev/mha
 * enforces), so a large loss is capped, never passed on. This is a starting point a person can hear
 * and adjust with the volume, not a fitting: prescriptive rules in clinics (NAL-NL2, DSL v5) use more
 * frequencies and the person's own measurements, and an audiologist checks the result in the ear.
 *
 * Plain C with no QNX headers, so it is tested on any computer (panel/tests).
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef PANEL_FIT_H
#define PANEL_FIT_H

#include <stdio.h>
#include <stdlib.h>

#define FIT_FREQS 4          /* 500, 1000, 2000, 4000 Hz */
#define FIT_MIN_HL (-10)     /* the audiogram's usual range, dB HL */
#define FIT_MAX_HL 120

static int fit_round(double x)
{
    return (int)(x < 0 ? x - 0.5 : x + 0.5);
}

/* Parses "t1,t2,...,t8" (left 500, 1000, 2000, 4000 Hz, then right) into thr. Returns 0, or -1 if there
 * are not exactly eight whole numbers within the audiogram's range. */
static int fit_parse(const char *s, int thr[2][FIT_FREQS])
{
    for (int k = 0; k < 2 * FIT_FREQS; ++k) {
        char *end;
        long v = strtol(s, &end, 10);
        if (end == s || v < FIT_MIN_HL || v > FIT_MAX_HL)
            return -1;
        thr[k / FIT_FREQS][k % FIT_FREQS] = (int)v;
        s = end;
        if (k < 2 * FIT_FREQS - 1) {
            if (*s != ',')
                return -1;
            ++s;
        }
    }
    return *s ? -1 : 0;
}

/* The gain table for thr, each gain held to [lo, hi]. Returns how many gains were held (capped). */
static int fit_table(const int thr[2][FIT_FREQS], int lo, int hi, int g[4][3])
{
    static const double share[3] = { 0.65, 0.5, 0.2 }; /* soft, speech, loud */
    int capped = 0;
    for (int ear = 0; ear < 2; ++ear)
        for (int band = 0; band < 2; ++band) {
            double loss = (thr[ear][2 * band] + thr[ear][2 * band + 1]) / 2.0;
            if (loss < 0)
                loss = 0; /* hearing better than 0 dB HL needs no gain, and gets none */
            for (int c = 0; c < 3; ++c) {
                int v = fit_round(share[c] * loss);
                if (v < lo || v > hi) {
                    v = v < lo ? lo : hi;
                    ++capped;
                }
                g[2 * ear + band][c] = v;
            }
        }
    return capped;
}

/* openMHA's matrix syntax: "[[a b c];[d e f];[g h i];[j k l]]". Returns snprintf's count. */
static int fit_format(const int g[4][3], char *out, size_t n)
{
    return snprintf(out, n, "[[%d %d %d];[%d %d %d];[%d %d %d];[%d %d %d]]", g[0][0], g[0][1], g[0][2], g[1][0],
                    g[1][1], g[1][2], g[2][0], g[2][1], g[2][2], g[3][0], g[3][1], g[3][2]);
}

#endif
