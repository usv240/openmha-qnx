/*
 * test_guard_dsp.c - host tests for hearing-guard's sample processing (guard_dsp.h): whatever openMHA
 * sends, every sample the guard plays is finite and within the ceiling.
 *
 * Usage: test_guard_dsp [random samples, default 1000000]
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "../guard_dsp.h"
#include "../guard_watch.h"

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

/* The test signals, the level meter and the peak finder (guard_dsp.h), and the watchdog's decision
 * (guard_watch.h). */
static void signals_and_watchdog(void)
{
    enum { F = 768, C = 2 };
    static float b[F * C];
    struct guard_test t;
    /* tone at -20 dB RMS: every block (after the first) measures -20 dB, never a gap */
    guard_test_init(&t, GUARD_TEST_TONE, -20.0f, 48000);
    float lo = 0, hi = -300;
    for (long k = 1; k <= 200; ++k) {
        int click = guard_test_block(&t, b, F, C, k);
        float db = guard_rms_db(b, F * C);
        lo = k == 1 || db < lo ? db : lo;
        hi = db > hi ? db : hi;
        CHECK(!click, "tone block %ld reported a click", k);
    }
    CHECK(lo > -20.5f && hi < -19.5f, "tone -20 dB RMS: blocks measure %.2f to %.2f dB", (double)lo, (double)hi);
    /* click at -6 dB peak: one sample at the start of every 64th block, nothing else */
    guard_test_init(&t, GUARD_TEST_CLICK, -6.0f, 48000);
    for (long k = 1; k <= 130; ++k) {
        int click = guard_test_block(&t, b, F, C, k);
        float peak;
        long at = guard_peak(b, F, C, &peak);
        if (k % GUARD_CLICK_EVERY == 0)
            CHECK(click && at == 0 && fabsf(peak - 0.5012f) < 1e-3f && b[1] == b[0],
                  "click block %ld: click %d at %ld peak %g", k, click, at, (double)peak);
        else
            CHECK(!click && peak == 0, "quiet block %ld: click %d peak %g", k, click, (double)peak);
    }
    /* peak finder: largest magnitude in channel 0 only */
    for (int i = 0; i < F * C; ++i)
        b[i] = 0;
    b[2 * 300] = -0.7f;
    b[2 * 500 + 1] = 0.9f; /* channel 1: ignored */
    float peak;
    CHECK(guard_peak(b, F, C, &peak) == 300 && peak == 0.7f, "peak at 300 (0.7), got %g", (double)peak);
    CHECK(guard_rms_db(b, 0) == -200.0f && guard_rms_db((float[]){ 0, 0 }, 2) == -200.0f, "silence is -200 dB");
    /* watchdog: kill only when it helps */
    const uint64_t I = 500000000u; /* a 500 ms look */
    CHECK(guard_judge(GUARD_TH_STOPPED, 0, I) == GUARD_HUNG, "SIGSTOPped client is hung");
    CHECK(guard_judge(GUARD_TH_BLOCKED, 0, I) == GUARD_HUNG, "client blocked elsewhere is hung");
    CHECK(guard_judge(GUARD_TH_READY, 0, I) == GUARD_STARVED, "ready client with no CPU is starved");
    CHECK(guard_judge(GUARD_TH_READY, I / 10, I) == GUARD_STARVED, "ready client with a little CPU is starved");
    CHECK(guard_judge(GUARD_TH_RUNNING, I, I) == GUARD_LIVELOCK, "client on a CPU all the time is livelocked");
    CHECK(guard_judge(GUARD_TH_READY, I * 3 / 4, I) == GUARD_LIVELOCK, "client mostly on a CPU is livelocked");
    CHECK(guard_judge(GUARD_TH_GONE, 0, I) == GUARD_WAIT, "gone client: wait for its disconnect pulse");
    CHECK(guard_judge(GUARD_TH_ON_GUARD, 0, I) == GUARD_WAIT, "client blocked on the guard itself: the wait is the guard's");
    CHECK(guard_judge(GUARD_TH_ON_STARVED, 0, I) == GUARD_STARVED, "client waiting for its own starved thread is starved");
    printf("test signals, level meter, peak finder, watchdog decision: checked\n");
}

/* The fallback's compressor: below the threshold nothing changes, above it the level grows 1/ratio dB
 * per dB once the envelope has settled, and it never makes anything louder or non-finite. */
static void compressor(void)
{
    enum { F = 768, C = 2 };
    static float b[F * C];
    struct guard_comp c;
    const float levels[] = { -40, -30, -20, -10, -6 };
    for (unsigned li = 0; li < sizeof levels / sizeof *levels; ++li) {
        guard_comp_init(&c, -20.0f, 3.0f, 48000);
        double ph = 0;
        float amp = powf(10.0f, levels[li] / 20.0f), out_peak = 0;
        for (int k = 0; k < 40; ++k) { /* 640 ms: the 100 ms release has long settled */
            for (int f = 0; f < F; ++f, ph += 2 * M_PI * 1000.0 / 48000)
                b[f * C] = b[f * C + 1] = amp * (float)sin(ph);
            guard_compress(&c, b, F, C);
            if (k == 39)
                for (int i = 0; i < F * C; ++i)
                    out_peak = fabsf(b[i]) > out_peak ? fabsf(b[i]) : out_peak;
        }
        float want = levels[li] <= -20 ? levels[li] : -20.0f + (levels[li] + 20.0f) / 3.0f;
        float got = 20.0f * log10f(out_peak);
        CHECK(fabsf(got - want) < 0.6f, "1 kHz at %g dB peak: out %.2f dB, want %.2f", (double)levels[li],
              (double)got, (double)want);
    }
    /* any input: output finite where the input was, and never louder than the input */
    guard_comp_init(&c, -30.0f, 4.0f, 48000);
    for (int k = 0; k < 200; ++k) {
        static float in[F * C];
        for (int i = 0; i < F * C; ++i)
            b[i] = in[i] = (next32() & 7) ? (float)((int32_t)next32()) / 2147483648.0f : any_float();
        guard_compress(&c, b, F, C);
        for (int i = 0; i < F * C; ++i) {
            if (isfinite(in[i]))
                CHECK(isfinite(b[i]) && fabsf(b[i]) <= fabsf(in[i]), "sample %g became %g", (double)in[i], (double)b[i]);
        }
    }
    /* ratio 1: off */
    guard_comp_init(&c, -40.0f, 1.0f, 48000);
    b[0] = 0.9f;
    guard_compress(&c, b, 1, 1);
    CHECK(b[0] == 0.9f, "ratio 1 changed a sample");
    printf("fallback compressor: checked\n");
}

static void loudness_match(void)
{
    struct guard_match m = { 0, 0 };
    CHECK(guard_match_gain_db(&m, 0.0f) == 0.0f, "unseen: not the maximum");
    for (int k = 0; k < 300; ++k) /* openMHA turns speech at -27 dB down by 7 dB */
        guard_match_update(&m, -27.0f, -34.0f);
    CHECK(fabsf(guard_match_gain_db(&m, 0.0f) + 7.0f) < 0.01f, "matched %g, want -7", (double)guard_match_gain_db(&m, 0.0f));
    CHECK(guard_match_gain_db(&m, -10.0f) == -10.0f, "the maximum does not cap it");
    for (int k = 0; k < 300; ++k) /* quiet blocks and silence do not move it */
        guard_match_update(&m, -70.0f, 0.0f), guard_match_update(&m, -200.0f, -200.0f);
    CHECK(fabsf(guard_match_gain_db(&m, 0.0f) + 7.0f) < 0.01f, "moved by quiet blocks");
    for (int k = 0; k < 300; ++k) /* a gain of +12 dB is capped at the maximum */
        guard_match_update(&m, -40.0f, -28.0f);
    CHECK(guard_match_gain_db(&m, 0.0f) == 0.0f, "above the maximum: %g", (double)guard_match_gain_db(&m, 0.0f));
    for (int k = 0; k < 300; ++k) /* and a huge cut at -40 dB */
        guard_match_update(&m, -20.0f, -110.0f);
    CHECK(guard_match_gain_db(&m, 0.0f) == -40.0f, "below -40: %g", (double)guard_match_gain_db(&m, 0.0f));
    /* any levels: the gain stays finite and within [-40, max] */
    struct guard_match a = { 0, 0 };
    for (int k = 0; k < 100000; ++k) {
        guard_match_update(&a, any_float(), any_float());
        float g = guard_match_gain_db(&a, 6.0f);
        CHECK(isfinite(g) && g >= -40.0f && g <= 6.0f, "gain %g out of range", (double)g);
    }
    printf("fallback loudness match: checked\n");
}

static void broken_blocks(void)
{
    static float b[1536];
    for (int i = 0; i < 1536; ++i)
        b[i] = 0.19f * (float)sin(i * 0.1);
    CHECK(!guard_block_broken(b, 1536), "a sane block called broken");
    b[700] = 1.0f;
    CHECK(!guard_block_broken(b, 1536), "full scale called broken");
    const float bad[] = { NAN, INFINITY, -INFINITY, 1.0001f, -3.0f, 1e30f };
    for (unsigned k = 0; k < sizeof bad / sizeof *bad; ++k) {
        b[1535] = bad[k];
        CHECK(guard_block_broken(b, 1536), "%g not called broken", (double)bad[k]);
        b[1535] = 0;
    }
    for (int k = 0; k < 100000; ++k) { /* any one sample: broken exactly when not within [-1, 1] */
        float x = any_float();
        b[k % 1536] = x;
        CHECK(guard_block_broken(b, 1536) == !(fabsf(x) <= 1.0f), "sample %g", (double)x);
        b[k % 1536] = 0;
    }
    printf("broken blocks: checked\n");
}

/* The safety chime: refused out of range; one repeat lasts 500 ms (32 blocks of 768 frames); its peak
 * is the requested level; it has no clicks; the rest of the sound is ducked by 12 dB while it plays and
 * comes back afterwards; and mixed into any block, then limited, every sample stays within the ceiling. */
static void chime(void)
{
    enum { F = 768, C = 2 };
    static float b[F * C];
    struct guard_chime c;
    memset(&c, 0, sizeof c);
    CHECK(guard_chime_start(&c, 0, -20.0f, 48000) == -1 && guard_chime_start(&c, GUARD_CHIME_MAX_REPEATS + 1, -20.0f, 48000) == -1 &&
          guard_chime_start(&c, 1, 3.0f, 48000) == -1 && guard_chime_start(&c, 1, NAN, 48000) == -1 && !guard_chime_active(&c),
          "out-of-range chime requests accepted");
    CHECK(guard_chime_mix(&c, b, F, C, NULL) == 0 && b[0] == 0.0f, "an idle chime changed a block");
    CHECK(guard_chime_start(&c, 1, -20.0f, 48000) == 0 && guard_chime_active(&c), "chime did not start");
    int blocks = 0;
    float peak = 0, jump = 0, prev = 0;
    for (int k = 0; k < 40; ++k) {
        memset(b, 0, sizeof b);
        blocks += guard_chime_mix(&c, b, F, C, NULL);
        for (int f = 0; f < F; ++f) {
            peak = fabsf(b[f * C]) > peak ? fabsf(b[f * C]) : peak;
            jump = fabsf(b[f * C] - prev) > jump ? fabsf(b[f * C] - prev) : jump;
            prev = b[f * C];
            CHECK(b[f * C] == b[f * C + 1], "channels differ");
        }
    }
    CHECK(blocks == 32, "one repeat took %d blocks, want 32 (500 ms)", blocks);
    CHECK(fabsf(peak - 0.1f) < 0.002f, "peak %g, want 0.1 (-20 dB)", (double)peak);
    CHECK(jump < 0.015f, "a step of %g between samples: a click", (double)jump);
    /* ducking: a steady 0.05 during the chime's pause is at -12 dB, and whole again 10 ms after the end */
    CHECK(guard_chime_start(&c, 1, -20.0f, 48000) == 0, "restart");
    for (int k = 0; k < 32; ++k) {
        for (int i = 0; i < F * C; ++i)
            b[i] = 0.05f;
        guard_chime_mix(&c, b, F, C, NULL);
        if (k == 30) /* 470 ms in: the pause after the two notes */
            CHECK(fabsf(b[0] - 0.05f * powf(10.0f, -12.0f / 20.0f)) < 1e-4f, "ducked to %g", (double)b[0]);
    }
    for (int i = 0; i < F * C; ++i)
        b[i] = 0.05f;
    guard_chime_mix(&c, b, F, C, NULL);
    CHECK(b[F * C - 1] == 0.05f && !guard_chime_active(&c), "not back to full level after the chime: %g", (double)b[F * C - 1]);
    /* a loud rest (NHTSA 22V-063: a sound played over the warning): a 300 Hz sine at 0.9, then limited at
     * 0.2 as the guard does. With the fixed 12 dB duck alone the chime would be under it; with the extra
     * duck every block with a note in it is at least 9.5 dB under the notes, nothing under a note
     * reaches the ceiling (it would be clipped), and the chime's peak is still its own -20 dB. */
    static float note[F];
    float worst = 99.0f, top = 0.0f;
    long measured = 0;
    double ph = 0.0;
    CHECK(guard_chime_start(&c, 2, -20.0f, 48000) == 0, "restart, loud");
    for (int k = 0; k < 70; ++k) {
        for (int f = 0; f < F; ++f, ph += 2 * 3.14159265358979323846 * 300.0 / 48000.0)
            b[f * C] = b[f * C + 1] = 0.9f * (float)sin(ph);
        int on = guard_chime_mix(&c, b, F, C, note);
        guard_limit_block(b, F * C, 0.2f);
        float db, pk;
        if (on && guard_chime_clearance(&c, b, note, F, C, &db, &pk) >= F / 2) {
            ++measured;
            worst = db < worst ? db : worst;
            top = pk > top ? pk : top;
        }
    }
    float plain = 20.0f * log10f(0.1f / 0.70710678f) - 20.0f * log10f(0.9f / 0.70710678f * powf(10.0f, -12.0f / 20.0f));
    CHECK(measured >= 30 && worst >= 9.5f && top < 0.2f,
          "loud rest: %ld blocks measured, least clearance %.1f dB, peak under the notes %g", measured, (double)worst,
          (double)top);
    /* a block the device never took (hearing-guard.c): the chime is put back as it was before the block,
     * and mixing the next block gives exactly what the lost one held */
    static float lost[F * C];
    CHECK(guard_chime_start(&c, 1, -20.0f, 48000) == 0, "restart, replay");
    for (int k = 0; k < 5; ++k) {
        memset(b, 0, sizeof b);
        guard_chime_mix(&c, b, F, C, NULL);
    }
    const struct guard_chime before = c;
    memset(lost, 0, sizeof lost);
    guard_chime_mix(&c, lost, F, C, NULL);
    c = before;
    memset(b, 0, sizeof b);
    guard_chime_mix(&c, b, F, C, NULL);
    CHECK(memcmp(b, lost, sizeof b) == 0, "the replayed block differs from the lost one");
        printf("safety chime over a loud rest (a 300 Hz sine at 0.9): in %ld blocks, the rest at least %.1f dB under the "
           "notes; with only the fixed 12 dB duck it would be %.1f dB over them\n",
           measured, (double)worst, (double)-plain);
    /* any block, any repeat count: after the guard's limiter every sample is finite and within the ceiling */
    for (int k = 0; k < 400; ++k) {
        if (!guard_chime_active(&c))
            guard_chime_start(&c, 1 + (int)(next32() % GUARD_CHIME_MAX_REPEATS), -(float)(next32() % 61), 48000);
        for (int i = 0; i < F * C; ++i)
            b[i] = (next32() & 7) ? (float)((int32_t)next32()) / 2147483648.0f : any_float();
        guard_chime_mix(&c, b, F, C, NULL);
        guard_limit_block(b, F * C, 0.2f);
        for (int i = 0; i < F * C; ++i)
            if (!(isfinite(b[i]) && fabsf(b[i]) <= 0.2f))
                CHECK(0, "chime block sample %g beyond the ceiling", (double)b[i]);
    }
    printf("safety chime: checked\n");
}

int main(int argc, char **argv)
{
    long samples = argc > 1 ? atol(argv[1]) : 1000000;
    table();
    signals_and_watchdog();
    compressor();
    loudness_match();
    broken_blocks();
    chime();
    properties(samples);
    printf("%ld checks, %ld failed\n", checks, failed);
    return failed != 0;
}
