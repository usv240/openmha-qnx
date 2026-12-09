#!/usr/bin/env python3
"""speech-raw.py - turn a 48 kHz mono WAV into the raw input target/listen-demo.sh plays into the chain.

Sets the speech to -26 dB RMS over its voiced parts (the level of the test tone the other checks use), adds
pink noise at -48 dB RMS so the pauses are a quiet room rather than digital silence, and writes 48 kHz
stereo signed 16-bit little-endian samples: the format hearing-guard's -t file:PATH input loops.

    python host/speech-raw.py speech-tts.wav speech.raw

SPDX-License-Identifier: AGPL-3.0-or-later
"""
import sys

import numpy as np
import scipy.io.wavfile as wavfile


def main():
    if len(sys.argv) != 3:
        sys.exit("usage: speech-raw.py in.wav out.raw")
    rate, x = wavfile.read(sys.argv[1])
    if rate != 48000:
        sys.exit("need 48 kHz input, got %d Hz" % rate)
    if x.ndim > 1:
        x = x.mean(axis=1)
    x = x.astype(np.float64) / 32768
    voiced = np.abs(x) > 1e-3
    x *= 10 ** (-26 / 20) / np.sqrt(np.mean(x[voiced] ** 2))
    rng = np.random.default_rng(1)
    n = len(x)
    f = np.fft.rfftfreq(n, 1 / rate)
    s = np.fft.rfft(rng.standard_normal(n))
    s[1:] /= np.sqrt(f[1:])
    s[0] = 0
    pink = np.fft.irfft(s, n)
    pink *= 10 ** (-48 / 20) / np.sqrt(np.mean(pink ** 2))
    y = np.clip(x + pink, -1, 1)
    stereo = np.repeat((y * 32767).astype("<i2")[:, None], 2, axis=1)
    stereo.tofile(sys.argv[2])
    print("%s: %.1f s, peak %.3f" % (sys.argv[2], n / rate, np.abs(y).max()))


if __name__ == "__main__":
    main()
