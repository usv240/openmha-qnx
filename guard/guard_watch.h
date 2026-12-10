/*
 * guard_watch.h - the watchdog's decision: is a client that has not answered hung, or only starved?
 * Plain C with no QNX headers, so it is tested on any computer (guard/tests).
 *
 * The guard asks the kernel for the client thread's state (DCMD_PROC_TIDSTATUS) and how much CPU time
 * it used since the last look. A client is only stopped when stopping it can help:
 *   - stopped (SIGSTOP) or blocked on anything else for longer than the watchdog time: hung, stop it;
 *   - ready to run but given no CPU: starved by higher-priority work. Killing it would not help (its
 *     replacement would starve too) and its teardown would also wait for the CPU; wait instead;
 *   - running, and using most of the CPU time since the last look, without answering: a livelock,
 *     stop it;
 *   - blocked on the guard itself (sending it the block, or waiting for its reply): the wait is the
 *     guard's, for instance while it restarts the sound device, not openMHA's; wait;
 *   - blocked (on a mutex, a condition variable, another thread's reply) while another thread of the
 *     same openMHA is ready to run and gets no CPU: it waits for a starved thread, so it is starved too.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef GUARD_WATCH_H
#define GUARD_WATCH_H

#include <stdint.h>

enum guard_thread_state {
    GUARD_TH_RUNNING,
    GUARD_TH_READY,
    GUARD_TH_STOPPED,
    GUARD_TH_BLOCKED,
    GUARD_TH_GONE,
    GUARD_TH_ON_GUARD,     /* send- or reply-blocked on the guard's own process */
    GUARD_TH_ON_STARVED,   /* blocked while another of its threads is ready and gets no CPU */
};
enum guard_verdict { GUARD_WAIT, GUARD_STARVED, GUARD_HUNG, GUARD_LIVELOCK };

/* cpu_ns: CPU time the thread used during the last interval_ns. */
static inline enum guard_verdict guard_judge(enum guard_thread_state s, uint64_t cpu_ns, uint64_t interval_ns)
{
    switch (s) {
    case GUARD_TH_GONE:
        return GUARD_WAIT; /* its disconnect pulse follows */
    case GUARD_TH_ON_GUARD:
        return GUARD_WAIT;
    case GUARD_TH_ON_STARVED:
        return GUARD_STARVED;
    case GUARD_TH_STOPPED:
    case GUARD_TH_BLOCKED:
        return GUARD_HUNG;
    case GUARD_TH_READY:
    case GUARD_TH_RUNNING:
        /* Using more than half of the time on a CPU without answering: a livelock. */
        return cpu_ns * 2 > interval_ns ? GUARD_LIVELOCK : GUARD_STARVED;
    }
    return GUARD_WAIT;
}

#endif
