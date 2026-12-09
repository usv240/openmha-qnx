/*
 * labmsg.h - the one message guard.c and proc.c exchange: a block of audio.
 *   proc   MsgSend(block: its output for block n)  ->  guard replies with block n+1 (the input)
 * The first send (seq 0) only says "I am here".
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef LABMSG_H
#define LABMSG_H

#include <stdint.h>

#define LAB_MSG_SAMPLES (768 * 2) /* one 16 ms block of 2-channel audio: LAB_PERIOD * LAB_CHANNELS in labpcm.h */

#define LAB_GUARD_NAME "lab-guard"
#define LAB_MSG_BLOCK 0x4c01 /* above _IO_MAX (0x1ff): never mistaken for a resource-manager message */

struct lab_block {
    uint16_t type; /* LAB_MSG_BLOCK */
    uint16_t pad;
    uint32_t seq;  /* the input block's number; a client sends back the number it answers */
    int16_t pcm[LAB_MSG_SAMPLES];
};

#endif
