#!/usr/bin/env python3
"""listen.py: turn hearing-guard's output record into something to listen to and look at.

    python host/listen.py guard-out.bin guard-faults.txt OUTDIR [input.raw]

guard-out.bin is what target/listen-demo.sh or target/live-demo.sh (hearing-guard -o) recorded: every block the guard sent to
io-snd, with the wall-clock time it was sent and where it came from. The blocks are laid end to end, as
the device plays them; where the record has a hole longer than three blocks (the guard itself was down,
or io-snd was), that much silence is put in, so the WAV has the gaps the wearer would hear. Writes:
    OUTDIR/heard.wav      what the guard played (mono, 48 kHz), with the gaps
    OUTDIR/input.wav      the same stretch of the input file, for comparison (if input.raw is given)
    OUTDIR/heard.png      spectrogram, a strip that shows where each block came from, and the faults
    OUTDIR/heard.txt      the numbers in the plot
    OUTDIR/heard.mp4      the plot with a moving play head and the sound (if ffmpeg is installed)
"""
import shutil
import subprocess
import sys
import numpy as np
import scipy.io.wavfile as wavfile
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.patches import Patch

RATE, CH, FRAMES = 48000, 2, 768
DPI = 110
BLOCK_S = FRAMES / RATE
REC = np.dtype([("t", "<f8"), ("block", "<i8"), ("mode", "S1"), ("pad", "S7"), ("pcm", "<i2", (FRAMES * CH,))])
COLOURS = {b"P": "#2f7d4f", b"S": "#3f6fb5", b"F": "#d08a1e", b"-": "#b8322a"}
NAMES = {b"P": "openMHA (active)", b"S": "openMHA standby took over", b"F": "guard's fallback (unprocessed, limited)",
         b"-": "nothing played (guard or io-snd down)"}


def main():
    rec_path, faults_path, out = sys.argv[1], sys.argv[2], sys.argv[3]
    inp = sys.argv[4] if len(sys.argv) > 4 else None
    r = np.fromfile(rec_path, dtype=REC)
    faults = []
    for line in open(faults_path):
        t, _, what = line.strip().partition(" ")
        faults.append((float(t), what))
    # Lay the blocks end to end; a hole of more than 3 blocks becomes silence of its length.
    pieces, modes, t0, prev, gaps = [], [], r["t"][0] - BLOCK_S, None, []
    for b in r:
        if prev is not None and b["t"] - prev > 3 * BLOCK_S:
            n = int(round((b["t"] - prev - BLOCK_S) * RATE))
            pieces.append(np.zeros(n, np.float32))
            modes.append((b"-", n))
            gaps.append((prev, b["t"] - prev - BLOCK_S))
        x = b["pcm"].reshape(-1, CH).mean(axis=1).astype(np.float32) / 32768
        pieces.append(x)
        modes.append((b["mode"], FRAMES))
        prev = b["t"]
    y = np.concatenate(pieces)
    wavfile.write(f"{out}/heard.wav", RATE, (np.clip(y, -1, 1) * 32767).astype("<i2"))

    # The time axis is the record's: sample k is played at about t0 + k / RATE.
    def at(t):
        return t - t0

    starts, pos = [], 0
    for m, n in modes:
        starts.append((pos / RATE, n / RATE, m))
        pos += n
    if inp:
        x = np.fromfile(inp, "<i2").reshape(-1, CH).mean(axis=1).astype(np.float32) / 32768
        k = np.arange(len(y)) % len(x)  # the guard loops the file from its start
        wavfile.write(f"{out}/input.wav", RATE, (x[k] * 32767).astype("<i2"))

    fig, (ax, strip) = plt.subplots(2, 1, figsize=(12, 5.2), sharex=True, gridspec_kw={"height_ratios": [6, 1]})
    with np.errstate(divide="ignore"):
        ax.specgram(y + 1e-7, NFFT=1024, Fs=RATE, noverlap=768, cmap="magma", vmin=-130, vmax=-40)
    ax.set_ylim(0, 8000)
    ax.set_ylabel("Hz")
    source = "speech in place of the microphone" if inp else "live microphone"   # live-demo.sh takes have no input file
    ax.set_title(f"What hearing-guard played while parts of the chain were killed (QNX 8.0 in QEMU; {source})", fontsize=10)
    for t, what in faults:
        ax.axvline(at(t), color="white", lw=1, ls="--")
        ax.text(at(t) + 0.15, 7600, what, color="white", fontsize=8, va="top", rotation=90)
    for s, d, m in starts:
        strip.axvspan(s, s + d, color=COLOURS.get(m, "#888"), lw=0)
    strip.set_yticks([])
    strip.set_xlabel("seconds")
    strip.legend(handles=[Patch(color=COLOURS[k], label=NAMES[k]) for k in (b"P", b"S", b"F", b"-")],
                 loc="upper center", bbox_to_anchor=(0.5, -1.0), ncol=4, fontsize=8, frameon=False)
    fig.tight_layout()
    fig.savefig(f"{out}/heard.png", dpi=DPI)

    # heard.mp4: the picture with a play head that moves with the sound, if ffmpeg is installed.
    if shutil.which("ffmpeg"):
        fig.canvas.draw()
        sc = DPI / fig.dpi  # window extents are in screen pixels; the PNG was saved at DPI
        box, sbox = ax.get_window_extent(), strip.get_window_extent()
        x0, x1 = ax.get_xlim()
        H = fig.get_size_inches()[1] * DPI
        k = box.width * sc / (x1 - x0)
        px0 = box.x0 * sc - x0 * k
        top, height = int(H - box.y1 * sc), int((box.y1 - sbox.y0) * sc)
        graph = f"[0:v][2:v]overlay=x='{px0:.1f}+t*{k:.3f}':y={top}:eval=frame,format=yuv420p[v]"
        subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-loop", "1", "-framerate", "25", "-i", f"{out}/heard.png",
                        "-i", f"{out}/heard.wav", "-f", "lavfi", "-i", f"color=c=white:s=3x{height}:r=25",
                        "-filter_complex", graph, "-map", "[v]", "-map", "1:a", "-c:v", "libx264", "-tune",
                        "stillimage", "-c:a", "aac", "-b:a", "96k", "-shortest", f"{out}/heard.mp4"], check=True)

    count = {k: 0 for k in COLOURS}
    for m, n in modes:
        count[m] = count.get(m, 0) + n
    with open(f"{out}/heard.txt", "w") as f:
        f.write(f"{len(r)} blocks recorded over {len(y) / RATE:.1f} s\n")
        for k in (b"P", b"S", b"F", b"-"):
            f.write(f"{NAMES[k]}: {count[k] / RATE * 1000:.0f} ms\n")
        for t, what in faults:
            f.write(f"fault at {at(t):.2f} s: {what}\n")
        for t, d in gaps:
            f.write(f"gap of {d * 1000:.0f} ms at {at(t):.2f} s\n")
    print(open(f"{out}/heard.txt").read(), end="")


if __name__ == "__main__":
    main()
