#!/usr/bin/env python3
"""fault_table.py - work out the README's fault table from the raw results.

Reads docs/results/recovery-time-qnx.txt (microphone), recovery-tone-qnx.txt (test tone),
guard-gap-qnx.txt (the guard killed with nothing polling), load-test-qnx.txt and boot-time-qnx.txt, and prints, for each row of the table in README.md, the figures it must show.
tools/check-numbers.py imports rows() and fails if a README row does not contain them, so the table
cannot go stale after a new run. Standard library only.

Usage: python tools/fault_table.py [repo root]
"""
import pathlib
import re
import sys

RECOVERY = ("docs/results/recovery-time-qnx.txt", "docs/results/recovery-tone-qnx.txt")
LOAD = "docs/results/load-test-qnx.txt"
BOOT = "docs/results/boot-time-qnx.txt"
GAP = "docs/results/guard-gap-qnx.txt"
UNWATCHED = re.compile(r"^kill -9 hearing-guard, unwatched: missing (-?\d+) ms", re.M)

LINE = re.compile(
    r"^(?P<fault>[^:#]+): (?:missing (?P<miss>-?\d+) ms|silent until (?P<silent>[\d.]+) s(?: \([^)]*\))?)"
    r"; unprocessed \(fallback\) (?P<fb>\d+) ms"
    r"(?:.*?serving again (?:after )?(?P<srv>[\d.]+) s)?")
BASE = re.compile(r"^no fault, 6 s: missing (-?\d+) ms", re.M)
NEVER = re.compile(r"^kill -9 mha-resmgr: sound never stopped", re.M)
LOADLINE = re.compile(
    r"^\d+ hogs .*?(?P<kind>SCHED_SPORADIC|priority \d+).*?: missing (?P<miss>-?\d+) ms;"
    r".*?guard fallback \d+ blocks \((?P<fb>\d+) ms\)")


def signed(vals):
    """missing audio in ms -> '-0.02 to +0.08 s'"""
    lo, hi = min(vals) / 1000, max(vals) / 1000
    return f"{lo:+.2f} to {hi:+.2f} s".replace("+0.00", "0.00").replace("-0.00", "0.00")


def span(vals, unit="ms", fmt="{:.0f}"):
    lo, hi = fmt.format(min(vals)), fmt.format(max(vals))
    return f"{lo} {unit}" if lo == hi else f"{lo}-{hi} {unit}"


def secs(vals_ms, digits=1):
    return span([v / 1000 for v in vals_ms], "s", "{:.%df}" % digits)


def parse(root):
    faults, base, never = {}, [], 0
    for rel in RECOVERY:
        f = root / rel
        if not f.exists():
            continue
        text = f.read_text(encoding="utf-8", errors="replace")
        base += [int(x) for x in BASE.findall(text)]
        never += len(NEVER.findall(text))
        for line in text.splitlines():
            m = LINE.match(line)
            if not m:
                continue
            d = faults.setdefault(m["fault"].strip(), {"miss": [], "silent": [], "fb": [], "srv": []})
            if m["miss"] is not None:
                d["miss"].append(int(m["miss"]))
            if m["silent"] is not None:
                d["silent"].append(float(m["silent"]) * 1000)
            d["fb"].append(int(m["fb"]))
            if m["srv"] is not None:
                d["srv"].append(float(m["srv"]) * 1000)
    load = {}
    f = root / LOAD
    if f.exists():
        for line in f.read_text(encoding="utf-8", errors="replace").splitlines():
            m = LOADLINE.match(line)
            if m:
                d = load.setdefault(m["kind"], {"miss": [], "fb": []})
                d["miss"].append(int(m["miss"]))
                d["fb"].append(int(m["fb"]))
    return faults, base, never, load


def rows(root):
    """[(README row prefix or phrase anchor, [strings that line must contain], how many runs)]"""
    faults, base, never, load = parse(root)
    out = []

    def fault(name):
        if name not in faults:
            raise KeyError(f"no '{name}' lines in {RECOVERY}")
        return faults[name]

    a = fault("kill -9 openMHA A")
    out.append(("| `kill -9` of the openMHA being played", [signed(a["miss"]), span(a["fb"]), secs(a["srv"])], len(a["fb"])))
    h = fault("SIGSTOP openMHA A (hang)")
    out.append(("| that openMHA hangs", [signed(h["miss"]), span(h["fb"])], len(h["fb"])))
    b = fault("kill -9 openMHA B")
    out.append(("| `kill -9` of the standby", [signed(b["miss"]), span(b["fb"]), secs(b["srv"])], len(b["fb"])))
    both = fault("kill -9 both openMHAs")
    out.append(("| `kill -9` of both openMHAs", [signed(both["miss"]), secs(both["fb"]), secs(both["srv"])], len(both["fb"])))
    out.append(('"both killed" row:', [secs(both["fb"])], len(both["fb"])))
    g = fault("kill -9 hearing-guard")
    gap = root / GAP
    quiet = [int(x) for x in UNWATCHED.findall(gap.read_text(encoding="utf-8", errors="replace"))] if gap.exists() else []
    if quiet:
        # Two measurements: nothing watching (guard-gap.sh), and recovery-time.sh's 100 ms poll beside it
        out.append(("| `kill -9` of the guard", [secs(quiet, 2), f"{secs(g['miss'], 2)} while", span(g["fb"])], len(quiet)))
        out.append(("whose crash costs sound:", [secs(quiet, 2)], len(quiet)))
    else:
        out.append(("| `kill -9` of the guard", [secs(g["miss"], 2), span(g["fb"])], len(g["fb"])))
    io = fault("SIGABRT io-snd")
    out.append(("| io-snd (the QNX sound service) aborts", [secs(io["silent"]), span(io["fb"])], len(io["fb"])))
    if base:
        out.append(("With no\nfault it reads", [signed(base)], len(base)))
    for kind, prefix in (("priority 51", "| a runaway task above openMHA's priority"),
                         ("SCHED_SPORADIC", "| the same runaway task, given a CPU budget")):
        if kind in load:
            d = load[kind]
            fb = secs(d["fb"]) if min(d["fb"]) >= 1000 else span(d["fb"])
            out.append((prefix, [signed(d["miss"]), fb], len(d["fb"])))
    out.append(("| `kill -9` of `/dev/mha`", ["none"], never))
    boot = root / BOOT
    if boot.exists():
        t = boot.read_text(encoding="utf-8", errors="replace")
        first = [float(x) for x in re.findall(r"^\s*([\d.]+) s: the guard played its first block", t, re.M)]
        proc = [float(x) for x in re.findall(r"^\s*([\d.]+) s: first block of openMHA's output played", t, re.M)]
        if first and proc:
            out.append(("the first sound plays", [span(first, "s", "{:.1f}"), span(proc, "s", "{:.1f}")], len(first)))
    return out


def main():
    root = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else pathlib.Path(__file__).resolve().parent.parent)
    for prefix, cells, n in rows(root):
        print(f"{prefix.splitlines()[0][:48]:<50} {n:>2} runs: " + " | ".join(cells))


if __name__ == "__main__":
    main()
