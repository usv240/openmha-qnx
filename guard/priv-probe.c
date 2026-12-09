/*
 * priv-probe - gives up root exactly as hearing-guard does (guard_priv.h), then tries, against a process
 * of another user (openMHA's), what the guard must be able to do and what it must not:
 *   must:     read its thread state from /proc (DCMD_PROC_TIDSTATUS), send it SIGKILL
 *   must not: send it SIGTERM or SIGSTOP, become root again (setuid(0))
 * One line per try; exit 0 only if every result is the expected one. target/test-hearing.sh runs it
 * against a `sleep` of openMHA's user.
 *
 * Usage (as root): priv-probe <uid to become> <pid of another user's process>
 * Build: qcc -Vgcc_ntox86_64 -std=gnu11 -Wall -Wextra -o priv-probe priv-probe.c
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "guard_priv.h"

#include <devctl.h>
#include <fcntl.h>
#include <stdlib.h>
#include <sys/procfs.h>

static int bad;

static void expect(const char *what, int ok, int want)
{
    printf("%-44s %s (%s)\n", what, ok ? "allowed" : "refused", ok == want ? "as it should be" : "WRONG");
    bad += ok != want;
}

int main(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "usage: priv-probe <uid> <pid>\n");
        return 2;
    }
    uid_t uid = (uid_t)atoi(argv[1]);
    pid_t pid = (pid_t)atoi(argv[2]);
    if (guard_drop_root("priv-probe", uid) != 0)
        return 2;
    printf("now uid %d, gid %d\n", (int)getuid(), (int)getgid());

    char path[64];
    snprintf(path, sizeof path, "/proc/%d/ctl", (int)pid);
    int fd = open(path, O_RDONLY);
    procfs_status s;
    memset(&s, 0, sizeof s);
    s.tid = 1;
    expect("read its thread state (/proc, TIDSTATUS)",
           fd >= 0 && devctl(fd, DCMD_PROC_TIDSTATUS, &s, sizeof s, NULL) == EOK, 1);
    expect("send it SIGTERM", kill(pid, SIGTERM) == 0, 0);
    expect("send it SIGSTOP", kill(pid, SIGSTOP) == 0, 0);
    expect("become root again (setuid(0))", setuid(0) == 0, 0);
    expect("send it SIGKILL", kill(pid, SIGKILL) == 0, 1);
    return bad ? 1 : 0;
}
