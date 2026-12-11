#!/usr/bin/env bash
# trace-takeover.sh: record a QNX kernel trace of the running chain while the openMHA being played is killed,
# so the hot standby's takeover can be read event by event (and checked by an outside analyzer: TraceLens,
# github.com/sheikh2583/QNX-Global-Hackathon, `tracelens analyze`; see docs/independent-checks.md).
#   host/trace-takeover.sh [out dir, default ./takeover] [seconds, default 10] [kill at, default 4]
# Leaves in the out dir: takeover.kev (raw), takeover.pidin.txt (pidin at the start, names and base
# priorities, which TraceLens reads beside the trace) and guard.txt (the guard's counters before and after).
# Decode on a host with the SDP: traceprinter -f takeover.kev > takeover.txt
set -euo pipefail
OUT=${1:-takeover}; S=${2:-10}; K=${3:-4}
O=(-i "${QNX_SSH_KEY:-$HOME/.ssh/qnx_vm}" -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR)
P=${QNX_SSH_PORT:-2222}
q() { ssh "${O[@]}" -p "$P" root@127.0.0.1 "$@"; }
mkdir -p "$OUT"
q 'pidin' > "$OUT/takeover.pidin.txt"
q "grep -E '^(fallback|covered_by_standby|silent_blocks|client_pid|standby_pid) ' /tmp/hearing-guard.status" > "$OUT/guard.txt"
q "rm -f /tmp/takeover.kev
   gs() { sed -n \"s/^\$1 //p\" /tmp/hearing-guard.status; }
   ( sleep $K; p=\$(gs client_pid); kill -9 \$p; echo \"killed openMHA pid \$p at ${K} s\" > /tmp/takeover.note ) &
   tracelogger -w -s $S -f /tmp/takeover.kev >/dev/null 2>&1; sleep 1; cat /tmp/takeover.note"
echo "--- after" >> "$OUT/guard.txt"
q "grep -E '^(fallback|covered_by_standby|silent_blocks|client_pid|standby_pid) ' /tmp/hearing-guard.status" >> "$OUT/guard.txt"
scp "${O[@]}" -P "$P" -O root@127.0.0.1:/tmp/takeover.kev "$OUT/" >/dev/null
ls -la "$OUT"
