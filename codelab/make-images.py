#!/usr/bin/env python3
"""make-images.py - draws the codelab's two figures from the outputs printed in qnx-audio-qemu.md.

  img/sched-fifo.png  blocks processed under CPU load, default priority against SCHED_FIFO 50
                      (the table in "Keep audio running under CPU load with SCHED_FIFO")
  img/guard-run.png   what the lab guard played, block by block, in "Sound through a crash"
                      (rebuilt from the guard's log lines shown there)

Needs matplotlib. Usage: python codelab/make-images.py
"""
import pathlib

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402

HERE = pathlib.Path(__file__).resolve().parent
IMG = HERE / "img"
IMG.mkdir(exist_ok=True)
INK, MUTED, PROC, FALL, GAP = "#1d2125", "#5b636b", "#2f6f5e", "#c9a227", "#d0d4d8"
plt.rcParams.update({"font.family": "DejaVu Sans", "font.size": 11, "axes.edgecolor": MUTED,
                     "axes.labelcolor": INK, "xtick.color": MUTED, "ytick.color": MUTED})

# 1. SCHED_FIFO: the codelab's run, 30 s, 2 hogs at priority 20, 1875 blocks expected.
fig, ax = plt.subplots(figsize=(7.2, 2.4), dpi=150)
runs = [("priority 10 (default)", 310), ("SCHED_FIFO 50", 1870)]
for i, (label, n) in enumerate(runs):
    ax.barh(i, n, color=PROC if n > 1000 else FALL, height=0.55)
    ax.text(n + 25, i, f"{n} of 1875", va="center", color=INK)
ax.set_yticks(range(len(runs)), [r[0] for r in runs])
ax.invert_yaxis()
ax.set_xlim(0, 2150)
ax.set_xlabel("audio blocks processed in 30 s, while 2 hogs at priority 20 hold both CPUs")
for s in ("top", "right"):
    ax.spines[s].set_visible(False)
fig.tight_layout()
fig.savefig(IMG / "sched-fifo.png")
plt.close(fig)

# 2. The guard's run: blocks of 16 ms. From the log: fallback until block 48, proc killed at 298 and
# back at 431, hung at 620 until 685. proc's own count (382 blocks after its restart at 431, less the
# 65-block hang) puts the guard's kill at about block 878 (the script kills it 14 s in). The new guard
# starts 2 s later and its log shows 617 blocks, all processed.
B = 0.016
KILL = 878
segs = [  # (first block, last block + 1, kind)
    (0, 48, "fallback"), (48, 298, "processed"), (298, 431, "fallback"), (431, 620, "processed"),
    (620, 685, "fallback"), (685, KILL, "processed"),
]
second_start = KILL + 2.0 / B  # the guard was restarted 2 s after its crash
segs2 = [(second_start, second_start + 617, "processed")]
fig, ax = plt.subplots(figsize=(9.6, 2.2), dpi=150)
colour = {"processed": PROC, "fallback": FALL}
for a, b, k in segs + segs2:
    ax.broken_barh([(a * B, (b - a) * B)], (0, 1), color=colour[k])
ax.broken_barh([(KILL * B, second_start * B - KILL * B)], (0, 1), color=GAP)
marks = [(298, "proc killed"), (431, "proc back"), (620, "proc hung 1 s"), (KILL, "guard killed")]
for blk, text in marks:
    ax.axvline(blk * B, color=INK, lw=0.8)
    ax.text(blk * B + 0.15, 1.12, text, color=INK, fontsize=9)
ax.text((KILL * B + second_start * B) / 2, 0.5, "nothing\nplayed", ha="center", va="center", fontsize=8, color=INK)
ax.set_ylim(0, 1.45)
ax.set_yticks([])
ax.set_xlim(0, (second_start + 617) * B)
ax.set_xlabel("seconds; each 16 ms block is processed (green), the guard's fallback (yellow) or nothing (grey)")
for s in ("top", "right", "left"):
    ax.spines[s].set_visible(False)
fig.tight_layout()
fig.savefig(IMG / "guard-run.png")
plt.close(fig)
print("wrote", IMG / "sched-fifo.png", IMG / "guard-run.png")
