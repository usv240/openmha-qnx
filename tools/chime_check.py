#!/usr/bin/env python3
"""chime_check.py: how far the safety chime stood above the rest of the sound, measured from what the
guard played (its -o record), not from the guard's own counters.

    python tools/chime_check.py recall-out.bin

recall-out.bin is what target/recall-modes.sh kept: every block the guard sent to io-snd (host/listen.py
has the format). The chime is fixed (guard_dsp.h): per repeat, 5 ms of nothing, 160 ms at 880 Hz, 160 ms
at 660 Hz, each note starting at phase 0 with 5 ms linear fades, a repeat every 500 ms. So the chime
is rebuilt here sample for sample, found in channel 0 of the record by correlation, and its amplitude
fitted by least squares; the record's blocks are laid end to end as played, so if a part of the chime
were lost (a block with it in that the device never took), the rest of it would no longer line up and
the fitted peak would fall. The rest is the record less the fitted chime. Over the frames where a note
sounds, per block with at least half a block of them (as the guard counts):

    clearance = the notes' RMS level (fitted peak / sqrt 2) less the rest's RMS level, in dB

For each chime prints its start, repeats, fitted peak, the blocks measured, the least and median
clearance, where the blocks came from (P openMHA, S the standby openMHA, F the guard's fallback), and
how many blocks the guard numbered but did not play while the chime sounded (an underrun), and the
longest pause between two blocks while it sounded, less one block (the time when nothing was played).
"""
import sys
import numpy as np

RATE, CH, FRAMES = 48000, 2, 768
REC = np.dtype([("t", "<f8"), ("block", "<i8"), ("mode", "S1"), ("pad", "S7"), ("pcm", "<i2", (FRAMES * CH,))])
NOTE = RATE * 160 // 1000
PERIOD = RATE * 500 // 1000
FADE = RATE * 5 // 1000
NOTES = (880.0, 660.0)


def chime(repeats):
    """The chime at peak 1, and a mask of the frames where a note sounds (guard_dsp.h)."""
    y = np.zeros(PERIOD * repeats)
    on = np.zeros(PERIOD * repeats, bool)
    k = np.arange(NOTE)
    env = np.ones(NOTE)
    env[:FADE] = k[:FADE] / FADE
    env[NOTE - FADE:] = (NOTE - 1 - k[NOTE - FADE:]) / FADE
    for r in range(repeats):
        for i, f in enumerate(NOTES):
            s = r * PERIOD + FADE + i * NOTE
            y[s:s + NOTE] = env * np.sin(2 * np.pi * f * k / RATE)
            on[s:s + NOTE] = True
    return y, on


def main():
    r = np.fromfile(sys.argv[1], dtype=REC)
    y = np.concatenate([b["pcm"].reshape(-1, CH)[:, 0].astype(np.float64) / 32768 for b in r])
    # Where a chime may be: blocks with a strong 880 Hz component (a whole-block fit, coarse)
    t = np.arange(FRAMES) / RATE
    probe = np.stack([np.sin(2 * np.pi * 880 * t), np.cos(2 * np.pi * 880 * t)], axis=1)
    a880 = np.array([np.hypot(*np.linalg.lstsq(probe, y[i * FRAMES:(i + 1) * FRAMES], rcond=None)[0])
                     for i in range(len(r))])
    hot = np.flatnonzero(a880 > 0.03)
    groups, cur = [], []
    for i in hot:
        if cur and i - cur[-1] > 40:
            groups.append(cur)
            cur = []
        cur.append(i)
    if cur:
        groups.append(cur)
    first, _ = chime(1)
    first = first[:FADE + NOTE]
    print(f"# {sys.argv[1]}: {len(r)} blocks, {len(groups)} chimes")
    for n, g in enumerate(groups, 1):
        # the start: the best match of the first note within two blocks of the first hot block
        lo = max(0, (g[0] - 2) * FRAMES)
        seg = y[lo:lo + 4 * FRAMES + len(first)]
        start = lo + int(np.argmax(np.correlate(seg, first, mode="valid")))
        repeats = 1 + (g[-1] * FRAMES - start) // PERIOD
        c, on = chime(repeats)
        x = y[start:start + len(c)]
        c, on = c[:len(x)], on[:len(x)]
        peak = float(np.dot(x, c) / np.dot(c, c))  # least-squares amplitude of the chime
        rest = x - peak * c
        level = peak * peak / 2
        clear, modes = [], set()
        b0 = start // FRAMES
        for b in range(b0, (start + len(x) - 1) // FRAMES + 1):
            i0, i1 = max(b * FRAMES, start) - start, min((b + 1) * FRAMES, start + len(x)) - start
            m = on[i0:i1]
            if m.sum() < FRAMES // 2:
                continue
            e = np.mean(rest[i0:i1][m] ** 2)
            clear.append(10 * np.log10(level / e) if e > 0 else 99.0)
            modes.add(r[b]["mode"].decode())
        b1 = (start + len(x) - 1) // FRAMES
        skipped = int(r[b1]["block"] - r[b0]["block"]) - (b1 - b0)
        pause = max(0.0, float(np.max(np.diff(r["t"][b0:b1 + 1]))) - FRAMES / RATE) if b1 > b0 else 0.0
        print(f"chime {n}: starts in block {int(r[b0]['block'])}, {repeats} repeat(s), fitted peak "
              f"{20 * np.log10(abs(peak)):.1f} dB re full scale; {len(clear)} blocks measured, least clearance "
              f"{min(clear):.1f} dB, median {np.median(clear):.1f} dB; played from {''.join(sorted(modes))}; "
              f"{skipped} block(s) not played while it sounded; longest pause {pause:.2f} s")


if __name__ == "__main__":
    main()
