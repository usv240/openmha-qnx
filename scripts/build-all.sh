#!/usr/bin/env bash
# Build everything from a clean checkout: fetch + patch upstreams, dependencies, openMHA, sound stack,
# then the QEMU image. Needs the QNX SDP 8.0 on a Linux host (or WSL2): source ~/qnx800/qnxsdp-env.sh
# Usage: scripts/build-all.sh [ssh public key for the image]
set -euo pipefail
d=$(dirname "$0")
start=$(date +%s)
bash "$d/10-fetch.sh"
bash "$d/20-deps.sh"
bash "$d/30-openmha.sh"
bash "$d/40-sound.sh"
bash "$d/50-image.sh" "$@"
echo; echo "build-all: done in $(( $(date +%s) - start )) s"
