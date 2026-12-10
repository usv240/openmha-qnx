/*
 * Host tests for panel/fit.h: the starting gain table from a hearing test.
 *   cc -std=gnu11 -Wall -Wextra -Werror -o test_fit test_fit.c && ./test_fit
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "../fit.h"

#include <string.h>

static int fails, checks;

static void expect(int ok, const char *what)
{
    ++checks;
    if (!ok) {
        ++fails;
        printf("FAIL %s\n", what);
    }
}

static void table(const char *audiogram, const char *want, int want_capped, const char *what)
{
    int thr[2][FIT_FREQS], g[4][3];
    char got[128];
    if (fit_parse(audiogram, thr) != 0) {
        expect(0, what);
        return;
    }
    int capped = fit_table(thr, -10, 30, g);
    fit_format(g, got, sizeof got);
    expect(strcmp(got, want) == 0 && capped == want_capped, what);
    if (strcmp(got, want) != 0 || capped != want_capped)
        printf("     %s -> %s, %d capped (want %s, %d)\n", audiogram, got, capped, want, want_capped);
}

int main(void)
{
    /* normal hearing: no gain */
    table("0,0,0,0,0,0,0,0", "[[0 0 0];[0 0 0];[0 0 0];[0 0 0]]", 0, "normal hearing gets no gain");
    /* a flat 40 dB loss: 26 / 20 / 8 in every band (half-gain for speech) */
    table("40,40,40,40,40,40,40,40", "[[26 20 8];[26 20 8];[26 20 8];[26 20 8]]", 0,
          "flat 40 dB HL: half the loss for speech, more for soft, less for loud");
    /* the usual age-related shape: mild in the lows, moderate in the highs, one ear worse */
    table("20,25,45,60,25,30,50,65", "[[15 11 5];[30 26 11];[18 14 6];[30 29 12]]", 2,
          "sloping loss: more gain above 2 kHz; soft high gains held to 30 dB");
    /* a severe loss: every soft and speech gain capped, nothing above 30 dB is sent */
    table("80,85,90,95,80,85,90,95", "[[30 30 17];[30 30 19];[30 30 17];[30 30 19]]", 8,
          "severe loss: capped at the chain's 30 dB, never beyond");
    /* better than average hearing (negative dB HL) */
    table("-10,-10,-10,-10,-10,-10,-10,-10", "[[0 0 0];[0 0 0];[0 0 0];[0 0 0]]", 0,
          "hearing better than 0 dB HL gets no gain, not a cut");

    /* every table is inside [-10, 30] for every audiogram on a 5 dB grid (spot check across the range) */
    int bad = 0, n = 0;
    for (int a = FIT_MIN_HL; a <= FIT_MAX_HL; a += 5)
        for (int b = FIT_MIN_HL; b <= FIT_MAX_HL; b += 5) {
            int thr[2][FIT_FREQS] = { { a, b, a, b }, { b, a, b, a } }, g[4][3];
            fit_table(thr, -10, 30, g);
            for (int r = 0; r < 4; ++r)
                for (int c = 0; c < 3; ++c) {
                    ++n;
                    bad += g[r][c] < -10 || g[r][c] > 30 || (c && g[r][c] > g[r][c - 1]);
                }
        }
    expect(bad == 0, "every gain within [-10, 30], and soft >= speech >= loud, over a 5 dB grid");

    /* malformed or out-of-range audiograms are refused */
    int thr[2][FIT_FREQS];
    const char *refused[] = { "", "40", "40,40,40,40,40,40,40", "40,40,40,40,40,40,40,40,40", "40,40,40,40,40,40,40,x",
                              "40,40,40,40,40,40,40,121", "40,40,40,40,40,40,40,-11", "40;40,40,40,40,40,40,40",
                              "40,40,40,40,40,40,40,40 ", "40,,40,40,40,40,40,40" };
    for (size_t i = 0; i < sizeof refused / sizeof *refused; ++i)
        expect(fit_parse(refused[i], thr) != 0, refused[i]);

    printf("fit: %d checks over %d grid gains, %d failed\n", checks, n, fails);
    return fails ? 1 : 0;
}
