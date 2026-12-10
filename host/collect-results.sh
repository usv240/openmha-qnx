#!/usr/bin/env bash
# collect-results.sh: run every on-target test and measurement against a booted image, and write the raw
# output into docs/results/ (the files the README's numbers come from).
#   host/run-qemu.sh none   (or host\run-qemu.ps1 -Audio silent)   then:   host/collect-results.sh
# Env: QNX_SSH_KEY (default ~/.ssh/qnx_vm), QNX_SSH_PORT (2222), WORK (for the build summary, default
# ~/openmha-qnx-work; skipped if absent, e.g. when the image was built in WSL and this runs on Windows).
# Takes about 25 minutes. Restarts parts of the hearing chain on purpose (recovery tests).
set -euo pipefail
HERE="${COLLECT_HERE:-$(cd "$(dirname "$0")" && pwd)}"
# bash reads a script as it runs it: run a copy, so editing this file during a run cannot break the run.
if [ -z "${COLLECT_HERE:-}" ]; then c=$(mktemp); cp "$0" "$c"; COLLECT_HERE="$HERE" exec bash "$c" "$@"; fi
REPO="$(cd "$HERE/.." && pwd)"; R="$REPO/docs/results"
KEY=${QNX_SSH_KEY:-$HOME/.ssh/qnx_vm}; PORT=${QNX_SSH_PORT:-2222}
O=(-i "$KEY" -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o ConnectTimeout=30)
q() { ssh "${O[@]}" -p "$PORT" root@127.0.0.1 "$@"; }
PY=python3; $PY -c 'import sys' 2>/dev/null || PY=python   # Windows (Git Bash) has python, not python3
mkdir -p "$R"
stamp() { echo "# $1 - $(date -u +%Y-%m-%dT%H:%MZ) - $(q 'uname -a')"; }

echo "waiting for the hearing chain"; q 'waitfor /dev/mha 120' >/dev/null
echo "boot time";      { stamp "host/boot-time.sh 3: three reboots, seconds since the kernel started"; bash "$HERE/boot-time.sh" 3; } > "$R/boot-time-qnx.txt"
{ stamp "boot: /tmp/hearing-boot.log and the processes SLM started"
  q 'cat /tmp/hearing-boot.log; echo; echo "sound after the kernel started (the guard'"'"'s CLOCK_MONOTONIC; restarts of the guard since boot: see its pid):"; grep -E "^first_(block|processed)_s" /tmp/hearing-guard.status; echo; pidin -F "%a %b %N %p %J" | grep -E "slm|io-snd|guard|mha" | grep -v grep; echo; ls -la /data/var/run/hearing'
} > "$R/boot-qnx.txt"
echo "test-hearing";   { stamp "target/test-hearing.sh";   q 'sh /data/test-hearing.sh 2>&1'; }   > "$R/test-hearing-qnx.txt"
echo "recovery-time";  { stamp "target/recovery-time.sh 5"; q 'sh /data/recovery-time.sh 5 2>&1'; } > "$R/recovery-time-qnx.txt"
echo "guard gap";      { stamp "target/guard-gap.sh 10 (the guard killed with nothing polling during its restart)"; q 'sh /data/guard-gap.sh 10 2>&1'; } > "$R/guard-gap-qnx.txt"
echo "load-test";      { stamp "target/load-test.sh 10 (3 rounds)"; for i in 1 2 3; do q 'sh /data/load-test.sh 10 "20 51 51s" 2>&1'; done; } > "$R/load-test-qnx.txt"
echo "steady state";   { stamp "60 s of the running chain, no faults: blocks openMHA missed its deadline in"
  q 'g() { sed -n "s/^$1 //p" /tmp/hearing-guard.status; }; b=$(g blocks); f=$(g fallback); l=$(g late); s=$(g silent_blocks); sleep 60
     echo "$(( $(g blocks) - b )) blocks, $(( $(g fallback) - f )) played from the fallback ($(( $(g late) - l )) of them answered late by openMHA), $(( $(g silent_blocks) - s )) silent"'
} > "$R/steady-state-qnx.txt"
echo "recovery, tone"; { stamp "target/recovery-time.sh -t 3 (test tone in place of the microphone)"; q 'sh /data/recovery-time.sh -t 3 2>&1'; } > "$R/recovery-tone-qnx.txt"
scp "${O[@]}" -P "$PORT" -O root@127.0.0.1:/tmp/guard-levels.txt root@127.0.0.1:/tmp/guard-faults.txt "$R/" >/dev/null
$PY "$HERE/plot-levels.py" "$R/guard-levels.txt" "$R/guard-faults.txt" "$R/guard-levels.png" > "$R/guard-levels-summary.txt"   || echo "plot-levels.py failed (needs matplotlib); the raw record is in $R/guard-levels.txt"
echo "chaos";          { stamp "target/chaos.sh 120 (random faults, test tone in place of the microphone)"; q 'sh /data/chaos.sh 120 2>&1'; } > "$R/chaos-qnx.txt"
scp "${O[@]}" -P "$PORT" -O root@127.0.0.1:/tmp/guard-levels.txt "$R/chaos-levels.txt" >/dev/null
scp "${O[@]}" -P "$PORT" -O root@127.0.0.1:/tmp/guard-faults.txt "$R/chaos-faults.txt" >/dev/null
$PY "$HERE/plot-levels.py" "$R/chaos-levels.txt" "$R/chaos-faults.txt" "$R/chaos-levels.png" > "$R/chaos-levels-summary.txt" || true
echo "delay";          { stamp "target/delay-test.sh 20 (clicks in place of the microphone)"; q 'sh /data/delay-test.sh 20 2>&1'; } > "$R/delay-qnx.txt"
{ stamp "/tmp/hearing-guard.log after the recovery and load tests"; q 'cat /tmp/hearing-guard.log'; } > "$R/guard-log-qnx.txt"
echo "unit tests";     { stamp "target/run-unit-tests.sh"; q 'sh /data/run-unit-tests.sh 2>&1'; } > "$R/unit-tests-qnx.txt"
echo "file tests";     { stamp "target/file-tests.sh";     q 'rm -rf /tmp/ft; sh /data/file-tests.sh 2>&1'; } > "$R/file-timing-qnx.txt"
T=$(mktemp -d); scp "${O[@]}" -P "$PORT" -O 'root@127.0.0.1:/tmp/ft/*.wav' 'root@127.0.0.1:/tmp/ft/timing.txt' "$T/" >/dev/null
rm -f "$T/null.wav"
{ echo "# tools/levels_report.py on the recordings of target/file-tests.sh ($(date -u +%Y-%m-%d))"; echo
  $PY "$REPO/tools/levels_report.py" "$T" --json "$R/file-tests.json"; } > "$R/file-tests.md"
rm -rf "$T"
W=${WORK:-$HOME/openmha-qnx-work}
[ -f "$W/out/build-summary.txt" ] && cp "$W/out/build-summary.txt" "$W/out/unit-test-dirs.txt" "$R/"
# The two demos, as sound, pictures and video (docs/listen, docs/scene); the plots need numpy, scipy and
# matplotlib, the videos ffmpeg.
G=(scp "${O[@]}" -P "$PORT" -O)
echo "listening test"; L="$REPO/docs/listen"; mkdir -p "$L"
q 'sh /data/listen-demo.sh 2>&1' > "$L/listen-demo.txt"
"${G[@]}" root@127.0.0.1:/tmp/guard-out.bin root@127.0.0.1:/tmp/guard-faults.txt "$L/" >/dev/null
$PY "$REPO/tools/wav2raw.py" "$REPO/target/media/speech.wav" "$L/speech.raw"
$PY "$HERE/listen.py" "$L/guard-out.bin" "$L/guard-faults.txt" "$L" "$L/speech.raw" || echo "listen.py failed (needs numpy, scipy, matplotlib)"
rm -f "$L/guard-out.bin" "$L/speech.raw"
echo "scene classifier"; C="$REPO/docs/scene"; mkdir -p "$C"
q 'sh /data/scene-demo.sh 2>&1' > "$C/scene-demo.txt"
"${G[@]}" root@127.0.0.1:/tmp/guard-out.bin root@127.0.0.1:/tmp/scene-timeline.txt "$C/" >/dev/null
$PY "$REPO/scene/plot-day.py" "$C/guard-out.bin" "$C/scene-timeline.txt" "$REPO/target/media/day-places.txt" "$C" \
    || echo "plot-day.py failed (needs numpy, scipy, matplotlib)"
rm -f "$C/guard-out.bin"
grep -h -E '^summary|^runners|^total tests' "$R/test-hearing-qnx.txt" "$R/unit-tests-qnx.txt"
cat "$R/steady-state-qnx.txt" "$R/recovery-time-qnx.txt" "$R/load-test-qnx.txt" "$R/guard-levels-summary.txt" "$R/chaos-qnx.txt" "$R/delay-qnx.txt"
# openMHA's answer time per block from a kernel trace (needs traceprinter: source ~/qnx800/qnxsdp-env.sh).
if command -v "${TRACEPRINTER:-traceprinter}" >/dev/null; then
  echo "trace-blocks"; { for i in 1 2 3; do bash "$HERE/trace-blocks.sh" 10; echo; done; } > "$R/trace-blocks-qnx.txt"
else echo "no traceprinter: trace-blocks-qnx.txt not refreshed"; fi
# openMHA's own scheduling, without the guard (MHAIOalsa straight to io-snd): audio thread at SCHED_FIFO 50
# against default priority, under 2 CPU hogs at priority 20. Stops the chain; hearing-up.sh restores it.
echo "priority measurement (host/measure.py)"
$PY "$REPO/host/measure.py" 20 768:50:2:20 768:-1:2:20
q 'sh /data/hearing-up.sh > /dev/null 2>&1; waitfor /dev/mha 60' && echo "hearing chain restored"
