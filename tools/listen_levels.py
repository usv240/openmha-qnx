#!/usr/bin/env python3
"""Levels behind docs/listen/README.md: what the chain played (heard.wav) against what went in (input.wav).

For each stretch of the recording, the mean power of the 16 ms blocks in which the input has speech
(above -60 dBFS), and the processed sound's tilt: its gain at 2-8 kHz minus its gain at 100-1000 Hz.

usage: tools/listen_levels.py [docs/listen]   (needs numpy)
"""
import sys
import wave

import numpy as np

STRETCHES = [  # (name, start s, end s); the faults are at 5.82, 12.06, 19.41 and 25.59 s (heard.txt)
    ("before any fault", 0.5, 5.7),
    ("openMHA, before both are killed", 7.5, 11.9),
    ("guard's fallback (both killed)", 12.1, 13.3),
    ("openMHA again", 14.0, 19.3),
    ("after the hang of B", 19.6, 25.5),
    ("after the guard's restart", 26.2, 31.5),
]


def load(path):
    with wave.open(path) as w:
        a = np.frombuffer(w.readframes(w.getnframes()), dtype="<i2").astype(float) / 32768
        return a.reshape(-1, w.getnchannels())[:, 0], w.getframerate()


def level(sig, ref, rate, a, b):
    n = int(0.016 * rate)
    i0, i1 = int(a * rate), min(int(b * rate), len(sig))
    p = [np.mean(sig[i:i + n] ** 2) for i in range(i0, i1 - n, n) if np.mean(ref[i:i + n] ** 2) >= 1e-6]
    return 10 * np.log10(np.mean(p))


def bands(sig, rate, a, b):
    n = 2048
    seg = sig[int(a * rate):int(b * rate)]
    power = 0
    for i in range(0, len(seg) - n, n // 2):
        frame = seg[i:i + n] * np.hanning(n)
        if np.mean(frame ** 2) >= 1e-7:
            power = power + np.abs(np.fft.rfft(frame)) ** 2
    f = np.fft.rfftfreq(n, 1 / rate)
    band = lambda lo, hi: 10 * np.log10(power[(f >= lo) & (f < hi)].sum())
    return band(100, 1000), band(2000, 8000)


def main():
    d = sys.argv[1] if len(sys.argv) > 1 else "docs/listen"
    heard, rate = load(f"{d}/heard.wav")
    given, rate_in = load(f"{d}/input.wav")
    assert rate == rate_in
    for name, a, b in STRETCHES:
        h, x = level(heard, given, rate, a, b), level(given, given, rate, a, b)
        hl, hh = bands(heard, rate, a, b)
        xl, xh = bands(given, rate, a, b)
        print(f"{name:32s} {a:4.1f}-{b:4.1f} s: played {h:6.1f} dB, input {x:6.1f} dB, "
              f"gain {h - x:+5.1f} dB, tilt {(hh - xh) - (hl - xl):+5.1f} dB")


if __name__ == "__main__":
    main()
