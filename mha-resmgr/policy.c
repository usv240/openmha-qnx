/*
 * policy.c - the rules mha-resmgr applies to every line before it reaches openMHA.
 *
 * The check works on the line as openMHA's parser will see it, not on the raw text:
 *   - openMHA trims white space around every '.', '=' and '?', so "mha . calib_out" names the same
 *     variable as "mha.calib_out". The name is put into canonical form (white space removed, only
 *     letters, digits, '_' and '.') and the canonical line is what gets sent.
 *   - openMHA expands "$[name]" substitutions (defined with ?addsubst) and "${VAR}" environment
 *     variables after this check would have run, so a line containing '$' is refused.
 *   - openMHA reads one command per '\n' and keeps a '\r' or other control character inside a line,
 *     so control characters are refused.
 *   - Queries ("name?cmd") pass only if cmd is on a read-only list; ?read, ?save, ?addsubst and any
 *     command not on the list are refused.
 *   - Values of limit-rule variables may hold plain decimal numbers only (no hex, inf or nan), and
 *     every number must be within the rule's range.
 *   - With allow prefixes (-a), writes are refused by default.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "policy.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Read-only query commands of openMHA's parser (libmha/src/mha_parser.cpp, activate_query) that answer
 * with one value or one short description. The read-only queries that list a whole subtree are refused:
 * "" ("name?" dumps the configuration under name), "entries", "listid", "subst" and "allvars". /dev/mha
 * serves its clients one at a time, and an outside fuzzer (resfuzz, docs/independent-checks.md) found that
 * one "?" held it for 0.36-0.49 s on QEMU while openMHA wrote out its whole configuration, so a client
 * could keep the panel and the classifier waiting by asking again and again. Every client here asks
 * "name?val". */
static const char *const read_only_queries[] = {
    "val", "type", "perm", "help", "cmds", "range", "id", "version",
};

static const char *refuse(char *why, size_t whylen, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(why, whylen, fmt, ap);
    va_end(ap);
    return why;
}

static int starts_with(const char *s, const char *prefix)
{
    return strncmp(s, prefix, strlen(prefix)) == 0;
}

/* An allow prefix names a variable or a part of the tree, whole names only: "a.b" allows a.b and
 * a.b.c, not a.bc. (Deny prefixes stay plain text prefixes: denying more is the safe side.) */
static int under(const char *name, size_t nl, const char *prefix)
{
    size_t pl = strlen(prefix);
    if (pl == 0 || pl > nl || strncmp(name, prefix, pl) != 0)
        return 0;
    return pl == nl || prefix[pl - 1] == '.' || name[pl] == '.';
}

int policy_add_rule(struct policy *p, const char *spec)
{
    const char *a = strchr(spec, ':');
    const char *b = a ? strchr(a + 1, ':') : NULL;
    if (!a || !b || a == spec || p->nrules >= POLICY_MAX || (size_t)(a - spec) >= sizeof p->rules[0].var)
        return -1;
    char *end;
    double min = strtod(a + 1, &end);
    if (end != b)
        return -1;
    double max = strtod(b + 1, &end);
    if (*end || end == b + 1 || !(min <= max))
        return -1;
    struct policy_rule *r = &p->rules[p->nrules++];
    memcpy(r->var, spec, (size_t)(a - spec));
    r->var[a - spec] = '\0';
    r->min = min;
    r->max = max;
    return 0;
}

/* Checks every number in a limit-rule variable's value. Allowed: decimal numbers, white space, and the
 * vector and matrix punctuation [ ] ; , */
static const char *check_numbers(const struct policy_rule *r, const char *v, char *why, size_t whylen)
{
    int numbers = 0;
    while (*v) {
        if (strchr(" \t[];,", *v)) {
            ++v;
            continue;
        }
        size_t n = strspn(v, "0123456789+-.eE");
        if (n == 0 || n >= 64)
            return refuse(why, whylen, "refused: %s takes decimal numbers only (limit rule)", r->var);
        char tok[64], *end;
        memcpy(tok, v, n);
        tok[n] = '\0';
        double x = strtod(tok, &end);
        if (end == tok || *end)
            return refuse(why, whylen, "refused: %s: \"%s\" is not a number", r->var, tok);
        if (!(x >= r->min && x <= r->max))
            return refuse(why, whylen, "refused: %s = %g is outside the allowed range [%g, %g]", r->var, x, r->min,
                          r->max);
        ++numbers;
        v += n;
    }
    if (!numbers)
        return refuse(why, whylen, "refused: %s needs a value (limit rule)", r->var);
    return NULL;
}

/* out = a + sep + b, NUL-terminated; returns -1 (out empty) if it would not fit in cap bytes. */
static int join(char *out, size_t cap, const char *a, size_t al, char sep, const char *b, size_t bl)
{
    if (al + 1 + bl >= cap) {
        out[0] = '\0';
        return -1;
    }
    memcpy(out, a, al);
    out[al] = sep;
    memcpy(out + al + 1, b, bl);
    out[al + 1 + bl] = '\0';
    return 0;
}

const char *policy_check(const struct policy *p, const char *line, char *canon, int *rule, char *why,
                         size_t whylen)
{
    *rule = -1;
    canon[0] = '\0';
    size_t len = strlen(line);
    if (len >= POLICY_LINE_MAX - 1)
        return refuse(why, whylen, "refused: line too long");
    for (const char *c = line; *c; ++c)
        if ((unsigned char)*c < 0x20 ? *c != '\t' : *c == 0x7f)
            return refuse(why, whylen, "refused: control characters are not allowed");
    if (strchr(line, '$'))
        return refuse(why, whylen, "refused: '$' is not allowed (openMHA would expand it after this check)");

    /* Split at the first '=' or '?', as openMHA's parser does. */
    size_t k = strcspn(line, "=?");
    char op = line[k];
    if (!op)
        return refuse(why, whylen, "refused: a line must be an assignment (name = value) or a query (name?)");

    /* Canonical name: only [A-Za-z0-9_.] with no empty component. White space is dropped where openMHA
     * trims it (at the ends and next to '.'); inside a name component it is refused. */
    char name[POLICY_LINE_MAX];
    size_t nl = 0;
    int gap = 0;
    for (size_t i = 0; i < k; ++i) {
        unsigned char c = (unsigned char)line[i];
        if (isspace(c)) {
            gap = 1;
            continue;
        }
        if (!(isalnum(c) || c == '_' || c == '.'))
            return refuse(why, whylen, "refused: '%c' is not allowed in a variable name", c);
        if (gap && nl && name[nl - 1] != '.' && c != '.')
            return refuse(why, whylen, "refused: white space inside a variable name");
        gap = 0;
        name[nl++] = (char)c;
    }
    name[nl] = '\0';
    if (nl && (name[0] == '.' || name[nl - 1] == '.' || strstr(name, "..")))
        return refuse(why, whylen, "refused: malformed variable name \"%s\"", name);

    const char *rest = line + k + 1;
    if (op == '?') {
        /* Query command: up to ':' with white space trimmed, as openMHA's op_query reads it. */
        while (isspace((unsigned char)*rest))
            ++rest;
        size_t cl = strcspn(rest, ":");
        while (cl && isspace((unsigned char)rest[cl - 1]))
            --cl;
        for (size_t i = 0; i < sizeof read_only_queries / sizeof *read_only_queries; ++i)
            if (strlen(read_only_queries[i]) == cl && strncmp(rest, read_only_queries[i], cl) == 0) {
                if (join(canon, POLICY_LINE_MAX, name, nl, '?', rest, strlen(rest)))
                    return refuse(why, whylen, "refused: line too long");
                return NULL;
            }
        return refuse(why, whylen, "refused: query \"?%.*s\" is not allowed here (read-only queries only)",
                      (int)(cl > 40 ? 40 : cl), rest);
    }

    /* Assignment. The value is trimmed as openMHA trims it. */
    if (!nl)
        return refuse(why, whylen, "refused: assignment without a variable name");
    while (isspace((unsigned char)*rest))
        ++rest;
    size_t rl = strlen(rest);
    while (rl && isspace((unsigned char)rest[rl - 1]))
        --rl;
    char dotted[POLICY_LINE_MAX];
    if (join(canon, POLICY_LINE_MAX, name, nl, '=', rest, rl) || join(dotted, sizeof dotted, name, nl, '.', "", 0))
        return refuse(why, whylen, "refused: line too long");
    for (int i = 0; i < p->ndeny; ++i)
        if (starts_with(canon, p->deny[i]) || starts_with(dotted, p->deny[i]))
            return refuse(why, whylen, "refused: \"%s\" is locked (deny rule \"%s\")", name, p->deny[i]);
    for (int i = 0; i < p->nrules; ++i)
        if (strcmp(name, p->rules[i].var) == 0) {
            const char *r = check_numbers(&p->rules[i], rest, why, whylen);
            if (r)
                return r;
            *rule = i;
            return NULL;
        }
    if (p->nallow) {
        for (int i = 0; i < p->nallow; ++i)
            if (under(name, nl, p->allow[i]))
                return NULL;
        return refuse(why, whylen, "refused: \"%s\" is not one of the settings that may be changed here", name);
    }
    return NULL;
}
