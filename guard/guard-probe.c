/*
 * guard-probe - connect to hearing-guard the way openMHA does, and say whether it would be served.
 * Used by target/test-hearing.sh: a non-root user must be refused (EPERM), and a second client must be
 * refused while openMHA is connected (EBUSY).
 *
 * Usage: guard-probe [name]      exit 0 served, 1 refused, 2 no guard
 * Build: qcc -Vgcc_ntox86_64 -Wall -Wextra -o guard-probe guard-probe.c
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "guard_msg.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>

int main(int argc, char **argv)
{
    const char *name = argc > 1 ? argv[1] : "hearing-guard";
    int coid = name_open(name, 0);
    if (coid == -1) {
        printf("guard-probe: no %s: %s\n", name, strerror(errno));
        return 2;
    }
    struct guard_hdr h = { GUARD_MSG_HELLO, 2, 768, 0, GUARD_MAGIC }, rh;
    static float block[768 * 2];
    iov_t s[1], r[2];
    SETIOV(&s[0], &h, sizeof h);
    SETIOV(&r[0], &rh, sizeof rh);
    SETIOV(&r[1], block, sizeof block);
    if (MsgSendv(coid, s, 1, r, 2) == -1) {
        printf("guard-probe: refused: %s\n", strerror(errno));
        return 1;
    }
    printf("guard-probe: served (input block %u)\n", rh.seq);
    return 0;
}
