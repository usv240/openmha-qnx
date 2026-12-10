#!/usr/bin/env python3
"""check-numbers.py - fail if a headline number in the README is not what the raw results say.

Each claim below pairs a phrase in README.md with the line in docs/results (or docs/listen, docs/scene)
that it comes from. After a new results run, a stale README fails here instead of reaching a reader.
Runs in CI with the Python standard library only.

Usage: python tools/check-numbers.py [repo root]
"""
import pathlib
import re
import sys

ROOT = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else pathlib.Path(__file__).resolve().parent.parent)

# (README phrase, results file, regex that must match in it, what it is)
CLAIMS = [
    ("passes 102 of 102 checks", "docs/results/test-hearing-qnx.txt", r"^summary: 102 passed, 0 failed", "on-target checks"),
    ("passes 108 of 108", "docs/results/test-hearing-secure-qnx.txt", r"^summary: 108 passed, 0 failed", "checks under secpol"),
    ("all 233 unit tests", "docs/results/unit-tests-qnx.txt", r"^total tests: 233$", "openMHA unit tests"),
    ("14 test runners", "docs/results/unit-tests-qnx.txt", r"^runners passed=14 failed=0", "test runners"),
    ("3772 blocks, **0** played from the fallback", "docs/results/steady-state-qnx.txt",
     r"^3772 blocks, 0 played from the fallback", "steady state"),
    ("it played 16,007 blocks and none of them was silent; 423 came from the fallback",
     "docs/results/guard-levels-summary.txt", r"^16007 blocks .* 423 the guard's fallback, 0 silent", "tone run"),
    ("The guard played 8053 blocks, 1034 of them from the fallback", "docs/results/chaos-qnx.txt",
     r"^27 faults in 120 s: 8053 blocks played, 1034 from the fallback, 0 silent; 7 gaps", "chaos run"),
    ("**80 ms**", "docs/results/delay-qnx.txt", r"^end to end: (79\.[5-9]|80\.[0-4]) ms", "end-to-end delay"),
    ("processed all 1565 expected blocks, against 265 of 1513", "docs/results/measurements.jsonl",
     r'"prio": 50,.*"expected_blocks": 1565, "processed_blocks": 1567', "SCHED_FIFO 50 under load"),
    ("29.5 s of it is openMHA's processed output", "docs/listen/heard.txt", r"^openMHA \(active\): 29536 ms", "listening test"),
    ("0.77 s nothing", "docs/listen/heard.txt", r"^nothing played .*: 769 ms", "listening test gap"),
    ("**The guard played its\nfallback for 0 blocks in all three**", "docs/results/trace-blocks-qnx.txt",
     r"^hearing-guard fallback blocks during the trace: 0", "trace runs"),
]


def main() -> int:
    readme = (ROOT / "README.md").read_text(encoding="utf-8")
    bad = 0
    for phrase, path, pattern, what in CLAIMS:
        if phrase not in readme:
            print(f"FAIL {what}: README no longer says {phrase!r} (update CLAIMS if the number changed)")
            bad += 1
            continue
        f = ROOT / path
        text = f.read_text(encoding="utf-8", errors="replace") if f.exists() else ""
        if not re.search(pattern, text, re.M):
            print(f"FAIL {what}: README says {phrase!r} but {path} does not match /{pattern}/")
            bad += 1
            continue
        print(f"ok   {what}: {path}")
    # "0 blocks in all three" needs every trace, not just one.
    trace = ROOT / "docs/results/trace-blocks-qnx.txt"
    t = trace.read_text(encoding="utf-8") if trace.exists() else ""
    n = len(re.findall(r"^hearing-guard fallback blocks during the trace: 0$", t, re.M))
    if n != 3:
        print(f"FAIL trace runs: {n} of 3 traces had no fallback blocks")
        bad += 1
    print(f"{'FAILED' if bad else 'all'}: {bad} mismatch(es) in {len(CLAIMS) + 1} checks")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
