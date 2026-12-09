#!/usr/bin/env python3
"""Write the level-step test signal used by target/hearing-file.cfg (standard library only).

Five 2 s steps at -60, -40, -20, -6 and 0 dB RMS re full scale, stereo, 48 kHz, 32-bit float WAV.
Each step is two partials (f and 2.7 f) so both compressor bands (split at 2 kHz) see energy.
The 0 dB step is clipped to a 0.99 peak: the output ceiling must hold even for a clipped input.

Optional second file: the delay probe used by target/file-tests.sh: four single-sample impulses
(amplitude 0.25) at 0.5, 1.0, 1.5 and 2.0 s in 2.5 s of silence. The chain's output peak after each
impulse gives its processing delay.

Usage: make_levels.py levels.wav [probe.wav]
"""
import math
import struct
import sys

SR = 48000
STEPS_DB = (-60, -40, -20, -6, 0)
F = 500.0


def step(db, seconds=2.0):
    n = int(SR * seconds)
    raw = [math.sin(2 * math.pi * F * i / SR) + 0.3 * math.sin(2 * math.pi * 2.7 * F * i / SR) for i in range(n)]
    rms = math.sqrt(sum(x * x for x in raw) / n)
    g = 10 ** (db / 20) / rms
    return [max(-0.99, min(0.99, x * g)) for x in raw]


def write_float_wav(path, mono, channels=2):
    data = b"".join(struct.pack("<" + "f" * channels, *([x] * channels)) for x in mono)
    fmt = struct.pack("<HHIIHH", 3, channels, SR, SR * 4 * channels, 4 * channels, 32)  # 3 = IEEE float
    with open(path, "wb") as f:
        f.write(b"RIFF" + struct.pack("<I", 4 + 8 + len(fmt) + 8 + len(data)) + b"WAVE")
        f.write(b"fmt " + struct.pack("<I", len(fmt)) + fmt)
        f.write(b"data" + struct.pack("<I", len(data)) + data)


PROBE_AT = (0.5, 1.0, 1.5, 2.0)  # seconds


def probe(seconds=2.5, amplitude=0.25):
    x = [0.0] * int(SR * seconds)
    for t in PROBE_AT:
        x[int(SR * t)] = amplitude
    return x


if __name__ == "__main__":
    signal = [x for db in STEPS_DB for x in step(db)]
    write_float_wav(sys.argv[1], signal)
    print(f"{sys.argv[1]}: {len(signal) / SR:.1f} s, steps {STEPS_DB} dB RMS")
    if len(sys.argv) > 2:
        write_float_wav(sys.argv[2], probe())
        print(f"{sys.argv[2]}: impulses at {PROBE_AT} s")
