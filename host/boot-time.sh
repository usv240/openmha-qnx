#!/usr/bin/env bash
# boot-time.sh: how soon after power-on the wearer hears sound. Reboots the guest N times (default 3) and
# prints each boot's timeline from /tmp/hearing-boot.log: seconds since the QNX kernel started
# (CLOCK_MONOTONIC) at each step of target/hearing-up.sh, at each SLM component's start, at the guard's
# first block played (sound) and at its first block of openMHA's output (processed sound).
# The time before the kernel starts (QEMU's BIOS, loading the IFS) is not included.
#   host/boot-time.sh [reboots]        (QNX_SSH_KEY, QNX_SSH_PORT as in collect-results.sh)
set -euo pipefail
KEY=${QNX_SSH_KEY:-$HOME/.ssh/qnx_vm}; PORT=${QNX_SSH_PORT:-2222}
O=(-i "$KEY" -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o ConnectTimeout=10)
q() { ssh "${O[@]}" -p "$PORT" root@127.0.0.1 "$@"; }
done_boot() { q 'grep -q "SLM ran it" /tmp/hearing-boot.log 2>/dev/null && echo up' 2>/dev/null | grep -q up; }
N=${1:-3}
for i in $(seq 1 "$N"); do
    q 'shutdown -S reboot >/dev/null 2>&1 &' || true
    sleep 30
    for t in $(seq 1 60); do done_boot && break; sleep 5; done
    echo "== boot $i"
    q 'cat /tmp/hearing-boot.log'
    echo
done
