/*
 * scene_ring.h - the input blocks hearing-guard shares with hearing-scene, in QNX shared memory.
 *
 * hearing-guard (the only writer) creates /hearing-input with mode 0644: other users may map it read-only
 * and nothing else. Each block it gives openMHA is also copied here as mono, and seq counts the blocks
 * written. A reader copies the blocks it has not seen and then checks seq again: if the writer has gone
 * round the ring past a block meanwhile, that block is thrown away. The reader never writes, never blocks
 * the guard and is never waited for: the guard's cost is one 3 KB copy per 16 ms block.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef SCENE_RING_H
#define SCENE_RING_H

#include <stdatomic.h>
#include <stdint.h>

#define SCENE_RING_NAME "/hearing-input"
#define SCENE_RING_MAGIC 0x53434e31u /* "SCN1" */
#define SCENE_RING_FRAMES 768
#define SCENE_RING_SLOTS 128 /* about 2 s */

struct scene_ring {
    uint32_t magic, frames, slots, rate;
    _Atomic uint64_t seq; /* blocks written so far; block k is in slot k % slots */
    float block[SCENE_RING_SLOTS][SCENE_RING_FRAMES];
};

#endif
