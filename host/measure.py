"""measure.py - openMHA dropout measurements on the QNX VM (openMHA -> ALSA io plugin -> QNX io-snd).

Each case starts openMHA with live-sine.cfg (block size and thread priority overridden), reads openMHA's own
monitor counters over TCP, optionally starts self-terminating CPU hogs at a chosen QNX priority for the
measurement window, waits until they have ended, and reads the counters again. Counters are read only while no
hog runs, because a hog above openMHA's control thread would starve the TCP reply.

Runs on Linux, macOS or Windows (OpenSSH client in PATH). The VM must be reachable as in host/run-qemu.*:
ssh on 127.0.0.1:2222 with key ~/.ssh/qnx_vm (override with QNX_SSH_KEY / QNX_SSH_PORT), and openMHA's
port 33337 forwarded. mha-bg.sh first stops the SLM-supervised hearing chain (sh /data/hearing-up.sh to
bring it back): these measurements drive their own openMHA without the control token.

Usage: python host/measure.py <seconds> <case> [<case> ...]
  case = frag:prio:hogs:hogprio      e.g. 768:50:2:20
         frag     openMHA block size in frames (48 kHz)
         prio     SCHED_FIFO priority of openMHA's audio thread, -1 = default scheduling (priority 10)
         hogs     number of CPU hogs (the VM has 2 CPUs), 0 = idle system
         hogprio  QNX priority of the hogs (round robin)
Appends one JSON line per case to docs/results/measurements.jsonl.
"""
import datetime, json, os, re, subprocess, sys, time
from mhactl import mha

HERE = os.path.dirname(os.path.abspath(__file__))
TARGET = os.path.join(HERE, "..", "target")
RESULTS = os.path.join(HERE, "..", "docs", "results", "measurements.jsonl")
KEY = os.environ.get("QNX_SSH_KEY", os.path.expanduser("~/.ssh/qnx_vm"))
PORT = os.environ.get("QNX_SSH_PORT", "2222")
OPTS = ["-i", KEY, "-o", "StrictHostKeyChecking=no", "-o", "UserKnownHostsFile=" + os.devnull,
        "-o", "BatchMode=yes", "-o", "ConnectTimeout=30", "-o", "LogLevel=ERROR"]
KEYS = ("alsa_start_counter", "in_xruns", "out_xruns", "processed_blocks", "device_errors")


def run(cmd):
    return subprocess.run(["ssh", *OPTS, "-p", PORT, "root@127.0.0.1", cmd], capture_output=True, text=True,
                          timeout=120).stdout


def put(a, b):
    subprocess.run(["scp", *OPTS, "-P", PORT, "-O", a, "root@127.0.0.1:" + b], capture_output=True, timeout=120)


def val(v, tries=20):
    for i in range(tries):  # openMHA may still be starting, or the VM may be slow to answer
        try:
            return int([l for l in mha([v + "?"])[0][1] if l.strip().lstrip("-").isdigit()][0])
        except (OSError, IndexError):
            if i == tries - 1:
                raise
            time.sleep(2)


def counters():
    return {k: val("io." + k) for k in KEYS}


secs = float(sys.argv[1])
base = open(os.path.join(TARGET, "live-sine.cfg")).read()
put(os.path.join(TARGET, "hog.sh"), "/data/hog.sh")
mixer = "off" if "disable_sw_mixer=1" in run("cat /data/snd/vsnd/run.conf") else "on"
for case in sys.argv[2:]:
    frag, prio, hogs, hogprio = [int(x) for x in case.split(":")]
    cfg = re.sub(r"fragsize = \d+", f"fragsize = {frag}", base)
    cfg = re.sub(r"io.priority = -?\d+", f"io.priority = {prio}", cfg)
    cfg = cfg.replace("mha.wavrec.record = yes", "mha.wavrec.record = no")
    local_cfg = os.path.join(HERE, "measure.cfg")
    open(local_cfg, "w", newline="\n").write(cfg)
    put(local_cfg, "/data/measure.cfg")
    run("sh /data/mha-bg.sh /data/measure.cfg")
    time.sleep(3)
    s0 = counters()
    t0 = time.time()
    if hogs:
        run(f"sh /data/hog.sh {hogs} {hogprio} {secs}")  # may return only when the hogs end (sshd is starved)
    while time.time() - t0 < secs + (4 if hogs else 0):  # hogs end on their own after `secs`
        time.sleep(1)
    s1 = counters()
    t1 = time.time()
    try:
        mha(["cmd=quit"], timeout=5)
    except Exception:
        run("slay -f mha")
    d = {k: s1[k] - s0[k] for k in KEYS}
    row = dict(frag=frag, block_ms=round(frag / 48, 1), prio=prio, hogs=hogs, hogprio=hogprio,
               load_seconds=secs if hogs else 0, window_seconds=round(t1 - t0, 1),
               expected_blocks=int((t1 - t0) * 48000 / frag), processed_blocks=d["processed_blocks"],
               lost_ms=max(0, round(((t1 - t0) * 48000 / frag - d["processed_blocks"]) * frag / 48)),
               restarts=d["alsa_start_counter"],
               capture_xruns=d["in_xruns"], playback_xruns=d["out_xruns"],
               device_errors=d["device_errors"], io_snd_mixer=mixer,
               when=datetime.datetime.now().isoformat(timespec="seconds"))
    print(json.dumps(row), flush=True)
    with open(RESULTS, "a") as f:
        f.write(json.dumps(row) + "\n")
