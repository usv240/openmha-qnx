/*
 * guard_dsp.h - the guard's sample processing: the output ceiling, the fallback and S16 conversion.
 * Plain C with no QNX headers, so it is tested on any computer (guard/tests).
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef GUARD_DSP_H
#define GUARD_DSP_H

#include <math.h>
#include <stdint.h>

/* Limits one sample to [-ceiling, ceiling]. NaN becomes 0 (a broken block must not become a full-scale
 * one); +-infinity becomes +-ceiling. Returns 1 if the sample was changed. */
static inline int guard_limit(float *x, float ceiling)
{
    float v = *x;
    if (v != v) {
        *x = 0.0f;
        return 1;
    }
    if (v > ceiling) {
        *x = ceiling;
        return 1;
    }
    if (v < -ceiling) {
        *x = -ceiling;
        return 1;
    }
    return 0;
}

/* Limits a block in place; returns how many samples were changed. */
static inline long guard_limit_block(float *b, long n, float ceiling)
{
    long changed = 0;
    for (long i = 0; i < n; ++i)
        changed += guard_limit(&b[i], ceiling);
    return changed;
}

/* The fallback: the input itself at a fixed linear gain (then limited like any other block). */
static inline void guard_fallback(const float *in, float *out, long n, float gain)
{
    for (long i = 0; i < n; ++i)
        out[i] = in[i] * gain;
}

static inline void guard_from_s16(const int16_t *s, float *f, long n)
{
    for (long i = 0; i < n; ++i)
        f[i] = (float)s[i] / 32768.0f;
}

/* Expects samples already limited to a ceiling <= 1; still saturates rather than wraps. */
static inline void guard_to_s16(const float *f, int16_t *s, long n)
{
    for (long i = 0; i < n; ++i) {
        float v = f[i] * 32767.0f;
        s[i] = v != v ? 0 : v >= 32767.0f ? 32767 : v <= -32768.0f ? -32768 : (int16_t)lrintf(v);
    }
}

#endif
