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

/* A block from openMHA that cannot be meant: a NaN or infinity, or a sample beyond full scale (openMHA's
 * own output stage limits far below that). Limiting it would play silence or noise, so the guard does
 * not play it at all: the other openMHA's block, or the fallback, is played instead. Since both
 * openMHAs run the same code and settings, a bad input or setting can break both at once (a common-mode
 * fault); this check is what keeps that from reaching the wearer as silence. */
static inline int guard_block_broken(const float *b, long n)
{
    for (long i = 0; i < n; ++i)
        if (!(fabsf(b[i]) <= 1.0f)) /* also true for NaN */
            return 1;
    return 0;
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

/* A safety alert (a car's seat-belt or door chime) that the guard itself plays, mixed into whatever
 * block it plays (openMHA's, the standby's or the fallback) before the output ceiling, so it sounds
 * whether the processing is running, hung or gone. Each repeat is two notes, 880 Hz then 660 Hz, of
 * GUARD_CHIME_NOTE_MS each with 5 ms fades, starting 5 ms into the repeat, then a pause; while it plays, the rest of the sound is
 * ducked by GUARD_CHIME_DUCK_DB, with a 5 ms ramp so the duck itself makes no click.
 *
 * A fixed duck is not enough when the rest is loud: a block near full scale, ducked by 12 dB, is still
 * louder than a -20 dB chime, and the chime is lost under it. (A sound played over a car's warning
 * sound is a recall: NHTSA 22V-063, where the Boombox could obscure the pedestrian warning.) So each
 * block is ducked further when it has to be, until its level is GUARD_CHIME_CLEAR_DB under the notes'
 * level, down to GUARD_CHIME_DUCK_MIN_DB. */
#define GUARD_CHIME_NOTE_MS 160
#define GUARD_CHIME_PERIOD_MS 500
#define GUARD_CHIME_FADE_MS 5
#define GUARD_CHIME_DUCK_DB -12.0f
#define GUARD_CHIME_CLEAR_DB 10.0f
#define GUARD_CHIME_DUCK_MIN_DB -40.0f
#define GUARD_CHIME_MAX_REPEATS 8
struct guard_chime {
    long pos, len;   /* frames played, frames in the whole chime (0: not playing) */
    long note, period, fade;
    double rate;
    float amp, duck; /* the notes' peak; the duck gain now */
};

/* Starts (or restarts) a chime of `repeats` (1..GUARD_CHIME_MAX_REPEATS) at peak level `db` dB re full
 * scale. Returns 0, or -1 if the request is out of range (nothing changes). */
static inline int guard_chime_start(struct guard_chime *c, int repeats, float db, double rate)
{
    if (repeats < 1 || repeats > GUARD_CHIME_MAX_REPEATS || !(db <= 0.0f && db >= -60.0f) || !(rate > 0))
        return -1;
    c->rate = rate;
    c->note = (long)(rate * GUARD_CHIME_NOTE_MS / 1000.0);
    c->period = (long)(rate * GUARD_CHIME_PERIOD_MS / 1000.0);
    c->fade = (long)(rate * GUARD_CHIME_FADE_MS / 1000.0);
    c->amp = powf(10.0f, db / 20.0f);
    c->len = c->period * repeats;
    c->pos = 0;
    if (!(c->duck > 0.0f))
        c->duck = 1.0f;
    return 0;
}

static inline int guard_chime_active(const struct guard_chime *c)
{
    return c->len > 0 && c->pos < c->len;
}

/* The duck gain a block needs while the chime plays: GUARD_CHIME_DUCK_DB, or lower if that leaves the
 * block's RMS level less than GUARD_CHIME_CLEAR_DB under the notes' (a sine's RMS is its peak / sqrt 2),
 * but never below GUARD_CHIME_DUCK_MIN_DB. */
static inline float guard_chime_duck_for(const struct guard_chime *c, const float *b, long n)
{
    float low = powf(10.0f, GUARD_CHIME_DUCK_DB / 20.0f);
    double sum = 0.0;
    for (long i = 0; i < n; ++i)
        if (isfinite(b[i]))
            sum += (double)b[i] * b[i];
    const double rms = n > 0 ? sqrt(sum / (double)n) : 0.0;
    const double clear = c->amp * 0.70710678 * pow(10.0, -GUARD_CHIME_CLEAR_DB / 20.0);
    if (rms * low > clear)
        low = (float)(clear / rms);
    const float least = powf(10.0f, GUARD_CHIME_DUCK_MIN_DB / 20.0f);
    return low < least ? least : low;
}

/* Mixes the next `frames` of the chime into an interleaved block: b = b * duck + note, every channel
 * the same. The caller limits the block afterwards. If `note` is not NULL it receives the chime's own
 * sample for each frame (0 outside the notes), so what was played can be checked against it. Returns 1
 * if any of the chime was in this block. */
static inline int guard_chime_mix(struct guard_chime *c, float *b, long frames, int channels, float *note)
{
    if (!(c->duck > 0.0f))
        c->duck = 1.0f;
    int on = guard_chime_active(c);
    if (note)
        for (long i = 0; i < frames; ++i)
            note[i] = 0.0f;
    if (!on && c->duck >= 1.0f)
        return 0;
    const float low = on ? guard_chime_duck_for(c, b, frames * channels) : 1.0f;
    /* every change of the duck, however deep, takes GUARD_CHIME_FADE_MS or less */
    float span = 1.0f - powf(10.0f, GUARD_CHIME_DUCK_DB / 20.0f);
    if (c->duck - low > span)
        span = c->duck - low;
    if (1.0f - c->duck > span)
        span = 1.0f - c->duck;
    const float step = c->fade > 0 ? span / (float)c->fade : 1.0f;
    for (long i = 0; i < frames; ++i) {
        float v = 0.0f;
        int playing = c->len > 0 && c->pos < c->len;
        if (playing) {
            long p = c->pos % c->period - c->fade; /* the notes wait one fade, for the duck to settle */
            if (p >= 0 && p < 2 * c->note) {
                long k = p < c->note ? p : p - c->note; /* frame within the note */
                double f = p < c->note ? 880.0 : 660.0;
                float env = 1.0f;
                if (k < c->fade)
                    env = (float)k / (float)c->fade;
                else if (k >= c->note - c->fade)
                    env = (float)(c->note - 1 - k) / (float)c->fade;
                v = c->amp * env * (float)sin(2 * 3.14159265358979323846 * f * (double)k / c->rate);
            }
            ++c->pos;
        }
        float target = playing ? low : 1.0f;
        if (c->duck > target)
            c->duck = c->duck - step < target ? target : c->duck - step;
        else if (c->duck < target)
            c->duck = c->duck + step > target ? target : c->duck + step;
        for (int ch = 0; ch < channels; ++ch)
            b[i * channels + ch] = b[i * channels + ch] * c->duck + v;
        if (note)
            note[i] = v;
    }
    if (!guard_chime_active(c) && c->len > 0 && c->pos >= c->len)
        c->len = c->pos = 0;
    return on;
}

/* How far the rest of a block as played (after the ceiling) is under the chime's notes, over the frames
 * in which a note sounds, channel 0: *db = the notes' RMS level (peak / sqrt 2) less the RMS level of
 * (played - note), 99 if the rest is exactly 0; *peak = the largest played magnitude in those frames.
 * Returns how many frames that was. */
static inline long guard_chime_clearance(const struct guard_chime *c, const float *b, const float *note,
                                         long frames, int channels, float *db, float *peak)
{
    double sr = 0.0;
    long count = 0;
    float m = 0.0f;
    for (long i = 0; i < frames; ++i) {
        if (note[i] == 0.0f)
            continue;
        const double played = b[i * channels], rest = played - note[i];
        sr += rest * rest;
        m = fabsf(b[i * channels]) > m ? fabsf(b[i * channels]) : m;
        ++count;
    }
    const double level = (double)c->amp * c->amp / 2.0;
    *db = count == 0 ? 0.0f : sr > 0.0 ? (float)(10.0 * log10(level * (double)count / sr)) : 99.0f;
    if (*db > 99.0f)
        *db = 99.0f;
    *peak = m;
    return count;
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
