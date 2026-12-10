#!/usr/bin/env python3
"""wav2raw.py - a 48 kHz 16-bit WAV (mono or stereo) as the raw stereo input hearing-guard -t file: plays.

    python3 tools/wav2raw.py in.wav out.raw

Python's standard library only, so the image build (scripts/50-image.sh) can run it anywhere.
The demo inputs are kept as mono WAVs (target/media/), so they can also be listened to as they are.

SPDX-License-Identifier: AGPL-3.0-or-later
"""
import sys
import wave


def main():
    if len(sys.argv) != 3:
        sys.exit("usage: wav2raw.py in.wav out.raw")
    with wave.open(sys.argv[1], "rb") as w:
        if w.getframerate() != 48000 or w.getsampwidth() != 2 or w.getnchannels() not in (1, 2):
            sys.exit("%s: need 48 kHz 16-bit mono or stereo" % sys.argv[1])
        data = w.readframes(w.getnframes())
        mono = w.getnchannels() == 1
    if mono:
        out = bytearray(len(data) * 2)
        out[0::4] = data[0::2]
        out[1::4] = data[1::2]
        out[2::4] = data[0::2]
        out[3::4] = data[1::2]
        data = bytes(out)
    with open(sys.argv[2], "wb") as f:
        f.write(data)


if __name__ == "__main__":
    main()
