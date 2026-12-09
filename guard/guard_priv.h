/*
 * guard_priv.h - how hearing-guard gives up root (QNX procmgr abilities). Shared by hearing-guard and
 * priv-probe, which applies exactly this and then tries what the guard must and must not be able to do.
 *
 * Started as root, the process becomes `uid` (and gid, no supplementary groups) and keeps two abilities,
 * locked so they cannot be widened later:
 *   PROCMGR_AID_XPROCESS_QUERY  read another user's thread state from /proc (the watchdog)
 *   PROCMGR_AID_SIGNAL          signal another user's process, subrange SIGKILL..SIGKILL: SIGKILL only
 * and PROCMGR_AID_SETUID is denied and locked: no way back to root.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef GUARD_PRIV_H
#define GUARD_PRIV_H

#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/procmgr.h>
#include <unistd.h>

static inline int guard_drop_root(const char *who, uid_t uid)
{
    int err = procmgr_ability(0,
        PROCMGR_ADN_NONROOT | PROCMGR_AOP_ALLOW | PROCMGR_AOP_LOCK | PROCMGR_AID_XPROCESS_QUERY,
        PROCMGR_ADN_NONROOT | PROCMGR_AOP_ALLOW | PROCMGR_AOP_LOCK | PROCMGR_AOP_SUBRANGE | PROCMGR_AID_SIGNAL,
        (uint64_t)SIGKILL, (uint64_t)SIGKILL,
        PROCMGR_ADN_NONROOT | PROCMGR_AOP_DENY | PROCMGR_AOP_LOCK | PROCMGR_AID_SETUID,
        PROCMGR_AID_EOL);
    if (err != EOK) {
        fprintf(stderr, "%s: procmgr_ability: %s\n", who, strerror(err));
        return -1;
    }
    if (setgroups(0, NULL) != 0 || setgid((gid_t)uid) != 0 || setuid(uid) != 0) {
        fprintf(stderr, "%s: cannot become uid %d: %s\n", who, (int)uid, strerror(errno));
        return -1;
    }
    return 0;
}

#endif
