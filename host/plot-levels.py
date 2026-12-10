#!/usr/bin/env python3
"""plot-levels.py - what hearing-guard played, block by block, across the faults of recovery-time.sh -t.

Input: the guard's level record (/tmp/guard-levels.txt: time, block, P = openMHA's output or F = fallback,
input and output level in dB re full scale) and the fault times recovery-time.sh wrote
(/tmp/guard-faults.txt). Output: a PNG with the output level of every 16 ms block, coloured by what was
played, a mark at each fault, and the gaps where no block was played at all (the guard or io-snd
restarting); and a text summary of the same on stdout.

Usage: python host/plot-levels.py guard-levels.txt guard-faults.txt out.png
"""
import sys

levels, faults = [], []
for line in open(sys.argv[1]):
    if line.startswith("#") or not line.strip():
        continue
    t, block, mode, i, o = line.split()
    levels.append((float(t), int(block), mode, float(i), float(o)))
for line in open(sys.argv[2]):
    if line.strip():
        t, label = line.split(" ", 1)
        faults.append((float(t), label.strip()))
if not levels:
    sys.exit("empty level record")
t0 = levels[0][0]
BLOCK = 0.016

# Gaps: more than 3 blocks of wall time between two played blocks.
gaps = [(a[0], b[0]) for a, b in zip(levels, levels[1:]) if b[0] - a[0] > 3 * BLOCK]
silent = [l for l in levels if l[3] > -50 and l[4] < l[3] - 40]
print(f"{len(levels)} blocks over {levels[-1][0] - t0:.0f} s: {sum(l[2] == 'P' for l in levels)} openMHA's output, "
      f"{sum(l[2] == 'F' for l in levels)} the guard's fallback, {len(silent)} silent with a non-silent input")
for n, (f_t, label) in enumerate(faults):
    # Count only up to the next fault (at most 10 s): a fault the standby covered must not be
    # charged with the fallback of the fault after it.
    end = min(faults[n + 1][0] if n + 1 < len(faults) else f_t + 10, f_t + 10)
    window = [l for l in levels if f_t <= l[0] < end]
    g = [b - a for a, b in gaps if a <= end and b >= f_t]
    fb = sum(l[2] == "F" for l in window)
    print(f"  {f_t - t0:6.1f} s  {label}: fallback {fb * 16} ms" +
          (f", nothing played for {max(g) * 1000:.0f} ms" if g else ", no gap in the blocks played"))

try:
    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt
except ImportError:
    sys.exit("matplotlib not installed: summary only")

fig, ax = plt.subplots(figsize=(12, 3.6), dpi=130)
for mode, colour, name in (("P", "#2a6fdb", "openMHA's output"), ("F", "#e8871e", "guard's fallback (input, limited)")):
    pts = [(l[0] - t0, l[4]) for l in levels if l[2] == mode]
    if pts:
        ax.scatter([p[0] for p in pts], [p[1] for p in pts], s=2, c=colour, label=name, linewidths=0)
for a, b in gaps:
    ax.axvspan(a - t0, b - t0, color="#d62728", alpha=0.25, lw=0)
for f_t, label in faults:
    ax.axvline(f_t - t0, color="#555", lw=0.8, ls=":")
    ax.text(f_t - t0, 1, " " + label, rotation=90, va="top", ha="left", fontsize=6.5, color="#333",
            transform=ax.get_xaxis_transform())
ax.set_ylim(-60, -10)
ax.set_xlim(0, levels[-1][0] - t0)
ax.set_xlabel("time (s)")
ax.set_ylabel("output level per 16 ms block\n(dB re full scale)")
ax.set_title("What the guard played through every fault (test tone at -26 dB in place of the microphone; "
             "red: no block played)", fontsize=9)
ax.legend(loc="lower left", fontsize=7, markerscale=4, frameon=False)
ax.spines[["top", "right"]].set_visible(False)
fig.tight_layout()
fig.savefig(sys.argv[3])
print(f"wrote {sys.argv[3]}")
