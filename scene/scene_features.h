/*
 * scene_features.h - the acoustic-scene features that hearing-scene classifies, in plain C with no QNX
 * headers: the same code runs on QNX (hearing-scene) and on the host (scene-feat, which the training
 * script tools/scene_train.py calls), so the model is trained on exactly the numbers it will see.
 *
 * Input: mono blocks of SCENE_FRAMES samples at 48 kHz, full scale 1.0 (hearing-guard's input blocks).
 * Per block: level in dB re full scale in three bands (below ~500 Hz, ~500-2000 Hz, above ~2 kHz, split by
 * one-pole filters) and the zero-crossing rate. Per window of SCENE_WIN blocks (about 1 s), SCENE_NFEAT
 * numbers: how loud, how much the level moves (speech comes and goes about four times a second; noise and
 * music move less), where the energy is, and how steady the waveform's crossing rate is (voiced and
 * unvoiced speech alternate; a tone does not).
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef SCENE_FEATURES_H
#define SCENE_FEATURES_H

#include <math.h>
#include <string.h>

#define SCENE_RATE 48000
#define SCENE_FRAMES 768 /* one 16 ms block */
#define SCENE_WIN 62     /* blocks per decision: about 1 s */
#define SCENE_NFEAT 12

struct scene_block {
    float lvl, low, mid, high, zcr;
};

struct scene_state {
    float lp1, lp2, prev; /* the two low-pass filters and the last sample, kept across blocks */
};

static inline float scene_db(double e)
{
    return (float)(10.0 * log10(e + 1e-12));
}

/* One block: band levels and zero-crossing rate. */
static inline void scene_block_features(struct scene_state *s, const float *x, int n, struct scene_block *b)
{
    /* One-pole low-pass coefficients: a = 1 - exp(-2 pi fc / fs) */
    const float a1 = 0.0633539f; /* 500 Hz */
    const float a2 = 0.2306728f; /* 2000 Hz */
    double el = 0, em = 0, eh = 0;
    int z = 0;
    float lp1 = s->lp1, lp2 = s->lp2, prev = s->prev;
    for (int i = 0; i < n; ++i) {
        float v = x[i];
        lp1 += a1 * (v - lp1);
        lp2 += a2 * (v - lp2);
        float lo = lp1, mi = lp2 - lp1, hi = v - lp2;
        el += (double)lo * lo;
        em += (double)mi * mi;
        eh += (double)hi * hi;
        z += (v >= 0.0f) != (prev >= 0.0f);
        prev = v;
    }
    s->lp1 = lp1;
    s->lp2 = lp2;
    s->prev = prev;
    b->low = scene_db(el / n);
    b->mid = scene_db(em / n);
    b->high = scene_db(eh / n);
    b->lvl = scene_db((el + em + eh) / n);
    b->zcr = (float)z / (float)n;
}

static inline void scene_sort(float *v, int n)
{
    for (int i = 1; i < n; ++i) {
        float k = v[i];
        int j = i - 1;
        while (j >= 0 && v[j] > k) {
            v[j + 1] = v[j];
            --j;
        }
        v[j + 1] = k;
    }
}

/* A window of nb blocks (nb <= SCENE_WIN): the SCENE_NFEAT features. */
static inline void scene_window_features(const struct scene_block *b, int nb, float *f)
{
    double sl = 0, sl2 = 0, sd = 0, sth = 0, sth2 = 0, smh = 0, sz = 0, sz2 = 0, ac = 0;
    float mx = -200.0f, sorted[SCENE_WIN];
    for (int i = 0; i < nb; ++i) {
        float l = b[i].lvl, th = b[i].low - b[i].high;
        sl += l;
        sl2 += (double)l * l;
        sth += th;
        sth2 += (double)th * th;
        smh += b[i].mid - b[i].high;
        sz += b[i].zcr;
        sz2 += (double)b[i].zcr * b[i].zcr;
        if (i)
            sd += fabsf(l - b[i - 1].lvl);
        if (l > mx)
            mx = l;
        sorted[i] = l;
    }
    double mean = sl / nb, var = sl2 / nb - mean * mean;
    for (int i = 1; i < nb; ++i)
        ac += (b[i].lvl - mean) * (b[i - 1].lvl - mean);
    scene_sort(sorted, nb);
    int quiet = 0;
    for (int i = 0; i < nb; ++i)
        quiet += b[i].lvl < mx - 20.0f;
    double mth = sth / nb, mz = sz / nb;
    f[0] = (float)mean;                                         /* level, dB */
    f[1] = (float)sqrt(var > 0 ? var : 0);                      /* how much it moves */
    f[2] = sorted[(nb * 9) / 10] - sorted[nb / 10];             /* 10-90 % range */
    f[3] = (float)(sd / (nb - 1));                              /* block-to-block change */
    f[4] = (float)mth;                                          /* low vs high band */
    f[5] = (float)(smh / nb);                                   /* mid vs high band */
    f[6] = (float)sqrt(fmax(sth2 / nb - mth * mth, 0));         /* how the tilt moves */
    f[7] = (float)mz;                                           /* crossing rate */
    f[8] = (float)sqrt(fmax(sz2 / nb - mz * mz, 0));            /* how steady it is */
    f[9] = (float)quiet / nb;                                   /* share of pauses */
    f[10] = var > 1e-6 ? (float)(ac / ((nb - 1) * var)) : 1.0f; /* smoothness of the level */
    f[11] = mx - (float)mean;                                   /* peaks above the mean */
}

/* Streaming: push blocks one at a time; every SCENE_HOP blocks (once a full window is in) it fills f and
 * returns 1. hearing-scene and the host tool both go through this, so they window the sound identically. */
#define SCENE_HOP 31 /* a decision every ~0.5 s */

struct scene_tracker {
    struct scene_state s;
    struct scene_block ring[SCENE_WIN];
    long blocks;
};

static inline void scene_reset(struct scene_tracker *t)
{
    memset(t, 0, sizeof *t);
}

static inline int scene_push(struct scene_tracker *t, const float *x, float *f)
{
    scene_block_features(&t->s, x, SCENE_FRAMES, &t->ring[t->blocks % SCENE_WIN]);
    ++t->blocks;
    if (t->blocks < SCENE_WIN || t->blocks % SCENE_HOP)
        return 0;
    struct scene_block ordered[SCENE_WIN];
    for (int i = 0; i < SCENE_WIN; ++i)
        ordered[i] = t->ring[(t->blocks + i) % SCENE_WIN];
    scene_window_features(ordered, SCENE_WIN, f);
    return 1;
}

#endif
