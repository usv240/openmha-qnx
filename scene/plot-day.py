#!/usr/bin/env python3
"""plot-day.py - what target/scene-demo.sh recorded, as a picture, a video and a table.

    python scene/plot-day.py guard-out.bin scene-timeline.txt day-places.txt OUTDIR

guard-out.bin: every block hearing-guard sent to io-snd (hearing-guard -o). scene-timeline.txt: the
classifier's status every 0.5 s, including the program openMHA runs, read back through /dev/mha.
day-places.txt: when each place starts in the input (scene/make-day.py). Writes
    OUTDIR/day.png   what was played (spectrogram), the classifier's probabilities, the program in openMHA
    OUTDIR/day.wav   what was played (mono, 48 kHz)
    OUTDIR/day.mp4   the picture with a play head and the sound (if ffmpeg is installed)
    OUTDIR/day.txt   every program change and how long after the place changed it came

SPDX-License-Identifier: AGPL-3.0-or-later
"""
import shutil
import subprocess
import sys

import matplotlib
import numpy as np
import scipy.io.wavfile as wavfile

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402

RATE, CH, FRAMES = 48000, 2, 768
BLOCK_S = FRAMES / RATE
DPI = 110
REC = np.dtype([("t", "<f8"), ("block", "<i8"), ("mode", "S1"), ("pad", "S7"), ("pcm", "<i2", (FRAMES * CH,))])
SCENES = ["quiet", "everyday", "noisy", "music"]
# Categorical slots 1-4 of the dataviz reference palette, validated (CVD and normal-vision separation pass);
# below 3:1 contrast on white for three of them, so every line and band is also labelled in text.
COLOUR = dict(zip(SCENES, ["#257de0", "#f47230", "#00b894", "#f2a600"]))
INK, MUTED, GRID = "#1f1f1f", "#6b6b6b", "#e6e6e6"


def main():
    rec_path, tl_path, day_path, out = sys.argv[1:5]
    r = np.fromfile(rec_path, dtype=REC)
    t0 = r["t"][0] - BLOCK_S  # the guard plays the file from its start with its first block
    y = np.concatenate([b["pcm"].reshape(-1, CH).mean(axis=1) for b in r]).astype(np.float32) / 32768
    wavfile.write(f"{out}/day.wav", RATE, (np.clip(y, -1, 1) * 32767).astype("<i2"))
    dur = len(y) / RATE

    places = []
    for line in open(day_path):
        t, cls, label = line.split(" ", 2)
        places.append((float(t), cls, label.strip()))

    times, probs, progs, changes = [], [], [], []
    for line in open(tl_path):
        f = line.split()
        if "probabilities" not in f or "program" not in f:
            continue
        t = float(f[0]) - t0
        if t < 0 or t > dur:
            continue
        i = f.index("probabilities")
        p = {f[i + 1 + 2 * k]: float(f[i + 2 + 2 * k]) for k in range(4)}
        j = f.index("program")
        times.append(t)
        probs.append([p[s] for s in SCENES])
        progs.append(f[j + 1])
        changes.append(int(f[f.index("changes") + 1]))
    times, probs = np.array(times), np.array(probs)

    plt.rcParams.update({"font.size": 9, "axes.edgecolor": MUTED, "axes.labelcolor": INK,
                         "xtick.color": MUTED, "ytick.color": MUTED})
    fig, (ax, pa, band) = plt.subplots(3, 1, figsize=(12, 6.6), sharex=True,
                                       gridspec_kw={"height_ratios": [4, 2.4, 0.7]})
    with np.errstate(divide="ignore"):
        ax.specgram(y + 1e-7, NFFT=1024, Fs=RATE, noverlap=768, cmap="magma", vmin=-130, vmax=-40)
    ax.set_ylim(0, 8000)
    ax.set_ylabel("Hz")
    ax.set_title("hearing-scene choosing the program as the place changes (QNX 8.0 in QEMU; a synthetic minute "
                 "in place of the microphone)", fontsize=10, color=INK, loc="left")
    for t, cls, label in places:
        for a in (ax, pa, band):
            a.axvline(t, color="white" if a is ax else MUTED, lw=1, ls="--")
        ax.text(t + 0.3, 7650, label, color="white", fontsize=9, va="top")

    for k, s in enumerate(SCENES):
        pa.plot(times, probs[:, k], color=COLOUR[s], lw=2, solid_capstyle="round", label=s)
    pa.set_ylim(-0.03, 1.12)
    pa.set_yticks([0, 0.5, 1])
    pa.set_ylabel("probability")
    pa.grid(axis="y", color=GRID, lw=0.8)
    pa.set_axisbelow(True)
    for side in ("top", "right"):
        pa.spines[side].set_visible(False)
    # Direct labels: each scene named where it leads.
    for t, cls, label in places:
        sel = (times > t + 3) & (times < t + 8)
        if sel.any():
            pa.text(t + 5.5, 1.04, cls, color=INK, fontsize=8.5, ha="center", va="bottom")
    pa.legend(loc="upper center", bbox_to_anchor=(0.5, -0.05), ncol=4, frameon=False, fontsize=8.5,
              handlelength=1.6, labelcolor=INK)

    # The program openMHA ran, as read back through /dev/mha.
    segs, start = [], 0
    for i in range(1, len(progs) + 1):
        if i == len(progs) or progs[i] != progs[start]:
            segs.append((times[start], times[i] if i < len(progs) else dur, progs[start]))
            start = i
    for a, b, p in segs:
        band.axvspan(a, b, ymin=0.08, ymax=0.92, color=COLOUR.get(p, "#9c9c9c"), lw=0)
        if b - a > 2.5:
            band.text((a + b) / 2, 0.5, p, ha="center", va="center", fontsize=8.5, color=INK)
    band.set_yticks([])
    band.set_ylabel("program\nin openMHA", rotation=0, ha="right", va="center", fontsize=8.5)
    for side in ("top", "right", "left"):
        band.spines[side].set_visible(False)
    band.set_xlabel("seconds")
    band.set_xlim(0, dur)
    fig.tight_layout()
    fig.savefig(f"{out}/day.png", dpi=DPI)

    # Program changes, and how long after the place changed each came.
    def place_at(t):
        return max((pl for pl in places if pl[0] <= t), key=lambda pl: pl[0])

    lines = [f"{len(r)} blocks played over {dur:.1f} s; classifier status sampled {len(times)} times",
             f"program at the start: {segs[0][2]} (set by scene-demo.sh)"]
    # A change the classifier made is one where its own count of changes went up.
    wrong = 0
    for i in range(1, len(times)):
        if changes[i] == changes[i - 1]:
            continue
        place = place_at(times[i])
        ok = progs[i] == place[1]
        wrong += not ok
        lines.append(f"{times[i]:5.1f} s  program {progs[i]:<8}  {times[i] - place[0]:4.1f} s after "
                     f"{place[2]} began" + ("" if ok else "  (not this place's program)"))
    settled = []
    for i, (t, cls, label) in enumerate(places):
        end = places[i + 1][0] if i + 1 < len(places) else dur
        last = [p for tt, p in zip(times, progs) if t <= tt < end]
        settled.append(bool(last) and last[-1] == cls)
    lines.append(f"places whose program was in openMHA by the time they ended: {sum(settled)} of {len(places)}; "
                 f"changes to a program that did not fit the place: {wrong}")
    lines.append("each change waits until one scene has led for 3 s (hysteresis), so it comes some seconds "
                 "after the place changes")
    with open(f"{out}/day.txt", "w", newline="\n") as f:
        f.write("\n".join(lines) + "\n")
    print("\n".join(lines))

    if shutil.which("ffmpeg"):
        fig.canvas.draw()
        sc = DPI / fig.dpi
        box, bbox = ax.get_window_extent(), band.get_window_extent()
        x0, x1 = ax.get_xlim()
        H = fig.get_size_inches()[1] * DPI
        k = box.width * sc / (x1 - x0)
        px0 = box.x0 * sc - x0 * k
        top, height = int(H - box.y1 * sc), int((box.y1 - bbox.y0) * sc)
        graph = f"[0:v][2:v]overlay=x='{px0:.1f}+t*{k:.3f}':y={top}:eval=frame,format=yuv420p[v]"
        subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-loop", "1", "-framerate", "25", "-i",
                        f"{out}/day.png", "-i", f"{out}/day.wav", "-f", "lavfi", "-i",
                        f"color=c=white:s=3x{height}:r=25", "-filter_complex", graph, "-map", "[v]", "-map",
                        "1:a", "-c:v", "libx264", "-tune", "stillimage", "-c:a", "aac", "-b:a", "96k",
                        "-shortest", f"{out}/day.mp4"], check=True)


if __name__ == "__main__":
    main()
