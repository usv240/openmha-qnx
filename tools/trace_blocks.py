#!/usr/bin/env python3
"""trace_blocks.py - how long openMHA takes per block, from a QNX kernel trace (tracelogger + traceprinter).

openMHA's audio thread (MHAIOqnxmsg) spends each block like this:
  ... REPLY-blocked in MsgSend() to hearing-guard ... -> gets the input block (READY/RUNNING)
  -> processes it -> MsgSend()s the output and is REPLY-blocked again.
So the time from leaving the REPLY state to entering it again is openMHA's answer time for one block,
as the kernel saw it: processing plus any time it was preempted. The guard waits for it for a deadline
(14 ms in target/guard-run.sh) of each 16 ms block.

Usage: python tools/trace_blocks.py <traceprinter output> <openMHA pid> [deadline ms, default 14]
"""
import re, statistics, sys

text = open(sys.argv[1], errors="replace").read()
pid = sys.argv[2]
deadline = float(sys.argv[3]) if len(sys.argv) > 3 else 14.0
cps = int(re.search(r"TRACE_CYCLES_PER_SEC:: (\d+)", text).group(1))
ev = re.compile(r"^t:0x([0-9a-f]+) CPU:\d+ THREAD\s*:(TH\w+)\s+pid:(\d+) tid:(\d+) priority:(\d+) policy:(\d+)", re.M)

# The audio thread: the thread of that pid at SCHED_FIFO (policy 1).
states = [(int(m.group(1), 16), m.group(2), m.group(4)) for m in ev.finditer(text)
          if m.group(3) == pid and m.group(6) == "1"]
if not states:
    sys.exit(f"no SCHED_FIFO thread of pid {pid} in the trace")
tid = states[0][2]
answers, waits, left = [], [], None
entered = None
for t, s, th in states:
    if th != tid:
        continue
    if s == "THREPLY":
        if left is not None:
            answers.append((t - left) / cps * 1000)
            left = None
        entered = t
    elif entered is not None and s in ("THREADY", "THRUNNING"):
        waits.append((t - entered) / cps * 1000)
        left, entered = t, None
span = (states[-1][0] - states[0][0]) / cps
if not answers:
    sys.exit("no complete block in the trace")
a = sorted(answers)
pct = lambda p: a[min(len(a) - 1, int(p / 100 * len(a)))]
print(f"openMHA pid {pid}, audio thread tid {tid}, {span:.2f} s of trace, {len(a)} blocks answered")
print(f"answer time per block (ms): median {statistics.median(a):.2f}, 99th percentile {pct(99):.2f}, "
      f"longest {a[-1]:.2f}; deadline {deadline:g} ms of each 16 ms block")
print(f"blocks answered after the deadline: {sum(1 for x in a if x > deadline)}")
