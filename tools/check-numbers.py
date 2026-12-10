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

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import fault_table  # noqa: E402

ROOT = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else pathlib.Path(__file__).resolve().parent.parent)

# (README phrase, results file, regex that must match in it, what it is)
CLAIMS = [
    ("passes 132 of 132 checks", "docs/results/test-hearing-qnx.txt", r"^summary: 132 passed, 0 failed", "on-target checks"),
    ("passes 138 of 138", "docs/results/test-hearing-secure-qnx.txt", r"^summary: 138 passed, 0 failed", "checks under secpol"),
    ("all 233 unit tests", "docs/results/unit-tests-qnx.txt", r"^total tests: 233$", "openMHA unit tests"),
    ("14 test runners", "docs/results/unit-tests-qnx.txt", r"^runners passed=14 failed=0", "test runners"),
    ("3757 blocks, **0** played from the fallback", "docs/results/steady-state-qnx.txt",
     r"^3757 blocks, 0 played from the fallback", "steady state"),
    ("it played 13,745 blocks and none of them was silent; 317 came from the fallback",
     "docs/results/guard-levels-summary.txt", r"^13745 blocks .* 317 the guard's fallback, 0 silent", "tone run"),
    ("The guard played 8138 blocks, 819 of them from the\nfallback", "docs/results/chaos-qnx.txt",
     r"^32 faults in 120 s: 8138 blocks played, 819 from the fallback, 0 silent; 4 gaps", "chaos run"),
    ("**82 ms**", "docs/results/delay-qnx.txt", r"^end to end: (81\.[5-9]|82\.[0-4]) ms", "end-to-end delay"),
    ("processed 1546 of 1546 expected blocks, against 298 of 1548", "docs/results/measurements.jsonl",
     r'"prio": 50,.*"expected_blocks": 1546, "processed_blocks": 1546', "SCHED_FIFO 50 under load"),
    ("30.1 s of it is openMHA's processed output", "docs/listen/heard.txt", r"^openMHA \(active\): 30096 ms", "listening test"),
    ("0.33 s nothing", "docs/listen/heard.txt", r"^nothing played .*: 327 ms", "listening test gap"),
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
    # The fault table: every figure in each row is worked out from the raw results by fault_table.py.
    lines = readme.splitlines()
    rows = fault_table.rows(ROOT)
    for prefix, cells, n in rows:
        first = prefix.splitlines()[0]
        hit = [i for i, l in enumerate(lines) if l.startswith(first) or (not first.startswith("|") and first in l)]
        if not hit:
            print(f"FAIL fault table: no README line starts with {first!r}")
            bad += 1
            continue
        # a table row is checked once; a phrase in the prose is checked wherever it appears
        rows_at = hit[:1] if first.startswith("|") else hit
        missing = []
        for i in rows_at:
            row = lines[i] if first.startswith("|") else " ".join(lines[i:i + 2])
            missing += [c for c in cells if c not in row]
        if missing:
            print(f"FAIL fault table: {first!r} should show {missing} ({n} runs)")
            bad += 1
        else:
            print(f"ok   fault table: {first[:50]}")
    print(f"{'FAILED' if bad else 'all'}: {bad} mismatch(es) in {len(CLAIMS) + 1 + len(rows)} checks")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
