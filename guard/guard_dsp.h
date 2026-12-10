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

/* The fallback's gain, matched to the wearer's loudness: the average of (output - input) dB over the
 * last ~2 s of openMHA's blocks that had sound in them (input above -60 dB). While openMHA plays, every
 * block updates it; in a fallback nothing does, so it stays what the wearer was getting just before.
 * The fallback then plays the input at that gain, never above the configured maximum (-g) and never
 * below -40 dB, so a fallback is no louder than the program it stands in for. Until it has seen
 * GUARD_MATCH_MIN blocks it gives the maximum (the old fixed gain). */
#define GUARD_MATCH_BLOCKS 125 /* ~2 s of 16 ms blocks */
#define GUARD_MATCH_MIN 8
struct guard_match {
    float gain_db;
    long n;
};

static inline void guard_match_update(struct guard_match *m, float in_db, float out_db)
{
    float d = out_db - in_db;
    if (!(in_db > -60.0f) || !(out_db > -120.0f) || !isfinite(d))
        return;
    long k = m->n < GUARD_MATCH_BLOCKS ? m->n + 1 : GUARD_MATCH_BLOCKS;
    m->gain_db += (d - m->gain_db) / (float)k;
    m->n = k;
}

static inline float guard_match_gain_db(const struct guard_match *m, float max_db)
{
    if (m->n < GUARD_MATCH_MIN || !isfinite(m->gain_db))
        return max_db;
    float g = m->gain_db < max_db ? m->gain_db : max_db;
    return g < -40.0f ? -40.0f : g;
}

/* The fallback's compressor: one broadband gain for all channels, from a peak envelope with a 5 ms
 * attack and a 100 ms release. Above the threshold the level rises 1/ratio dB per dB; below it nothing
 * changes. Not a fitting (openMHA's two bands are that): it keeps the loud sounds of a fault down while
 * the guard plays the microphone itself, so a fault costs the wearer quality, not protection.
 * ratio <= 1 turns it off. Non-finite input leaves the envelope unchanged (the limiter zeroes it). */
struct guard_comp {
    float env, thr, ratio, att, rel;
};

static inline void guard_comp_init(struct guard_comp *c, float thr_db, float ratio, double rate)
{
    c->env = 0.0f;
    c->thr = powf(10.0f, thr_db / 20.0f);
    c->ratio = ratio;
    c->att = 1.0f - (float)exp(-1.0 / (0.005 * rate));
    c->rel = 1.0f - (float)exp(-1.0 / (0.100 * rate));
}

static inline void guard_compress(struct guard_comp *c, float *b, long frames, int channels)
{
    if (!(c->ratio > 1.0f))
        return;
    const float slope = 1.0f / c->ratio - 1.0f;
    for (long f = 0; f < frames; ++f) {
        float *x = b + f * channels, peak = 0.0f;
        for (int k = 0; k < channels; ++k) {
            float a = fabsf(x[k]);
            if (a > peak && a <= 1e6f) /* NaN and infinities fail the test and are skipped */
                peak = a;
        }
        c->env += (peak > c->env ? c->att : c->rel) * (peak - c->env);
        if (c->env > c->thr) {
            float g = powf(c->env / c->thr, slope);
            for (int k = 0; k < channels; ++k)
                x[k] *= g;
        }
    }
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

/* RMS level of a block in dB re full scale (a full-scale sine is -3 dB); -200 for digital silence. */
static inline float guard_rms_db(const float *b, long n)
{
    double e = 0;
    for (long i = 0; i < n; ++i)
        e += (double)b[i] * b[i];
    return e > 0 ? (float)(10.0 * log10(e / (double)n)) : -200.0f;
}

/* A test signal in place of the microphone, so the output can be checked for gaps and delay when the
 * real input is silent (QEMU's timed audio backend records nothing):
 *   tone:  four sines (250, 500, 1000, 2000 Hz) of equal level, at the given total RMS, without pause;
 *   click: one sample at the given peak level at the start of every GUARD_CLICK_EVERY-th block. */
#define GUARD_CLICK_EVERY 64
enum guard_test_kind { GUARD_TEST_NONE, GUARD_TEST_TONE, GUARD_TEST_CLICK };
struct guard_test {
    enum guard_test_kind kind;
    float level;     /* linear: each sine's amplitude (tone), or the click's peak (click) */
    double phase[4]; /* radians */
    double step[4];  /* radians per frame */
};

static inline void guard_test_init(struct guard_test *t, enum guard_test_kind kind, float db, double rate)
{
    static const double f[4] = { 250, 500, 1000, 2000 };
    t->kind = kind;
    /* tone: 4 sines of amplitude a have a total RMS of a * sqrt(4 / 2) = a * sqrt(2) */
    t->level = kind == GUARD_TEST_TONE ? powf(10.0f, db / 20.0f) / sqrtf(2.0f) : powf(10.0f, db / 20.0f);
    for (int k = 0; k < 4; ++k) {
        t->phase[k] = 0;
        t->step[k] = 2 * 3.14159265358979323846 * f[k] / rate;
    }
}

/* Fills one interleaved block (all channels the same). Returns 1 if this block starts with a click. */
static inline int guard_test_block(struct guard_test *t, float *b, long frames, int channels, long block)
{
    int click = 0;
    for (long i = 0; i < frames; ++i) {
        float v = 0;
        if (t->kind == GUARD_TEST_TONE) {
            for (int k = 0; k < 4; ++k) {
                v += t->level * (float)sin(t->phase[k]);
                t->phase[k] += t->step[k];
                if (t->phase[k] > 2 * 3.14159265358979323846)
                    t->phase[k] -= 2 * 3.14159265358979323846;
            }
        } else if (t->kind == GUARD_TEST_CLICK && i == 0 && block % GUARD_CLICK_EVERY == 0) {
            v = t->level;
            click = 1;
        }
        for (int c = 0; c < channels; ++c)
            b[i * channels + c] = v;
    }
    return click;
}

/* The frame of the largest magnitude in channel 0 of an interleaved block, and that magnitude. */
static inline long guard_peak(const float *b, long frames, int channels, float *peak)
{
    long at = 0;
    float m = -1;
    for (long i = 0; i < frames; ++i) {
        float v = fabsf(b[i * channels]);
        if (v > m) {
            m = v;
            at = i;
        }
    }
    *peak = m;
    return at;
}

#endif
