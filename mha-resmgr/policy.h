/*
 * policy.h - the rules mha-resmgr applies to every line before it reaches openMHA.
 *
 * Plain C with no QNX headers, so the same code is unit-tested and fuzzed on any host
 * (mha-resmgr/tests) and runs inside the resource manager on QNX.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef MHA_POLICY_H
#define MHA_POLICY_H

#include <stddef.h>

#define POLICY_MAX 32
#define POLICY_LINE_MAX 4096

struct policy_rule {
    char var[256];
    double min, max;
};

struct policy {
    struct policy_rule rules[POLICY_MAX]; /* -l var:min:max: every number in the value must be in range */
    int nrules;
    const char *deny[POLICY_MAX];          /* -x prefix: assignments starting with it are refused */
    int ndeny;
    const char *allow[POLICY_MAX];         /* -a prefix: if any is given, an assignment must be to a */
    int nallow;                            /*   limit-rule variable or start with an allowed prefix */
};

/* Adds a limit rule from "var:min:max". Returns 0, or -1 if the text is malformed or the table is full. */
int policy_add_rule(struct policy *p, const char *spec);

/* Checks one line (without its line ending).
 *
 * Returns NULL if the line may be sent; canon (at least POLICY_LINE_MAX bytes) then holds the line in the
 * canonical form that must be sent instead of the original, and *rule is the index of the limit rule
 * that governs it (an assignment to a limit-rule variable), or -1.
 * Otherwise returns a message saying why the line is refused; it lives in why (whylen bytes). */
const char *policy_check(const struct policy *p, const char *line, char *canon, int *rule, char *why,
                         size_t whylen);

#endif
