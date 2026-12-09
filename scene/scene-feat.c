/*
 * scene-feat - the host side of scene_features.h, for training (tools: scene/train.py).
 *
 * Reads clips from stdin, each a little-endian int32 sample count followed by that many float32 samples
 * (48 kHz mono, full scale 1.0), and prints one line of SCENE_NFEAT features per decision, prefixed by the
 * clip's index. The feature state is reset at each clip, as hearing-scene starts fresh.
 *
 *   gcc -O2 -o scene-feat scene/scene-feat.c -lm
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include "scene_features.h"

int main(void)
{
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
#endif
    static struct scene_tracker t;
    float block[SCENE_FRAMES], f[SCENE_NFEAT];
    int32_t n;
    for (long clip = 0; fread(&n, sizeof n, 1, stdin) == 1; ++clip) {
        scene_reset(&t);
        for (int32_t done = 0; done + SCENE_FRAMES <= n; done += SCENE_FRAMES) {
            if (fread(block, sizeof(float), SCENE_FRAMES, stdin) != SCENE_FRAMES)
                return 1;
            if (scene_push(&t, block, f)) {
                printf("%ld", clip);
                for (int i = 0; i < SCENE_NFEAT; ++i)
                    printf(" %.6g", f[i]);
                putchar('\n');
            }
        }
        int rest = n % SCENE_FRAMES;
        if (rest && fread(block, sizeof(float), (size_t)rest, stdin) != (size_t)rest)
            return 1;
    }
    return 0;
}
