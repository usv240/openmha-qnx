"""Compare openMHA's QNX output WAV with its input: per-channel RMS change in dB.
Expected for examples/00-gain/gain_getting_started.cfg: left -10 dB, right +10 dB.
Handles 16/32-bit PCM and 32-bit float WAVs. Usage: python check_gain.py in.wav out.wav"""
import sys, struct
import numpy as np

def read(path):
    d = open(path, "rb").read()
    assert d[:4] == b"RIFF" and d[8:12] == b"WAVE", f"{path}: not a WAV file"
    i, fmt, data = 12, None, None
    while i + 8 <= len(d):
        cid, size = d[i:i + 4], struct.unpack("<I", d[i + 4:i + 8])[0]
        body = d[i + 8:i + 8 + size]
        if cid == b"fmt ":
            tag, ch, sr, _, _, bits = struct.unpack("<HHIIHH", body[:16])
            if tag == 0xFFFE:  # WAVE_FORMAT_EXTENSIBLE: real tag is in the sub-format GUID
                tag = struct.unpack("<H", body[24:26])[0]
            fmt = (tag, ch, sr, bits)
        elif cid == b"data":
            data = body
        i += 8 + size + (size & 1)
    tag, ch, sr, bits = fmt
    dtype = {(3, 32): "<f4", (3, 64): "<f8", (1, 16): "<i2", (1, 32): "<i4"}[(tag, bits)]
    x = np.frombuffer(data, dtype=dtype).astype(np.float64)
    if tag == 1:
        x /= 2.0 ** (bits - 1)
    return sr, ch, ("float" if tag == 3 else "pcm") + str(bits), x.reshape(-1, ch)

sr_i, ch_i, f_i, a = read(sys.argv[1])
sr_o, ch_o, f_o, b = read(sys.argv[2])
print(f"in : {sr_i} Hz, {ch_i} ch, {f_i}, {len(a)} frames")
print(f"out: {sr_o} Hz, {ch_o} ch, {f_o}, {len(b)} frames")
n = min(len(a), len(b))
for c, name in enumerate(["left", "right"][:ch_i]):
    ra, rb = np.sqrt(np.mean(a[:n, c] ** 2)), np.sqrt(np.mean(b[:n, c] ** 2))
    ratio = b[:n, c] / np.where(np.abs(a[:n, c]) > 1e-6, a[:n, c], np.nan)
    print(f"{name:5s}: RMS change {20 * np.log10(rb / ra):+7.3f} dB   "
          f"sample-wise gain median {20 * np.log10(np.nanmedian(np.abs(ratio))):+7.3f} dB   peak out {np.max(np.abs(b[:n, c])):.3f}")
