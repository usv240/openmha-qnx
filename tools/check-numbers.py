#!/usr/bin/env python3
"""check-numbers.py - fail if a headline number in the README is not what the raw results say.

"The README" here is README.md and docs/details.md (the full tables moved there), read as one text.
Each claim below pairs a phrase in the README with the line in docs/results (or docs/listen, docs/scene)
that it comes from. After a new results run, a stale README fails here instead of reaching a reader.
Runs in CI with the Python standard library only.

Usage: python tools/check-numbers.py [repo root]
"""
import pathlib
import re
import sys
import wave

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
    # The README keeps the headline; docs/details.md keeps the full tables. Both are checked as one text.
    readme = "\n".join((ROOT / p).read_text(encoding="utf-8") for p in ("README.md", "docs/details.md"))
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
    extra = 0
    # The headline: how often a kill or hang of the played openMHA cost a block or a gap.
    faults = fault_table.parse(ROOT)[0]
    runs = faults["kill -9 openMHA A"]["fb"] + faults["SIGSTOP openMHA A (hang)"]["fb"]
    unprocessed = sum(1 for fb in runs if fb > 0)
    if any(fb > 16 for fb in runs):
        print("FAIL headline: a kill or hang of the played openMHA cost more than one block; reword it")
        bad += 1
    summary = ROOT / "docs/results/guard-levels-summary.txt"
    gaps = [int(g) for g in re.findall(r"(?:kill -9 openMHA A|SIGSTOP openMHA A \(hang\)): .*nothing played for (\d+) ms",
                                       summary.read_text(encoding="utf-8") if summary.exists() else "")]
    words = {1: "once", 2: "twice"}
    expect = [f"In all {len(runs)} such faults the speech carried on", f"one 16 ms block played unprocessed {unprocessed} times"]
    # Gaps: the per-block record's (tone rounds), and any microphone round whose byte counter came up
    # short by more than its noise during a restart (0.1 s); both count, so neither can be left out.
    rt = (ROOT / "docs/results/recovery-time-qnx.txt").read_text(encoding="utf-8")
    counted = [("kill" if k.startswith("kill") else "hang", int(ms)) for k, ms in
               re.findall(r"^(kill -9 openMHA A|SIGSTOP openMHA A \(hang\)): missing (-?\d+) ms", rt, re.M)
               if int(ms) > 100]
    blocks = [("kill" if k.startswith("kill") else "hang", int(ms)) for k, ms in
              re.findall(r"(kill -9 openMHA A|SIGSTOP openMHA A \(hang\)): .*nothing played for (\d+) ms",
                         summary.read_text(encoding="utf-8") if summary.exists() else "")]
    allgaps = blocks + counted
    if allgaps:
        expect.append(f"{words.get(len(allgaps), f'{len(allgaps)} times')} a pause by the speaker's own counter")
        expect += [f"{ms / 1000:.2f} s after a {k}" for k, ms in blocks]
        expect += [f"{f'{ms / 1000:.3f}'.rstrip('0')} s after a {k}" for k, ms in counted]
    flat = " ".join(readme.split())
    for e in expect:
        extra += 1
        if e not in flat:
            print(f"FAIL headline: README should say {e!r} (from the fault results)")
            bad += 1
        else:
            print(f"ok   headline: {e[:60]}")
    # docs/listen/README.md describes the recording in heard.txt beside it.
    heard = (ROOT / "docs/listen/heard.txt").read_text(encoding="utf-8")
    page = " ".join((ROOT / "docs/listen/README.md").read_text(encoding="utf-8").split())
    ms = lambda key: int(re.search(rf"^{re.escape(key)}.*?: (\d+) ms", heard, re.M)[1])
    expect = [f"{t} s |" for t in re.findall(r"^fault at ([\d.]+) s", heard, re.M)]
    expect += [f"{ms('openMHA (active)') / 1000:.1f} s from openMHA",
               f"{ms('guard') / 1000:.1f} s from the guard's fallback",
               f"{ms('nothing played') / 1000:.2f} s of nothing",
               f"{ms('nothing played') / 1000:.2f} s of silence"]
    missing = [e for e in expect if e not in page]
    extra += len(expect)
    bad += len(missing)
    for e in missing:
        print(f"FAIL listen page: docs/listen/README.md should say {e!r} (from heard.txt)")
    if not missing:
        print(f"ok   listen page: {len(expect)} figures match heard.txt")
    # docs/impact.md and the README: the recalls' total from NHTSA's records (25V-691 counted once, in its
    # expansion 26V-415), and the chime figures from recall-modes.sh's output.
    impact = " ".join((ROOT / "docs/impact.md").read_text(encoding="utf-8").split())
    rec = (ROOT / "docs/results/nhtsa-recalls.txt").read_text(encoding="utf-8")
    units = dict(re.findall(r"^campaign (\w+)\nmanufacturer .*\nunits (\d+)", rec, re.M))
    total = sum(int(u) for c, u in units.items() if c != "25V691000")
    expect = [("docs/impact.md", impact, f"{len(units) - 1} recalls add up to {total / 1e6:.2f} million"),
              ("README.md", flat, f"{total / 1e6:.2f} million")]
    for c, u in units.items():
        expect.append(("docs/impact.md", impact, f"{int(u):,}"))
    # the run on the built image; the earlier runs kept below it in the file are not the claim
    modes = (ROOT / "docs/results/recall-modes-qnx.txt").read_text(encoding="utf-8").split("# ---- Earlier runs")[0]
    clear = [float(x) for x in re.findall(r"clear_db=(-?[\d.]+)", modes)]
    fixed = float(re.search(r"MODE loud_rest.*\n.*fixed_duck_db=(-?[\d.]+)", modes)[1])
    restart = float(re.search(r"MODE guard_killed.*\n.*fixed_duck_db=(-?[\d.]+)", modes)[1])
    audio = [float(x) for x in re.findall(r"least clearance (-?[\d.]+) dB", modes)]
    peaks = set(re.findall(r"fitted peak (-?[\d.]+) dB", modes))
    ms = [int(x) for x in re.findall(r"MODE (?!guard_killed).*delivered after (\d+) ms", modes)]
    ms_restart = re.search(r"MODE guard_killed.*delivered after (\d+) ms", modes)[1]
    pause = re.search(r"chime 2: .*longest pause ([\d.]+) s", modes)[1]
    expect += [("README.md", flat, f"at least {min(clear):.1f} dB under the chime"),
               ("docs/impact.md", impact, f"at least {min(clear):.1f} dB under the chime"),
               ("docs/impact.md", impact, f"left the rest {fixed:.1f} dB under the chime"),
               ("docs/impact.md", impact, f"{restart:.1f} dB under it"),
               ("docs/impact.md", impact, f"at least {min(audio):.1f} dB"),
               ("docs/impact.md", impact, f"{peaks.pop() if len(peaks) == 1 else 'MIXED'} dB in all five chimes"),
               ("docs/impact.md", impact, f"{min(ms)}-{max(ms)} ms, and {ms_restart} ms"),
               ("docs/impact.md", impact, f"paused {pause} s")]
    # the baseline: the same chain before the guard, openMHA killed and restarted by SLM, and what that gap
    # is in words of the test speech (host/make-speech.ps1's text over docs/listen/input.wav's length)
    before = (ROOT / "docs/results/recovery-time-before-guard.txt").read_text(encoding="utf-8")
    gaps = [float(x) for x in re.findall(r"^kill -9 openMHA: .*?audio ([\d.]+)s", before, re.M)]
    ps1 = (ROOT / "host/make-speech.ps1").read_text(encoding="utf-8")
    said = " ".join(re.findall(r'"([^"]*)"', ps1[ps1.index("Speak("):ps1.index("$s.Dispose")]))
    with wave.open(str(ROOT / "docs/listen/input.wav")) as w:
        rate = len(said.split()) / (w.getnframes() / w.getframerate())
    names = "zero one two three four five six seven eight nine ten".split()
    lo, hi = names[round(min(gaps) * rate)], names[round(max(gaps) * rate)]
    words = f"{lo} or {hi} words" if lo != hi else f"{lo} words"
    for where, text in (("README.md", flat), ("docs/impact.md", impact)):
        expect += [(where, text, f"{min(gaps):.1f} to {max(gaps):.1f} s of silence"),
                   (where, text, f"{len(gaps)} of {len(gaps)} kills"), (where, text, words)]
    extra += len(expect)
    for where, text, e in expect:
        if e not in text:
            print(f"FAIL impact: {where} should say {e!r} (from the recall records, recall-modes output and the before-guard run)")
            bad += 1
    if all(e in text for _, text, e in expect):
        print(f"ok   impact: {len(expect)} figures match nhtsa-recalls.txt, recall-modes-qnx.txt and the before-guard run")
    # what the chain tells about itself: host/observe.sh on the normal and the secure image
    obs = {k: (ROOT / f"docs/results/observe-{k}qnx.txt").read_text(encoding="utf-8") for k in ("", "secure-")}
    mean = lambda key: [float(re.search(rf"^{key} mean ([\d.]+)", t, re.M)[1]) for t in obs.values()]
    mha = mean("cpu_openmha_pct") + mean("cpu_standby_pct")
    guard = mean("cpu_guard_pct")
    passed = [re.search(r"^summary: (\d+) passed, (\d+) failed", t, re.M) for t in obs.values()]
    want = [f"each openMHA {min(mha):.1f}-{max(mha):.1f}% of one CPU",
            f"the guard {min(guard):.1f}-{max(guard):.1f}%",
            f"{passed[0][1]} checks, {passed[0][1]} passed on the normal image and {passed[1][1]} on the secure one"]
    if any(int(m[2]) for m in passed):
        want.append("observe.sh failed a check")
    gone = [w for w in want if w not in flat]
    extra += len(want)
    bad += len(gone)
    for w in gone:
        print(f"FAIL observe: README.md should say {w!r} (from docs/results/observe-*qnx.txt)")
    if not gone:
        print(f"ok   observe: {len(want)} figures match observe-qnx.txt and observe-secure-qnx.txt")
    # any supplier's processing behind the guard: target/any-processor.sh, speech-lift in openMHA's place
    ap = (ROOT / "docs/results/any-processor-qnx.txt").read_text(encoding="utf-8")
    runs = re.findall(r"^summary: (\d+) passed, (\d+) failed", ap, re.M)
    cover = [int(x) for x in re.findall(r"took over and its output is played; (\d+) block", ap)]
    cpu = [float(x) for x in re.findall(r"CPU: speech-lift ([\d.]+)%", ap)]
    total = sum(int(p) + int(f) for p, f in runs)
    want = [f"{sum(int(p) for p, _ in runs)} of {total} checks in {len(runs)} runs",
            f"{max(cover)} blocks of fallback" if max(cover) else "with no block of fallback",
            f"speech-lift used {min(cpu):.1f}-{max(cpu):.1f}% of one CPU"]
    gone = [w for w in want if w not in flat]
    extra += len(want)
    bad += len(gone)
    for w in gone:
        print(f"FAIL any-processor: README.md should say {w!r} (from docs/results/any-processor-qnx.txt)")
    if not gone:
        print(f"ok   any-processor: {len(want)} figures match any-processor-qnx.txt")
    # the same two on the ARM image
    arm_obs = re.search(r"^summary: (\d+) passed, (\d+) failed",
                        (ROOT / "docs/results/observe-aarch64le.txt").read_text(encoding="utf-8"), re.M)
    arm_runs = re.findall(r"^summary: (\d+) passed, (\d+) failed",
                          (ROOT / "docs/results/any-processor-aarch64le.txt").read_text(encoding="utf-8"), re.M)
    arm_total = sum(int(p) + int(f) for p, f in arm_runs)
    want = [f"hearing-test checks ({arm_obs[1]} of {int(arm_obs[1]) + int(arm_obs[2])},",
            f"openMHA's place ({sum(int(p) for p, _ in arm_runs)} of {arm_total} in {len(arm_runs)} runs,"]
    gone = [w for w in want if w not in flat]
    extra += len(want)
    bad += len(gone)
    for w in gone:
        print(f"FAIL arm: README.md should say {w!r} (from docs/results/*-aarch64le.txt)")
    if not gone:
        print(f"ok   arm: {len(want)} figures match observe-aarch64le.txt and any-processor-aarch64le.txt")
    # "What each layer is worth": the same kill with no guard, fallback only, and the hot standby
    before = (ROOT / "docs/results/recovery-time-before-guard.txt").read_text(encoding="utf-8")
    after = (ROOT / "docs/results/recovery-time-qnx.txt").read_text(encoding="utf-8")
    silent = [float(x) for x in re.findall(r"^kill -9 openMHA: .*audio ([\d.]+)s", before, re.M)]
    noise = [int(x) for x in re.findall(r"^no fault, 6 s: missing (-?\d+) ms", after, re.M)]
    def fault(key):
        return [tuple(map(int, m)) for m in re.findall(
            r"^" + key + r": missing (-?\d+) ms; unprocessed \(fallback\) (\d+) ms", after, re.M)][:5]
    both, one = fault("kill -9 both openMHAs"), fault("kill -9 openMHA A")
    quiet = lambda rs: all(min(noise) <= m <= max(noise) for m, _ in rs)
    want = [f"| only QNX's launcher restarting openMHA (no guard) | {min(silent):.1f}-{max(silent):.1f} s, every time |"]
    if len(both) == 5 and quiet(both):
        want.append(f"none above the counter's noise, 5 of 5 | "
                    f"{min(u for _, u in both) / 1000:.1f}-{max(u for _, u in both) / 1000:.1f} s, until openMHA is back |")
    else:
        want.append("(kill -9 both openMHAs: a round is outside the no-fault noise)")
    if len(one) == 5 and quiet(one) and not any(u for _, u in one):
        want.append("| the guard with the hot standby (the played openMHA killed) | none above the counter's noise, 5 of 5 | none, 5 of 5 |")
    else:
        want.append("(kill -9 openMHA A: a round is outside the noise or played unprocessed sound)")
    gone = [w for w in want if w not in readme]
    extra += len(want)
    bad += len(gone)
    for w in gone:
        print(f"FAIL layers: README.md should say {w!r} (from docs/results/recovery-time-*.txt)")
    if not gone:
        print(f"ok   layers: {len(want)} rows match recovery-time-before-guard.txt and recovery-time-qnx.txt")
    # "Checked by other people's tools": the two fuzz campaigns (docs/results/fuzz-mha-resmgr-qnx.txt)
    fz = (ROOT / "docs/results/fuzz-mha-resmgr-qnx.txt").read_text(encoding="utf-8")
    camp = re.findall(r"^\[\*\] execs (\d+) .* crash (\d+) hang (\d+) deadline (\d+) maxlat (\d+)us", fz, re.M)
    lat = [int(x) for x in re.findall(r'"result":"deadline","op_index":\d+,"max_latency_us":(\d+)', fz)]
    want = []
    if len(camp) == 2 and camp[0][1:3] == ("0", "0") and camp[1][1:4] == ("0", "0", "0") and len(lat) == 9:
        want = [f"in {int(camp[0][0]):,} test cases sent to `/dev/mha`: no crash, no hang",
                f"for {min(lat) / 1e6:.2f}-{max(lat) / 1e6:.2f} s, every time",
                f"{int(camp[1][0]):,} more test cases: slowest reply {round(int(camp[1][4]) / 1000)} ms"]
    else:
        want = ["(fuzz-mha-resmgr-qnx.txt: two campaigns, the second with 0 crashes, hangs and deadline events)"]
    gone = [w for w in want if w not in flat]
    extra += len(want)
    bad += len(gone)
    for w in gone:
        print(f"FAIL independent: README.md should say {w!r} (from docs/results/fuzz-mha-resmgr-qnx.txt)")
    if not gone:
        print(f"ok   independent: {len(want)} figures match fuzz-mha-resmgr-qnx.txt")
    print(f"{'FAILED' if bad else 'all'}: {bad} mismatch(es) in {len(CLAIMS) + 1 + len(rows) + extra} checks")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
