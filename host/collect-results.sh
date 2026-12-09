#!/usr/bin/env bash
# collect-results.sh: run every on-target test and measurement against a booted image, and write the raw
# output into docs/results/ (the files the README's numbers come from).
#   host/run-qemu.sh none   (or host\run-qemu.ps1 -Audio silent)   then:   host/collect-results.sh
# Env: QNX_SSH_KEY (default ~/.ssh/qnx_vm), QNX_SSH_PORT (2222), WORK (for the build summary, default
# ~/openmha-qnx-work; skipped if absent, e.g. when the image was built in WSL and this runs on Windows).
# Takes about 15 minutes. Restarts parts of the hearing chain on purpose (recovery tests).
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"; REPO="$(cd "$HERE/.." && pwd)"; R="$REPO/docs/results"
KEY=${QNX_SSH_KEY:-$HOME/.ssh/qnx_vm}; PORT=${QNX_SSH_PORT:-2222}
O=(-i "$KEY" -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o ConnectTimeout=30)
q() { ssh "${O[@]}" -p "$PORT" root@127.0.0.1 "$@"; }
PY=python3; $PY -c 'import sys' 2>/dev/null || PY=python   # Windows (Git Bash) has python, not python3
mkdir -p "$R"
stamp() { echo "# $1 - $(date -u +%Y-%m-%dT%H:%MZ) - $(q 'uname -a')"; }

echo "waiting for the hearing chain"; q 'waitfor /dev/mha 120' >/dev/null
{ stamp "boot: /tmp/hearing-boot.log and the processes SLM started"
  q 'cat /tmp/hearing-boot.log; echo; pidin -F "%a %b %N %p %J" | grep -E "slm|io-snd|guard|mha" | grep -v grep; echo; ls -la /data/var/run/hearing'
} > "$R/boot-qnx.txt"
echo "test-hearing";   { stamp "target/test-hearing.sh";   q 'sh /data/test-hearing.sh 2>&1'; }   > "$R/test-hearing-qnx.txt"
echo "recovery-time";  { stamp "target/recovery-time.sh 5"; q 'sh /data/recovery-time.sh 5 2>&1'; } > "$R/recovery-time-qnx.txt"
echo "load-test";      { stamp "target/load-test.sh 10 (3 rounds)"; for i in 1 2 3; do q 'sh /data/load-test.sh 10 "20 51" 2>&1'; done; } > "$R/load-test-qnx.txt"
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
grep -h -E '^summary|^runners|^total tests' "$R/test-hearing-qnx.txt" "$R/unit-tests-qnx.txt"
cat "$R/recovery-time-qnx.txt" "$R/load-test-qnx.txt"
# openMHA's own scheduling, without the guard (MHAIOalsa straight to io-snd): audio thread at SCHED_FIFO 50
# against default priority, under 2 CPU hogs at priority 20. Stops the chain; hearing-up.sh restores it.
echo "priority measurement (host/measure.py)"
$PY "$REPO/host/measure.py" 20 768:50:2:20 768:-1:2:20
q 'sh /data/hearing-up.sh > /dev/null 2>&1; waitfor /dev/mha 60' && echo "hearing chain restored"
