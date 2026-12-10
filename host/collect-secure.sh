#!/usr/bin/env bash
# collect-secure.sh: on an image built with SECPOL=secure, record what the loaded security policy allows
# each hearing-chain type and what it refuses, and run the on-target checks under it. Writes
# docs/results/secpol-qnx.txt and docs/results/test-hearing-secure-qnx.txt.
#   SECPOL=secure scripts/50-image.sh ...; host/run-qemu.sh none (image-secure); host/collect-secure.sh
# Env: QNX_SSH_KEY (default ~/.ssh/qnx_vm), QNX_SSH_PORT (2222).
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"; R="$(cd "$HERE/.." && pwd)/docs/results"
KEY=${QNX_SSH_KEY:-$HOME/.ssh/qnx_vm}; PORT=${QNX_SSH_PORT:-2222}
O=(-i "$KEY" -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o ConnectTimeout=30)
q() { ssh "${O[@]}" -p "$PORT" root@127.0.0.1 "$@"; }
stamp() { echo "# $1 - $(date -u +%Y-%m-%dT%H:%MZ) - $(q 'uname -a')"; }
q 'waitfor /dev/mha 120' >/dev/null
q '[ -e /proc/boot/secpol.bin ]' || { echo "no security policy loaded: boot the SECPOL=secure image"; exit 1; }
sleep 5   # hearing-scene starts after /dev/mha
{ stamp "QNX security policy on the SECPOL=secure image"
  q 'echo "## loaded policy: $(ls -l /proc/boot/secpol.bin)"
     echo; echo "## the hearing chain and its types (pidin %_)"
     pidin -F "%a %N %U %_" | grep -E "slm|io-snd|hearing-guard|mha|scene|panel|sshd" | sort -u -k2,2
     for t in mha_t hearing_guard_t mha_resmgr_t scene_t panel_t; do
         echo; echo "## secpol -t $t -f capability"; secpol -t $t -f capability 2>&1 | sed -n "/PMR/,/EOL/p"
     done
     echo; echo "## openMHA type, uid 0: open the sound card, stop the guard"
     g=$(pidin -p hearing-guard -F "%a" | tail -1 | tr -d " ")
     on -T mha_t /bin/sh -c ": < /dev/snd/pcmC0D0p" 2>&1; echo "open: exit $?"
     on -T mha_t /bin/sh -c "kill -STOP $g" 2>&1; echo "kill -STOP guard: exit $?"
     echo; echo "## the classifier'"'"'s type: open the sound card, reach openMHA'"'"'s control port, stop the guard"
     on -T scene_t -u 1503:1503 /bin/sh -c ": < /dev/snd/pcmC0D0p" 2>&1; echo "open: exit $?"
     r=$(on -T scene_t -u 1503:1503 /data/mhatalk "x" "mha.mhachain.volume.gains?val" 2>&1); e=$?
     echo "$r" | head -2; echo "TCP to openMHA: exit $e"
     on -T scene_t -u 1503:1503 /bin/sh -c "kill -STOP $g" 2>&1; echo "kill -STOP guard: exit $?"
     echo; echo "## the web panel'"'"'s type: open the sound card, reach openMHA'"'"'s control port, stop the guard"
     on -T panel_t -u 1504:1504 /bin/sh -c ": < /dev/snd/pcmC0D0p" 2>&1; echo "open: exit $?"
     r=$(on -T panel_t -u 1504:1504 /data/mhatalk "x" "mha.mhachain.volume.gains?val" 2>&1); e=$?
     echo "$r" | head -2; echo "TCP to openMHA without the token: exit $e"
     on -T panel_t -u 1504:1504 /bin/sh -c "kill -STOP $g" 2>&1; echo "kill -STOP guard: exit $?"
     echo; echo "## root (user_root_t), for comparison"
     : < /dev/snd/pcmC0D0p; echo "open: exit $?"
     echo; echo "## root cannot load another policy"
     secpolpush /proc/boot/secpol.bin 2>&1; echo "secpolpush: exit $?"'
} > "$R/secpol-qnx.txt" 2>&1
{ stamp "target/test-hearing.sh on the SECPOL=secure image (target/secpol/hearing.policy enforced)"
  q 'sh /data/test-hearing.sh 2>&1'; } > "$R/test-hearing-secure-qnx.txt"
grep -h '^summary' "$R/test-hearing-secure-qnx.txt"
