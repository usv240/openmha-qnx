/*
 * Host tests for policy.c (the rules of /dev/mha). No QNX needed:
 *   make -C mha-resmgr/tests          (gcc, with AddressSanitizer and UBSan where available)
 *
 * Part 1: a table of lines with the expected verdict, including every bypass found while building the
 *         manager (white space around '.', $[..] substitutions, ${..} environment expansion, ?addsubst,
 *         ?read/?save variants, control characters, hex/inf/nan numbers).
 * Part 2: a differential property test. Random lines are built from fragments that matter to openMHA's
 *         parser; for every line the policy accepts, an independent model of how openMHA resolves the line
 *         (mha_parser.cpp: split at the first of ".=?", trim white space with isspace, recurse) must agree
 *         that the line does not touch a locked setting, that a limit-rule variable gets only in-range
 *         numbers, and that a query is read-only.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "../policy.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures, checks;

/* The policy that /dev/mha runs with on the device (target/slm-hearing.xml). */
static struct policy device_policy(void)
{
    struct policy p;
    memset(&p, 0, sizeof p);
    policy_add_rule(&p, "mha.mhachain.volume.gains:-40:0");
    policy_add_rule(&p, "mha.mhachain.overlapadd.mhachain.dc.gtdata:-10:30");
    p.allow[p.nallow++] = "mha.mhachain.rec_in.record";
    p.allow[p.nallow++] = "mha.mhachain.rec_out.record";
    p.deny[p.ndeny++] = "cmd=";
    return p;
}

/* The deny-list-only policy used by target/test-resmgr.sh. */
static struct policy deny_policy(void)
{
    struct policy p;
    memset(&p, 0, sizeof p);
    policy_add_rule(&p, "mha.sine.lev:0:85");
    p.deny[p.ndeny++] = "cmd=quit";
    p.deny[p.ndeny++] = "mha.calib_out";
    p.deny[p.ndeny++] = "io.";
    return p;
}

static void expect(const struct policy *p, const char *line, int accept, const char *want_canon)
{
    char canon[POLICY_LINE_MAX], why[512];
    int rule;
    const char *r = policy_check(p, line, canon, &rule, why, sizeof why);
    ++checks;
    if ((r == NULL) != accept) {
        ++failures;
        printf("FAIL %s: \"%s\" (%s)\n", accept ? "should pass" : "should be refused", line, r ? r : "accepted");
    } else if (accept && want_canon && strcmp(canon, want_canon) != 0) {
        ++failures;
        printf("FAIL canonical form of \"%s\" is \"%s\", want \"%s\"\n", line, canon, want_canon);
    }
}

static void table(void)
{
    struct policy d = device_policy(), x = deny_policy();
    const char *V = "mha.mhachain.volume.gains", *G = "mha.mhachain.overlapadd.mhachain.dc.gtdata";
    char b[512];

    /* wearer settings within the rules */
    snprintf(b, sizeof b, "%s=[-20 -20]", V);                 expect(&d, b, 1, b);
    snprintf(b, sizeof b, "  %s = [ -20  -20 ] ", V);         expect(&d, b, 1, NULL);
    snprintf(b, sizeof b, "%s=[0 -40]", V);                   expect(&d, b, 1, NULL);
    snprintf(b, sizeof b, "%s=[[20 10 0];[25 15 5];[20 10 0];[25 15 5]]", G); expect(&d, b, 1, b);
    snprintf(b, sizeof b, "%s=[-1e1 -2.5E+1]", V);            expect(&d, b, 1, NULL);
    expect(&d, "mha.mhachain.rec_in.record=yes", 1, NULL);
    /* out of range, malformed numbers */
    snprintf(b, sizeof b, "%s=[6 6]", V);                     expect(&d, b, 0, NULL);
    snprintf(b, sizeof b, "%s=[0 0.0001]", V);                expect(&d, b, 0, NULL);
    snprintf(b, sizeof b, "%s=[-41 0]", V);                   expect(&d, b, 0, NULL);
    snprintf(b, sizeof b, "%s=[1e999 0]", V);                 expect(&d, b, 0, NULL);
    snprintf(b, sizeof b, "%s=[inf 0]", V);                   expect(&d, b, 0, NULL);
    snprintf(b, sizeof b, "%s=[nan nan]", V);                 expect(&d, b, 0, NULL);
    snprintf(b, sizeof b, "%s=[0x10 0]", V);                  expect(&d, b, 0, NULL);
    snprintf(b, sizeof b, "%s=[--5 0]", V);                   expect(&d, b, 0, NULL);
    snprintf(b, sizeof b, "%s=", V);                          expect(&d, b, 0, NULL);
    snprintf(b, sizeof b, "%s=[]", V);                        expect(&d, b, 0, NULL);
    snprintf(b, sizeof b, "%s=[-20 -20] # comment", V);       expect(&d, b, 0, NULL);
    snprintf(b, sizeof b, "%s=[[40 10 0];[25 15 5]]", G);     expect(&d, b, 0, NULL);
    /* the same variable spelled with white space around '.' (openMHA trims it): rule still applies */
    expect(&d, "mha . mhachain.volume . gains=[6 6]", 0, NULL);
    expect(&d, "mha\t.mhachain.volume.gains =[6 6]", 0, NULL);
    expect(&d, "mha . mhachain.volume . gains=[-6 -6]", 1, "mha.mhachain.volume.gains=[-6 -6]");
    /* default deny (-a): everything else is read-only, however it is spelled */
    expect(&d, "mha.calib_out.softclip.hardlimit=1", 0, NULL);
    expect(&d, "mha. calib_out.softclip.hardlimit=1", 0, NULL);
    expect(&d, "mha.mhachain.rec_in.prefix=/data/evil-", 0, NULL);
    /* an allow prefix covers whole names: rec_in.record, not a longer name that starts with it */
    expect(&d, "mha.mhachain.rec_in.record=yes", 1, NULL);
    expect(&d, "mha.mhachain.rec_in.recordx=yes", 0, NULL);
    expect(&d, "mha.mhachain.rec_in.record_path=/data/evil", 0, NULL);
    expect(&d, "io.priority=0", 0, NULL);
    expect(&d, "cmd=quit", 0, NULL);
    expect(&d, "cmd = quit", 0, NULL);
    expect(&d, "mha.mhachain.algos=[identity]", 0, NULL);
    /* substitutions and environment expansion happen inside openMHA after the check */
    expect(&d, "mha?addsubst:C calib_out", 0, NULL);
    expect(&d, "mha.$[C].softclip.hardlimit=0.9", 0, NULL);
    expect(&d, "mha.${HOME}=1", 0, NULL);
    snprintf(b, sizeof b, "%s=[$[V] 0]", V);                  expect(&d, b, 0, NULL);
    /* queries: read-only ones pass, everything else is refused */
    expect(&d, "mha.calib_out.softclip.hardlimit?val", 1, NULL);
    /* queries that list a whole subtree are refused: they hold /dev/mha while openMHA writes them out */
    expect(&d, "mha.calib_out.softclip.hardlimit?", 0, NULL);
    expect(&d, "?", 0, NULL);
    expect(&d, " ? ", 0, NULL);
    expect(&d, "mha?", 0, NULL);
    expect(&d, "?allvars", 0, NULL);
    expect(&d, "mha?listid", 0, NULL);
    expect(&d, "mha?entries", 0, NULL);
    expect(&d, "mha?subst", 0, NULL);
    expect(&d, "mha.calib_out?range", 1, NULL);
    expect(&d, "mha?version", 1, NULL);
    expect(&d, "mha.calib_out?help", 1, NULL);
    expect(&d, "mha . calib_out ? val", 1, "mha.calib_out?val");
    expect(&d, "?cmds", 1, NULL);
    expect(&d, "mha?read:/tmp/evil.cfg", 0, NULL);
    expect(&d, "mha ? read : /tmp/evil.cfg", 0, NULL);
    expect(&d, "?save:/tmp/x.cfg", 0, NULL);
    expect(&d, "?saveshort:/tmp/x.cfg", 0, NULL);
    expect(&d, "?savemons:/tmp/x.cfg", 0, NULL);
    expect(&d, "mha?nosuchquery", 0, NULL);
    expect(&d, "mha.x?val=1", 0, NULL);
    /* control characters: openMHA keeps a '\r' inside a line */
    snprintf(b, sizeof b, "%s=[0 0]\rmha.calib_out.do_clipping=no", V); expect(&d, b, 0, NULL);
    snprintf(b, sizeof b, "%s=[0\x01 0]", V);                expect(&d, b, 0, NULL);
    /* malformed lines */
    expect(&d, "mha", 0, NULL);
    expect(&d, "=1", 0, NULL);
    expect(&d, "mha..x=1", 0, NULL);
    expect(&d, ".mha=1", 0, NULL);
    expect(&d, "mha.x-y=1", 0, NULL);

    /* deny-list-only policy */
    expect(&x, "mha.sine.lev=70", 1, NULL);
    expect(&x, "mha.sine.lev=90", 0, NULL);
    expect(&x, "mha.sine.f=440", 1, NULL);
    expect(&x, "mha.calib_out.softclip.hardlimit=1", 0, NULL);
    expect(&x, "mha . calib_out.softclip.hardlimit=1", 0, NULL);
    expect(&x, "io.priority=0", 0, NULL);
    expect(&x, "io . priority=0", 0, NULL);
    expect(&x, "io=0", 0, NULL);
    expect(&x, "cmd=quit", 0, NULL);
    expect(&x, "cmd= quit", 0, NULL);

    /* rule parsing */
    struct policy q;
    memset(&q, 0, sizeof q);
    ++checks;
    if (policy_add_rule(&q, "a.b:-1:1") != 0 || policy_add_rule(&q, "a.b:1:-1") == 0 ||
        policy_add_rule(&q, "a.b:x:1") == 0 || policy_add_rule(&q, "a.b:1") == 0 || policy_add_rule(&q, ":0:1") == 0) {
        ++failures;
        printf("FAIL rule parsing\n");
    }
}

/* ---------- model of openMHA's parser (libmha/src/mha_parser.cpp) ---------- */

static void mtrim(char *s)
{
    size_t n = strlen(s), i = 0;
    while (n && isspace((unsigned char)s[n - 1]))
        s[--n] = '\0';
    while (isspace((unsigned char)s[i]))
        ++i;
    memmove(s, s + i, strlen(s + i) + 1);
}

/* Resolves a line the way openMHA's parser walks its tree: at each node split at the first of ".=?",
 * trim both sides, descend on '.'. Returns the operator ('=' or '?', or 0), the resolved path and the
 * right-hand side. Lines containing '$' or control characters are never accepted, so substitution is
 * not modelled. */
static char model(const char *line, char *path, char *rval)
{
    char s[POLICY_LINE_MAX];
    snprintf(s, sizeof s, "%s", line);
    path[0] = '\0';
    char *cur = s;
    for (;;) {
        size_t k = strcspn(cur, ".=?");
        char op = cur[k];
        char lval[POLICY_LINE_MAX];
        memcpy(lval, cur, k);
        lval[k] = '\0';
        mtrim(lval);
        if (*lval) {
            if (*path)
                strcat(path, ".");
            strcat(path, lval);
        }
        if (op != '.') {
            snprintf(rval, POLICY_LINE_MAX, "%s", op ? cur + k + 1 : "");
            mtrim(rval);
            return op;
        }
        cur += k + 1;
    }
}

/* Numbers as openMHA reads a float vector/matrix (istream >> float): decimal only. */
static int model_in_range(const char *v, double lo, double hi)
{
    for (const char *p = v; *p;) {
        if (strchr(" \t[];,", *p)) {
            ++p;
            continue;
        }
        char *end;
        double x = strtod(p, &end);
        if (end == p)
            return 0;
        if (!(x >= lo && x <= hi))
            return 0;
        p = end;
    }
    return 1;
}

static const char *const fragments[] = {
    "mha", "mhachain", "volume", "gains", "overlapadd", "dc", "gtdata", "calib_out", "softclip", "hardlimit",
    "rec_in", "record", "prefix", "io", "priority", "cmd", "quit", ".", ".", ".", "=", "=", "?", " ", " ",
    "\t", "[", "]", ";", "-", "0", "5", "-20", "6", "30", "1e3", "0x1", "inf", "val", "read:", "save:",
    "addsubst:", "help", ":", "#", "yes", "$[", "${", "}", "\r", "..", "_",
};

static unsigned long long rng = 0x9e3779b97f4a7c15ULL;
static unsigned rnd(unsigned n)
{
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return (unsigned)(rng % n);
}

static int starts(const char *s, const char *p) { return strncmp(s, p, strlen(p)) == 0; }
/* The model's allow rule: whole names only (a.b allows a.b and a.b.c, not a.bc). */
static int allowed_by(const char *path, const char *prefix)
{
    size_t pl = strlen(prefix), nl = strlen(path);
    if (pl == 0 || pl > nl || strncmp(path, prefix, pl) != 0)
        return 0;
    return pl == nl || prefix[pl - 1] == '.' || path[pl] == '.';
}

/* Checks one line against the model. Returns NULL if the policy refused it or if its verdict is
 * consistent with what openMHA would do, else what went wrong. */
static const char *consistent(const struct policy *p, const char *line, int *was_accepted)
{
    char canon[POLICY_LINE_MAX], why[512], path[POLICY_LINE_MAX], rval[POLICY_LINE_MAX];
    int rule;
    *was_accepted = 0;
    if (policy_check(p, line, canon, &rule, why, sizeof why))
        return NULL;
    *was_accepted = 1;
    /* What openMHA does with the original line and with the canonical line must be the same. */
    char op = model(line, path, rval), path2[POLICY_LINE_MAX], rval2[POLICY_LINE_MAX];
    char op2 = model(canon, path2, rval2);
    if (op != op2 || strcmp(path, path2) || strcmp(rval, rval2))
        return "canonical line resolves differently";
    for (const char *c = line; *c; ++c)
        if (*c == '$' || ((unsigned char)*c < 0x20 && *c != '\t'))
            return "accepted a '$' or a control character";
    if (op == '?') {
        char cmd[POLICY_LINE_MAX];
        snprintf(cmd, sizeof cmd, "%s", rval);
        cmd[strcspn(cmd, ":")] = '\0';
        mtrim(cmd);
        if (!strcmp(cmd, "read") || !strncmp(cmd, "save", 4) || !strcmp(cmd, "addsubst"))
            return "accepted a writing query";
        return NULL;
    }
    if (op != '=')
        return "accepted a line without an operator";
    char full[2 * POLICY_LINE_MAX], dotted[POLICY_LINE_MAX + 2];
    snprintf(full, sizeof full, "%s=%s", path, rval);
    snprintf(dotted, sizeof dotted, "%s.", path);
    for (int i = 0; i < p->ndeny; ++i)
        if (starts(full, p->deny[i]) || starts(dotted, p->deny[i]))
            return "wrote under a denied prefix";
    int ruled = 0;
    for (int i = 0; i < p->nrules; ++i)
        if (!strcmp(path, p->rules[i].var)) {
            ruled = 1;
            if (!model_in_range(rval, p->rules[i].min, p->rules[i].max))
                return "limit-rule variable got an out-of-range value";
        }
    if (p->nallow && !ruled) {
        for (int i = 0; i < p->nallow; ++i)
            if (allowed_by(path, p->allow[i]))
                return NULL;
        return "wrote a setting that is not allowed";
    }
    return NULL;
}

static void properties(const struct policy *p, long iterations, const char *label)
{
    long accepted = 0;
    const unsigned nf = sizeof fragments / sizeof *fragments;
    const char *seeds[] = {"mha.mhachain.volume.gains=", "mha.mhachain.overlapadd.mhachain.dc.gtdata=",
                           "mha.calib_out.", "mha", "io.", "mha.mhachain.rec_in.", "mha.sine.lev=", ""};
    for (long it = 0; it < iterations; ++it) {
        char line[512];
        snprintf(line, sizeof line, "%s", seeds[rnd(sizeof seeds / sizeof *seeds)]);
        for (unsigned n = rnd(12); n; --n)
            strncat(line, fragments[rnd(nf)], sizeof line - strlen(line) - 1);
        int acc;
        const char *bad = consistent(p, line, &acc);
        accepted += acc;
        ++checks;
        if (bad) {
            ++failures;
            printf("FAIL property (%s): \"%s\"\n", bad, line);
            if (failures > 20)
                return;
        }
    }
    printf("property test (%s): %ld random lines, %ld accepted, all consistent with openMHA's parser\n", label,
           iterations, accepted);
}

#ifndef POLICY_TEST_NO_MAIN
int main(int argc, char **argv)
{
    long n = argc > 1 ? atol(argv[1]) : 300000;
    table();
    struct policy d = device_policy(), x = deny_policy();
    properties(&d, n, "device policy");
    properties(&x, n, "deny-list policy");
    printf("%d checks, %d failed\n", checks, failures);
    return failures != 0;
}
#endif
