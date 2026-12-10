/*
 * guard_msg.h - the messages between openMHA (its MHAIOqnxmsg IO library) and hearing-guard.
 *
 * One exchange per audio block, over QNX message passing:
 *   openMHA   MsgSendv(hello)                 -> guard replies with input block 0
 *   openMHA   MsgSendv(block: output of n)    -> guard replies with input block n+1
 * The output of block n must arrive before the guard's deadline for block n, or the guard plays its
 * fallback for that block. All samples are 32-bit float, interleaved, full scale = 1.0.
 *
 * openMHA's copy of these definitions is in mha/plugins/io/src/MHAIOqnxmsg.cpp (patch 0008).
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef GUARD_MSG_H
#define GUARD_MSG_H

#include <stdint.h>

/* Above _IO_MAX (0x1FF), so never confused with the resource-manager messages a name_open() sends. */
#define GUARD_MSG_HELLO 0x4801u
#define GUARD_MSG_BLOCK 0x4802u
/* A safety alert: frames = repeats of the chime (guard_dsp.h), channels = 0, no data. Accepted only
 * from the alert user (hearing-guard -a); the guard replies at once, before the chime is played. */
#define GUARD_MSG_ALERT 0x4803u
#define GUARD_MAGIC 0x31474d48u /* "HMG1" */

struct guard_hdr {
    uint16_t type;     /* GUARD_MSG_HELLO or GUARD_MSG_BLOCK (replies: GUARD_MSG_BLOCK) */
    uint16_t channels; /* samples per frame */
    uint32_t frames;   /* frames in the data that follows (0 in a hello) */
    uint32_t seq;      /* reply: number of the input block; block: the number it answers */
    uint32_t magic;    /* GUARD_MAGIC */
};

#endif
