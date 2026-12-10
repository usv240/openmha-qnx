#!/usr/bin/env python3
"""make-day.py - a "day" for hearing-scene: a minute through five places, as a raw file the guard plays.

    python scene/make-day.py VOICES_DIR day.raw

A quiet room (10 s), a conversation (12 s), a cafeteria (12 s), music (12 s) and a conversation again
(12 s), built with scene/train.py's generators from the voice train.py holds out, so the classifier has
never heard this talker. 48 kHz stereo s16, the format of hearing-guard's -t file: input.
day-places.txt, next to the output, lists when each place starts. Synthetic, like the training data.

SPDX-License-Identifier: AGPL-3.0-or-later
"""
import glob
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import train  # noqa: E402


def quiet_room(rng, n, v):
    return train.set_level(train.room_noise(rng, n), -62)


def conversation(rng, n, v):
    return train.set_level(v.speech(rng, n), -26, voiced=True) + train.set_level(train.room_noise(rng, n), -48)


def cafeteria(rng, n, v):
    return (train.set_level(v.babble(rng, n, 7), -24) + train.set_level(train.clinks(rng, n), -32)
            + train.set_level(v.speech(rng, n), -22, voiced=True))


def music(rng, n, v):
    train.CLIP_S = n / train.RATE
    return train.set_level(train.music(rng, n), -24)


PLACES = [(quiet_room, "quiet", "a quiet room", 10), (conversation, "everyday", "a conversation", 12),
          (cafeteria, "noisy", "a cafeteria", 12), (music, "music", "music", 12),
          (conversation, "everyday", "a conversation", 12)]


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    files = sorted(glob.glob(os.path.join(sys.argv[1], "*.wav")))
    held = sorted({os.path.basename(f).split("-")[0] for f in files})[-1]
    voices = train.Voices([f for f in files if os.path.basename(f).startswith(held + "-")])
    rng = np.random.default_rng(2026)
    parts, marks, t = [], [], 0.0
    fade = int(0.05 * train.RATE)
    for make, cls, label, secs in PLACES:
        x = make(rng, int(secs * train.RATE), voices)
        x[:fade] *= np.linspace(0, 1, fade)
        x[-fade:] *= np.linspace(1, 0, fade)
        parts.append(x)
        marks.append("%.1f %s %s" % (t, cls, label))
        t += secs
    y = np.clip(np.concatenate(parts), -1, 1)
    np.repeat((y * 32767).astype("<i2")[:, None], 2, axis=1).tofile(sys.argv[2])
    places = os.path.join(os.path.dirname(os.path.abspath(sys.argv[2])), "day-places.txt")
    with open(places, "w", newline="\n") as f:
        f.write("\n".join(marks) + "\n")
    print("%s: %.1f s, %s" % (sys.argv[2], len(y) / train.RATE, ", ".join(m.split(" ", 2)[2] for m in marks)))


if __name__ == "__main__":
    main()
