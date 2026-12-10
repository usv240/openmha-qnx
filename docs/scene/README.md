# The scene classifier on the live chain

[`day.mp4`](day.mp4) is a minute through five places, played through the hearing chain on QNX 8.0 (QEMU)
in place of the microphone, with [`hearing-scene`](../../scene/hearing-scene.c) choosing the program as
it goes ([`target/scene-demo.sh`](../../target/scene-demo.sh)). Top: what the guard played. Middle: the
classifier's probabilities every 0.5 s. Bottom: the program openMHA ran, read back through `/dev/mha`.

![spectrogram, scene probabilities and the program in openMHA over a minute](day.png)

From [`day.txt`](day.txt):

| place begins | program set | after |
|---|---|---|
| 0 s, a quiet room | quiet | 4.3 s |
| 10 s, a conversation | everyday | 5.2 s |
| 22 s, a cafeteria | noisy | 5.9 s |
| 34 s, music | music | 8.5 s |
| 46 s, a conversation | everyday | 5.1 s |

Every place got its program, and no change went to a program that did not fit. A change waits until one
scene has led the averaged probabilities for 3 s, so it comes seconds after the place changes; hearing
aids switch slowly on purpose, since a program that flips back and forth is worse than one that is late.
The music is the slowest. Coming from the cafeteria, the classifier wavers between noisy and music for
a few seconds (middle panel), so no scene leads for 3 s and the noisy program stays on for the first 8.5 s
of the music: the listener gets more compression of loud sounds than the music program would give. That
is a late switch, not a wrong one, and the price of the hysteresis; music that follows noise is the
hardest case for 12 features over 1 s windows, and a longer window for the music class is the next
thing to try.

At the end the classifier is made to propose a 40 dB table for "noisy" (the fitted limit is 30 dB), as a
corrupted model would ([`scene-demo.txt`](scene-demo.txt)):

```
program noisy: refused by /dev/mha: Operation not permitted: refused: mha.mhachain.overlapadd.mhachain.dc.gtdata = 40 is outside the allowed range [-10, 30]
refused with status 2; the program in openMHA is still: [[15 10 0];[25 15 5];[15 10 0];[25 15 5]]
```

The input ([`target/media/day.wav`](../../target/media/day.wav), [`scene/make-day.py`](../../scene/make-day.py))
is synthetic and uses a voice the classifier was not trained on. Training and its limits:
[architecture](../architecture.md#scene-classifier-the-model-proposes-devmha-decides).

Made with: `sh /data/scene-demo.sh` on the target, then
`python scene/plot-day.py guard-out.bin scene-timeline.txt day-places.txt OUTDIR` on the host (fetch
`/tmp/guard-out.bin` and `/tmp/scene-timeline.txt`; `day-places.txt` is in `target/media/`).
