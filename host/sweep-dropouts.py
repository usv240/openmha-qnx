"""Measures openMHA ALSA dropouts per second on the QNX VM for several block sizes and period counts."""
import subprocess, time, sys, re
from mhactl import mha
Q = ["powershell", "-NoProfile", "-File", "qssh.ps1"]
def run(cmd): return subprocess.run(Q + ["run", cmd], capture_output=True, text=True).stdout
base = open("live-sine.cfg").read()
results = []
REC = "--rec" in sys.argv
def spec(x):
    v = [int(a) for a in x.split("x")]
    return v[0], v[1], (v[2] if len(v) > 2 else v[1])
for frag, nper, nout in [spec(x) for x in sys.argv[1:] if not x.startswith("--")]:
    cfg = re.sub(r"fragsize = \d+", f"fragsize = {frag}", base)
    if not REC: cfg = cfg.replace("mha.wavrec.record = yes", "mha.wavrec.record = no")
    cfg += f"io.in.nperiods = {nper}\nio.out.nperiods = {nper}\n"
    open("sweep.cfg", "w", newline="\n").write(cfg)
    subprocess.run(Q + ["put", "sweep.cfg", "/data/sweep.cfg"], capture_output=True)
    run("sh /data/mha-bg.sh /data/sweep.cfg")
    time.sleep(2)
    def val(v): return int([l for l in mha([v + "?"])[0][1] if l.strip().lstrip("-").isdigit()][0])
    def cnt(): return val("io.alsa_start_counter")
    c0, t0 = cnt(), time.time(); i0, o0, p0 = val("io.in_xruns"), val("io.out_xruns"), val("io.partial_transfers")
    time.sleep(20)
    c1, t1 = cnt(), time.time(); i1, o1, p1 = val("io.in_xruns"), val("io.out_xruns"), val("io.partial_transfers")
    try: mha(["cmd=quit"], timeout=5)
    except Exception: run("slay -f mha")
    r = (c1 - c0) / (t1 - t0)
    results.append((frag, nper, nout, c1 - c0, round(t1 - t0, 1), round(r, 2)))
    print(("rec " if REC else "") + f"fragsize={frag:5d} ({frag/48:.0f} ms) nperiods in/out={nper}/{nout}: {c1-c0} restarts in {t1-t0:.1f} s = {r:.2f}/s  (capture {i1-i0}, playback {o1-o0}, partial {val('io.partial_transfers') if False else p1-p0})", flush=True)
