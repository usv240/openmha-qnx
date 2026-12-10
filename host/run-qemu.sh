#!/usr/bin/env bash
# Boot the image from scripts/50-image.sh in QEMU (Linux host; QEMU 8.2 or later for virtio-sound-pci).
# Windows: host/run-qemu.ps1. Ubuntu 22.04 ships QEMU 6.2: install a newer QEMU (e.g. from source or a PPA).
# Usage: host/run-qemu.sh [audio backend: none|pa|pipewire|alsa|wav, default none] [image dir]
#   none      audio paced in real time, capture reads silence (good for tests)
#   pa / pipewire / alsa   your speakers and microphone: a live hearing-aid loop. Use headphones:
#             laptop speakers next to the laptop microphone can howl.
#   wav       playback recorded to guest-out.wav
# SSH: ssh -p 2222 root@127.0.0.1 (key given to 50-image.sh). Serial console: console.log.
set -euo pipefail
AUDIO=${1:-none}
IMG=${2:-${WORK:-$HOME/openmha-qnx-work}/image/output}
case $AUDIO in
  wav) AD="wav,id=snd0,path=guest-out.wav" ;;
  *)   AD="$AUDIO,id=snd0" ;;
esac
ACCEL=tcg,thread=multi,tb-size=256
[ -w /dev/kvm ] && ACCEL=kvm
exec qemu-system-x86_64 -accel $ACCEL -machine pc -cpu max -smp 2 -m 512M \
  -kernel "$IMG/ifs.bin" -drive file="$IMG/disk-qemu",format=raw,if=ide,id=drv0 \
  -netdev user,id=net0,hostfwd=tcp:127.0.0.1:2222-:22,hostfwd=tcp:127.0.0.1:33337-:33337,hostfwd=tcp:127.0.0.1:8080-:8080 -device virtio-net-pci,netdev=net0 \
  -device virtio-rng-pci -audiodev "$AD" -device virtio-sound-pci,audiodev=snd0 \
  -display none -serial file:console.log -monitor none
