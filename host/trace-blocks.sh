#!/usr/bin/env bash
# trace-blocks.sh: record a QNX kernel trace of the running hearing chain and report how long openMHA takes
# to answer each block of hearing-guard, as the kernel saw it (tools/trace_blocks.py explains how).
#   source ~/qnx800/qnxsdp-env.sh      # traceprinter runs on the host and needs the SDP environment
#   host/trace-blocks.sh [seconds, default 10] > docs/results/trace-blocks-qnx.txt
# The target runs procnto-smp-instr (QNX ships only instrumented kernels) and has tracelogger in the image.
# Env: QNX_SSH_KEY (default ~/.ssh/qnx_vm), QNX_SSH_PORT (2222), TRACEPRINTER (command that runs traceprinter;
# e.g. a wrapper that calls it in WSL when this script runs in Git Bash on Windows, where QEMU's port is).
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"; S=${1:-10}
O=(-i "${QNX_SSH_KEY:-$HOME/.ssh/qnx_vm}" -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR)
P=${QNX_SSH_PORT:-2222}
q() { ssh "${O[@]}" -p "$P" root@127.0.0.1 "$@"; }
TP=${TRACEPRINTER:-traceprinter}
command -v "$TP" >/dev/null || { echo "$TP not found: source ~/qnx800/qnxsdp-env.sh first" >&2; exit 1; }
PY=python3; $PY -c 'import sys' 2>/dev/null || PY=python
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
pid=$(q 'pidin -p mha -F "%a" | tail -1' | tr -d ' \r')
g0=$(q 'grep "^fallback " /tmp/hearing-guard.status')
echo "# host/trace-blocks.sh $S - $(date -u +%Y-%m-%dT%H:%MZ) - $(q 'uname -a')"
echo "# on the target: tracelogger -w -s $S -f /tmp/blocks.kev ; on the host: traceprinter -f blocks.kev"
q "rm -f /tmp/blocks.kev; tracelogger -w -s $S -f /tmp/blocks.kev >/dev/null 2>&1"
g1=$(q 'grep "^fallback " /tmp/hearing-guard.status')
scp "${O[@]}" -P "$P" -O root@127.0.0.1:/tmp/blocks.kev "$T/" >/dev/null
# traceprinter may report "traceparser() failed" at the end of the last, partly filled buffer: keep what it
# printed if it has the kernel events.
"$TP" -f "$T/blocks.kev" > "$T/blocks.txt" 2>"$T/tp.err" || true
grep -q "KERNEL EVENTS" "$T/blocks.txt" || { cat "$T/tp.err" >&2; exit 1; }
$PY "$HERE/../tools/trace_blocks.py" "$T/blocks.txt" "$pid" "$(q 'grep "^deadline_ms " /tmp/hearing-guard.status' | awk '{print $2}')"
echo "hearing-guard fallback blocks during the trace: $(( ${g1#fallback } - ${g0#fallback} ))"
