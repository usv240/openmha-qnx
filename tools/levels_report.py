#!/usr/bin/env python3
"""Turn the file-test recordings from target/file-tests.sh into the tables in the README.

    scp -r root@<qnx>:/tmp/ft results-ft        (or host/qssh.ps1 / scp -P 2222 ... from the QEMU host)
    tools/levels_report.py results-ft [--json out.json]

Reads, for each block size N found in the directory:
  levels-N.wav  output of target/hearing-file.cfg for tools/make_levels.py's level steps
                (-60, -40, -20, -6, 0 dB RMS re full scale, 2 s each)
  probe-N.wav   output for the impulse probe (impulses at 0.5, 1.0, 1.5, 2.0 s)
  timing.txt    wall time per run, written by file-tests.sh
and prints:
  1. compression and output ceiling per input step (last 1.5 s of each step; peak over the whole step)
  2. processing delay per block size (output peak after each impulse; median of four)
  3. processing speed per block size (seconds of audio per second of processing on the QNX VM)
Standard library only.
"""
import array
import json
import math
import os
import re
import statistics
import struct
import sys

STEPS_DB = (-60, -40, -20, -6, 0)
STEP_S = 2.0
PROBE_AT = (0.5, 1.0, 1.5, 2.0)


def read_wav(path):
    """Returns (rate, channels, list of per-channel sample lists as floats in [-1, 1])."""
    with open(path, "rb") as f:
        data = f.read()
    if data[:4] != b"RIFF" or data[8:12] != b"WAVE":
        raise ValueError(f"{path}: not a WAV file")
    pos, fmt, raw = 12, None, None
    while pos + 8 <= len(data):
        cid, size = data[pos:pos + 4], struct.unpack("<I", data[pos + 4:pos + 8])[0]
        body = data[pos + 8:pos + 8 + size]
        if cid == b"fmt ":
            tag, ch, rate, _, _, bits = struct.unpack("<HHIIHH", body[:16])
            if tag == 0xFFFE:  # WAVE_FORMAT_EXTENSIBLE: the real tag starts the sub-format GUID
                tag = struct.unpack("<H", body[24:26])[0]
            fmt = (tag, ch, rate, bits)
        elif cid == b"data":
            raw = body
        pos += 8 + size + (size & 1)
    tag, ch, rate, bits = fmt
    if tag == 3 and bits == 32:
        a = array.array("f")
        a.frombytes(raw[: len(raw) // 4 * 4])
        x = a.tolist()
    elif tag == 1 and bits == 16:
        a = array.array("h")
        a.frombytes(raw[: len(raw) // 2 * 2])
        x = [v / 32768.0 for v in a]
    elif tag == 1 and bits == 32:
        a = array.array("i")
        a.frombytes(raw[: len(raw) // 4 * 4])
        x = [v / 2147483648.0 for v in a]
    elif tag == 1 and bits == 24:
        x = [int.from_bytes(raw[i:i + 3], "little", signed=True) / 8388608.0 for i in range(0, len(raw) - 2, 3)]
    else:
        raise ValueError(f"{path}: unsupported WAV format tag {tag}, {bits} bit")
    return rate, ch, [x[c::ch] for c in range(ch)]


def db(v):
    return 20 * math.log10(v) if v > 0 else float("-inf")


def rms(x):
    return math.sqrt(sum(v * v for v in x) / len(x)) if x else 0.0


def levels(in_path, out_path):
    rate, _, xin = read_wav(in_path)
    _, _, xout = read_wav(out_path)
    rows = []
    for i, step_db in enumerate(STEPS_DB):
        a, b = int((i * STEP_S + 0.5) * rate), int((i + 1) * STEP_S * rate)
        whole = slice(int(i * STEP_S * rate), b)
        li, lo = db(rms(xin[0][a:b])), db(rms(xout[0][a:b]))
        peak = max(max(abs(v) for v in ch[whole]) for ch in xout)
        rows.append({"input_dBFS": round(li, 1), "output_dBFS": round(lo, 1), "gain_dB": round(lo - li, 1),
                     "output_peak": round(peak, 4)})
    return rows


def delay_ms(probe_out):
    rate, _, x = read_wav(probe_out)
    d = []
    for t in PROBE_AT:
        i0 = int(t * rate)
        seg = [abs(v) for v in x[0][i0:i0 + int(0.25 * rate)]]
        d.append(seg.index(max(seg)) / rate * 1000)
    return statistics.median(d), d


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    d = sys.argv[1]
    level_in = os.path.join(d, "levels-in.wav")
    if not os.path.exists(level_in):
        here = os.path.dirname(os.path.abspath(__file__))
        sys.path.insert(0, here)
        import make_levels  # regenerate the (deterministic) input next to the outputs
        make_levels.write_float_wav(level_in, [v for s in make_levels.STEPS_DB for v in make_levels.step(s)])
    sizes = sorted({int(m.group(1)) for f in os.listdir(d) if (m := re.match(r"levels-(\d+)\.wav$", f))},
                   reverse=True)
    timing = {}
    tpath = os.path.join(d, "timing.txt")
    if os.path.exists(tpath):
        for line in open(tpath):
            p = line.split()
            if p and not p[0].startswith("#"):
                timing[int(p[0])] = {"wnd_len": int(p[1]), "fftlen": int(p[2]), "wall_s": float(p[5]),
                                     "realtime_factor": float(p[6]), "failed": "FAILED" in line}
    report = {"block_sizes": {}}
    for n in sizes:
        r = {"block_ms": round(n / 48, 2), "levels": levels(level_in, os.path.join(d, f"levels-{n}.wav"))}
        pp = os.path.join(d, f"probe-{n}.wav")
        if os.path.exists(pp):
            med, each = delay_ms(pp)
            r["processing_delay_ms"] = round(med, 2)
            r["processing_delay_each_ms"] = [round(v, 2) for v in each]
        if n in timing:
            r.update(timing[n])
        report["block_sizes"][n] = r

    big = sizes[0]
    print(f"Compression and output ceiling ({big}-sample blocks, the live configuration):\n")
    print("| input dB RMS (re full scale) | " + " | ".join(f"{s}" for s in STEPS_DB) + " |")
    print("|---|" + "---|" * len(STEPS_DB))
    L = report["block_sizes"][big]["levels"]
    print("| measured input dBFS | " + " | ".join(f"{r['input_dBFS']:.1f}" for r in L) + " |")
    print("| output dBFS | " + " | ".join(f"{r['output_dBFS']:.1f}" for r in L) + " |")
    print("| gain dB | " + " | ".join(f"{r['gain_dB']:+.1f}" for r in L) + " |")
    print("| output peak (limit 0.2) | " + " | ".join(f"{r['output_peak']:.4f}" for r in L) + " |")
    print("\nAt every block size:\n")
    print("| block | samples | window / FFT | processing delay | output peak, max over all steps | "
          "processing speed on the QNX VM |")
    print("|---|---|---|---|---|---|")
    for n in sizes:
        r = report["block_sizes"][n]
        peak = max(x["output_peak"] for x in r["levels"])
        speed = f"{r['realtime_factor']:.1f}x real time" if "realtime_factor" in r else "-"
        delay = f"{r['processing_delay_ms']:.1f} ms" if "processing_delay_ms" in r else "-"
        wf = f"{r.get('wnd_len', '-')} / {r.get('fftlen', '-')}"
        print(f"| {r['block_ms']:.1f} ms | {n} | {wf} | {delay} | {peak:.4f} | {speed} |")
    if "--json" in sys.argv:
        with open(sys.argv[sys.argv.index("--json") + 1], "w") as f:
            json.dump(report, f, indent=1)


if __name__ == "__main__":
    main()
