#!/usr/bin/env bash
# Build a QNX 8.0 x86_64 QEMU image (mkqnximage) with the hearing-aid chain built in:
#   /data holds openMHA, the sound stack, SLM, mha-resmgr and the target/ scripts, and the image's
#   post_startup.sh runs /data/hearing-up.sh at boot (io-snd -> openMHA -> /dev/mha, all under SLM).
# Usage: scripts/50-image.sh [ssh public key, default ~/.ssh/id_ed25519.pub]
# Output: $WORK/image/output/{ifs.bin,disk-qemu}; boot them with host/run-qemu.sh or host/run-qemu.ps1.
set -euo pipefail
source "$(dirname "$0")/env.sh"
KEY=${1:-$HOME/.ssh/id_ed25519.pub}
[ -f "$KEY" ] || { echo "need an ssh public key for root login: $KEY (ssh-keygen -t ed25519)"; exit 1; }
I="$WORK/image"; H="$I/data-stage"; mkdir -p "$I/local/snippets"; rm -rf "$H"; mkdir -p "$H"

step "stage /data"
for f in openmha-qnx.tar mha-unit-tests.tar qnx-snd.tar slm-pkg.tar mha-resmgr mhatalk hog hearing-guard guard-probe priv-probe; do cp "$OUT/$f" "$H/"; done
cp "$REPO"/target/*.sh "$REPO"/target/*.cfg "$REPO"/target/*.xml "$REPO"/target/*.args "$REPO"/target/hearing "$H/"
python3 "$REPO/tools/make_levels.py" "$H/levels-in.wav" "$H/probe-in.wav"
sed -i 's/\r$//' "$H"/*.sh "$H"/*.cfg "$H"/*.xml "$H"/*.args "$H"/hearing

{
  echo "# data_files.custom - openmha-qnx hearing-aid chain"
  for f in "$H"/*; do
      b=$(basename "$f"); case $b in *.sh|mha-resmgr|mhatalk|hog|hearing|hearing-guard|guard-probe|priv-probe) p=755 ;; *) p=644 ;; esac
      echo "[uid=0 gid=0 perms=$p] $b = $f"
  done
} > "$I/local/snippets/data_files.custom"
cat > "$I/local/snippets/post_start.custom" <<'EOS'
# post_start.custom - openmha-qnx: start the hearing-aid chain (io-snd -> openMHA -> /dev/mha) under SLM.
if [ -f /data/hearing-up.sh ]; then sh /data/hearing-up.sh > /tmp/hearing-boot.log 2>&1 & fi
EOS

step "mkqnximage"
cd "$I"
mkqnximage --type=qemu --arch=$ARCH --noprompt --ssh-ident="$KEY" --hostname=qnxmha \
  --ram=512M --cpu=2 --ip=dhcp --graphics=no --data-size=1024 --force --clean > mkqnximage.log 2>&1 \
  || { tail -20 mkqnximage.log; exit 1; }
grep -q hearing-up output/build/post_startup.sh
ls -la output/ifs.bin output/disk-qemu
