#!/usr/bin/env bash
# demo.sh: the project in about 90 seconds. Runs target/demo.sh on the booted image (host/run-qemu.sh or
# host\run-qemu.ps1 -Audio silent): six faults, each with what the listener heard, from the guard's own
# counters. Open http://127.0.0.1:8080 (the Lab tab) beside it to watch the blocks change hands.
#   host/demo.sh              (QNX_SSH_KEY, QNX_SSH_PORT as in collect-results.sh)
set -euo pipefail
KEY=${QNX_SSH_KEY:-$HOME/.ssh/qnx_vm}; PORT=${QNX_SSH_PORT:-2222}
exec ssh -i "$KEY" -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR \
    -p "$PORT" root@127.0.0.1 'sh /data/demo.sh'
