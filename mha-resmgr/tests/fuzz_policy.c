/*
 * libFuzzer target for policy.c: arbitrary bytes become one line (cut at the first newline, as
 * mha-resmgr splits writes). Any line the policy accepts must pass the same consistency check against a
 * model of openMHA's parser that test_policy.c uses; a violation aborts.
 *   make -C mha-resmgr/tests fuzz FUZZ_SECONDS=60
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#define POLICY_TEST_NO_MAIN
#include "test_policy.c"

int LLVMFuzzerTestOneInput(const unsigned char *data, size_t size);

int LLVMFuzzerTestOneInput(const unsigned char *data, size_t size)
{
    static struct policy d, x;
    static int ready;
    if (!ready) {
        d = device_policy();
        x = deny_policy();
        ready = 1;
    }
    char line[1024];
    size_t n = size < sizeof line - 1 ? size : sizeof line - 1;
    memcpy(line, data, n);
    line[n] = '\0';
    line[strcspn(line, "\n")] = '\0';
    int acc;
    const char *bad = consistent(&d, line, &acc);
    if (!bad)
        bad = consistent(&x, line, &acc);
    if (bad) {
        fprintf(stderr, "policy inconsistency (%s): \"%s\"\n", bad, line);
        abort();
    }
    return 0;
}
