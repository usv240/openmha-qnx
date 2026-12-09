/*
 * test_guard_dsp.c - host tests for hearing-guard's sample processing (guard_dsp.h): whatever openMHA
 * sends, every sample the guard plays is finite and within the ceiling.
 *
 * Usage: test_guard_dsp [random samples, default 1000000]
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "../guard_dsp.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static long checks, failed;

#define CHECK(cond, ...)                                                                                        \
    do {                                                                                                       \
        ++checks;                                                                                              \
        if (!(cond)) {                                                                                         \
            ++failed;                                                                                          \
            printf("FAIL line %d: ", __LINE__);                                                                \
            printf(__VA_ARGS__);                                                                               \
            printf("\n");                                                                                      \
        }                                                                                                      \
    } while (0)

static uint64_t rng = 0x9e3779b97f4a7c15ull;
static uint32_t next32(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return (uint32_t)(rng >> 16);
}

/* Any 32-bit pattern as a float: NaNs, infinities, subnormals and huge values included. */
static float any_float(void)
{
    uint32_t u = next32();
    float f;
    memcpy(&f, &u, sizeof f);
    return f;
}

static void table(void)
{
    const float c = 0.2f;
    struct { float in, out; int changed; } t[] = {
        { 0.0f, 0.0f, 0 },          { 0.1f, 0.1f, 0 },        { -0.1f, -0.1f, 0 },
        { 0.2f, 0.2f, 0 },          { -0.2f, -0.2f, 0 },      { 0.3f, 0.2f, 1 },
        { -0.3f, -0.2f, 1 },        { 1e30f, 0.2f, 1 },       { -1e30f, -0.2f, 1 },
        { INFINITY, 0.2f, 1 },      { -INFINITY, -0.2f, 1 },  { NAN, 0.0f, 1 },
        { 1e-40f, 1e-40f, 0 },
    };
    for (size_t i = 0; i < sizeof t / sizeof *t; ++i) {
        float x = t[i].in;
        int ch = guard_limit(&x, c);
        CHECK(x == t[i].out && ch == t[i].changed, "limit(%g) = %g (changed %d), want %g (%d)", (double)t[i].in,
              (double)x, ch, (double)t[i].out, t[i].changed);
    }

    /* Fallback at -6 dB, then the ceiling. */
    float in[4] = { 0.1f, -0.1f, 0.9f, -0.9f }, out[4];
    guard_fallback(in, out, 4, powf(10.0f, -6.0f / 20.0f));
    long n = guard_limit_block(out, 4, c);
    CHECK(fabsf(out[0] - 0.0501f) < 1e-3f && fabsf(out[1] + 0.0501f) < 1e-3f, "fallback -6 dB: %g %g",
          (double)out[0], (double)out[1]);
    CHECK(out[2] == c && out[3] == -c && n == 2, "fallback then ceiling: %g %g (%ld changed)", (double)out[2],
          (double)out[3], n);

    /* S16 conversion. */
    int16_t s[6];
    float f[6] = { 0.0f, 1.0f, -1.0f, 0.2f, 2.0f, NAN };
    guard_to_s16(f, s, 6);
    CHECK(s[0] == 0 && s[1] == 32767 && s[2] == -32767 && s[3] == 6553 && s[4] == 32767 && s[5] == 0,
          "to_s16: %d %d %d %d %d %d", s[0], s[1], s[2], s[3], s[4], s[5]);
    int16_t s2[3] = { -32768, 0, 32767 };
    float f2[3];
    guard_from_s16(s2, f2, 3);
    CHECK(f2[0] == -1.0f && f2[1] == 0.0f && f2[2] < 1.0f && f2[2] > 0.9999f, "from_s16: %g %g %g", (double)f2[0],
          (double)f2[1], (double)f2[2]);
}

/* Property: for random blocks of arbitrary bit patterns and random ceilings, the guard's output is
 * finite, within the ceiling, and unchanged where the input already was; the change count is exact. */
static void properties(long samples)
{
    enum { B = 1536 };
    static float x[B], orig[B];
    static int16_t s[B];
    long done = 0;
    while (done < samples) {
        float c = (float)(next32() % 1000 + 1) / 1000.0f; /* 0.001 ... 1.0 */
        for (int i = 0; i < B; ++i) {
            uint32_t k = next32() % 4;
            orig[i] = k == 0 ? any_float() : k == 1 ? (float)((int)(next32() % 4001) - 2000) / 1000.0f
                    : k == 2 ? c : -c;
            x[i] = orig[i];
        }
        long changed = guard_limit_block(x, B, c), expect = 0;
        for (int i = 0; i < B; ++i) {
            int inside = orig[i] == orig[i] && orig[i] <= c && orig[i] >= -c;
            expect += !inside;
            if (!(isfinite(x[i]) && x[i] <= c && x[i] >= -c) || (inside && x[i] != orig[i])) {
                CHECK(0, "sample %g with ceiling %g became %g", (double)orig[i], (double)c, (double)x[i]);
                return;
            }
        }
        CHECK(changed == expect, "changed %ld, expected %ld", changed, expect);
        guard_to_s16(x, s, B);
        int16_t lim = (int16_t)lrintf(c * 32767.0f);
        for (int i = 0; i < B; ++i)
            if (s[i] > lim || s[i] < -lim) {
                CHECK(0, "S16 sample %d beyond the ceiling %d", s[i], lim);
                return;
            }
        checks += B;
        done += B;
    }
    printf("property test: %ld random samples (any bit pattern, random ceilings): all finite and within the "
           "ceiling, in float and in S16\n", done);
}

int main(int argc, char **argv)
{
    long samples = argc > 1 ? atol(argv[1]) : 1000000;
    table();
    properties(samples);
    printf("%ld checks, %ld failed\n", checks, failed);
    return failed != 0;
}
