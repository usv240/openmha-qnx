/*
 * guard_client.h - put any audio processing behind hearing-guard: connect once, then one call per block.
 *
 * openMHA is one client (its MHAIOqnxmsg IO library speaks the same two messages); any other supplier's
 * code can be another, and gets the same guarantees without any change to the guard: if it is late,
 * hangs, dies or sends something unplayable, the guard plays the standby's block or the microphone
 * instead, and the warning chime and the output ceiling are applied after whatever it sends.
 *
 *   struct guard_client g;
 *   float buf[GUARD_CLIENT_FRAMES * GUARD_CLIENT_CHANNELS];
 *   if (guard_client_open(&g, NULL, buf) == 0)       // buf now holds input block 0
 *       for (;;) {
 *           process(buf);                              // in place, under 14 ms
 *           if (guard_client_block(&g, buf, buf) != 0) // send it, receive the next input block
 *               break;
 *       }
 *
 * The guard serves one user (hearing-guard -u, openMHA's on this image) and two clients at a time (the
 * active one and a hot standby). Blocks are 768 frames of 2-channel float, full scale 1.0, every 16 ms.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef GUARD_CLIENT_H
#define GUARD_CLIENT_H

#include "guard_msg.h"

#include <errno.h>
#include <sys/dispatch.h>
#include <sys/neutrino.h>

#define GUARD_CLIENT_CHANNELS 2
#define GUARD_CLIENT_FRAMES 768

struct guard_client {
    int coid;
    struct guard_hdr in; /* header of the last input block received; in.seq is the block to answer */
};

/* Connect to the guard (name NULL: "hearing-guard") and receive input block 0 into in.
 * Returns 0, or -1 with errno: ENOENT no guard, EPERM not the user it serves, EBUSY two clients already
 * served, EINVAL a block format it does not play. */
static inline int guard_client_open(struct guard_client *g, const char *name, float *in)
{
    g->coid = name_open(name ? name : "hearing-guard", 0);
    if (g->coid == -1)
        return -1;
    struct guard_hdr h = { GUARD_MSG_HELLO, GUARD_CLIENT_CHANNELS, GUARD_CLIENT_FRAMES, 0, GUARD_MAGIC };
    iov_t s[1], r[2];
    SETIOV(&s[0], &h, sizeof h);
    SETIOV(&r[0], &g->in, sizeof g->in);
    SETIOV(&r[1], in, sizeof(float) * GUARD_CLIENT_CHANNELS * GUARD_CLIENT_FRAMES);
    if (MsgSendv(g->coid, s, 1, r, 2) == -1) {
        int e = errno;
        name_close(g->coid);
        g->coid = -1;
        errno = e;
        return -1;
    }
    return 0;
}

/* Send the output for the input block last received, and receive the next input block into in.
 * out and in may be the same buffer. Blocks until the guard has the next input (every 16 ms).
 * Returns 0, or -1 with errno (the guard went away, or refused the block). */
static inline int guard_client_block(struct guard_client *g, const float *out, float *in)
{
    struct guard_hdr h = { GUARD_MSG_BLOCK, GUARD_CLIENT_CHANNELS, GUARD_CLIENT_FRAMES, g->in.seq, GUARD_MAGIC };
    iov_t s[2], r[2];
    SETIOV(&s[0], &h, sizeof h);
    SETIOV(&s[1], (void *)(uintptr_t)out, sizeof(float) * GUARD_CLIENT_CHANNELS * GUARD_CLIENT_FRAMES);
    SETIOV(&r[0], &g->in, sizeof g->in);
    SETIOV(&r[1], in, sizeof(float) * GUARD_CLIENT_CHANNELS * GUARD_CLIENT_FRAMES);
    return MsgSendv(g->coid, s, 2, r, 2) == -1 ? -1 : 0;
}

static inline void guard_client_close(struct guard_client *g)
{
    if (g->coid != -1)
        name_close(g->coid);
    g->coid = -1;
}

#endif
