#!/usr/bin/env bash
# Build a QNX 8.0 QEMU image ($ARCH, scripts/env.sh: x86_64 for QEMU pc, aarch64le for QEMU virt) (mkqnximage) with the hearing-aid chain built in:
#   /data holds openMHA, the sound stack, SLM, mha-resmgr and the target/ scripts, and the image's
#   post_startup.sh runs /data/hearing-up.sh at boot (io-snd -> openMHA -> /dev/mha, all under SLM).
# Usage: scripts/50-image.sh [ssh public key, default ~/.ssh/id_ed25519.pub]
#   SECPOL=develop  record a security policy while the system runs (secpolgenerate), image in $WORK/image-develop
#   SECPOL=secure   enforce target/secpol/hearing.policy, image in $WORK/image-secure
# Output: $WORK/image/output/{ifs.bin,disk-qemu}; boot them with host/run-qemu.sh or host/run-qemu.ps1.
set -euo pipefail
source "$(dirname "$0")/env.sh"
KEY=${1:-$HOME/.ssh/id_ed25519.pub}
[ -f "$KEY" ] || { echo "need an ssh public key for root login: $KEY (ssh-keygen -t ed25519)"; exit 1; }
SECPOL=${SECPOL:-no}; POLICY=${POLICY:-$REPO/target/secpol/hearing.policy}
case $SECPOL in no) I="$WORK/image" ;; develop|secure) I="$WORK/image-$SECPOL" ;; *) echo "SECPOL must be no, develop or secure"; exit 1 ;; esac
[ $ARCH = x86_64 ] || I="$I-$ARCH"
secpol_opts=(--secpol=$SECPOL)
[ $SECPOL = secure ] && secpol_opts+=(--policy="$POLICY")
# aarch64: QEMU virt with a Cortex-A76 (mkqnximage's ARMv8.2-A preset), the core of the Raspberry Pi 5.
arch_opts=(); [ $ARCH = aarch64le ] && arch_opts=(--aarch64-version=8.2)
H="$I/data-stage"; mkdir -p "$I/local/snippets"; rm -rf "$H"; mkdir -p "$H"

step "stage /data"
for f in openmha-qnx.tar mha-unit-tests.tar qnx-snd.tar slm-pkg.tar mha-resmgr mhatalk hog since-boot hearing-guard hearing-alert guard-probe priv-probe hearing-scene hearing-panel speech-lift; do cp "$OUT/$f" "$H/"; done
cp "$REPO/panel/index.html" "$H/panel.html"
# Inputs for listen-demo.sh (speech) and scene-demo.sh (a minute through five places), as the guard plays them.
python3 "$REPO/tools/wav2raw.py" "$REPO/target/media/speech.wav" "$H/speech.raw"
python3 "$REPO/tools/wav2raw.py" "$REPO/target/media/day.wav" "$H/day.raw"
cp "$REPO"/target/*.sh "$REPO"/target/*.cfg "$REPO"/target/*.xml "$REPO"/target/*.args "$REPO"/target/hearing "$H/"
python3 "$REPO/tools/make_levels.py" "$H/levels-in.wav" "$H/probe-in.wav"
sed -i 's/\r$//' "$H"/*.sh "$H"/*.cfg "$H"/*.xml "$H"/*.args "$H"/hearing

{
  echo "# data_files.custom - openmha-qnx hearing-aid chain"
  for f in "$H"/*; do
      b=$(basename "$f"); case $b in *.sh|mha-resmgr|mhatalk|hog|since-boot|hearing|hearing-guard|hearing-alert|guard-probe|priv-probe|hearing-scene|hearing-panel|speech-lift) p=755 ;; *) p=644 ;; esac
      echo "[uid=0 gid=0 perms=$p] $b = $f"
  done
} > "$I/local/snippets/data_files.custom"
# Early audio: the chain starts from the IFS startup script, as soon as /data is mounted, in parallel
# with the rest of the startup (target/early-hearing.sh), not at the end of post_startup.sh.
sed 's/\r$//' "$REPO/target/early-hearing.sh" > "$I/early-hearing.sh"
cat > "$I/local/snippets/ifs_files.custom" <<EOS
# ifs_files.custom - openmha-qnx: starts the hearing-aid chain early in the boot
[uid=0 gid=0 perms=0755] early-hearing.sh = $I/early-hearing.sh
EOS
cat > "$I/local/snippets/ifs_start.custom" <<'EOS'
# ifs_start.custom - openmha-qnx: start the hearing-aid chain as soon as /data is mounted (early audio)
    ksh /proc/boot/early-hearing.sh &
EOS
cat > "$I/local/snippets/post_start.custom" <<'EOS'
# post_start.custom - openmha-qnx: the hearing-aid chain is started earlier, from the IFS (early-hearing.sh)
EOS

step "mkqnximage"
cd "$I"
mkqnximage --type=qemu --arch=$ARCH --noprompt --ssh-ident="$KEY" --hostname=qnxmha \
  --ram=512M --cpu=2 --ip=dhcp --graphics=no --data-size=1024 "${secpol_opts[@]}" "${arch_opts[@]}" --force --clean > mkqnximage.log 2>&1 \
  || { tail -20 mkqnximage.log; exit 1; }
if [ $SECPOL = secure ]; then
  # No login shell on the serial console of the enforcing image: the only way in is ssh with the key.
  # (Found by Sentinel, github.com/dropjoin/sentinel-qnx: mkqnximage's startup template always starts
  # `ksh -l` on the console.) Take it out of the generated startup.sh, then run mkqnximage again with the
  # same options and --build=all: unchanged options mean it does not regenerate output/build, it only builds
  # the disk from it. (The `ksh -l` in ifs.build is the shell sshd starts for a login, and stays.)
  sed -i '/ksh -l$/d' output/build/startup.sh
  mkqnximage --type=qemu --arch=$ARCH --noprompt --ssh-ident="$KEY" --hostname=qnxmha \
    --ram=512M --cpu=2 --ip=dhcp --graphics=no --data-size=1024 "${secpol_opts[@]}" "${arch_opts[@]}" --build=all >> mkqnximage.log 2>&1 \
    || { tail -20 mkqnximage.log; exit 1; }
  if grep -q 'ksh -l' output/build/startup.sh || grep -aEq -- '-d -t [^ ]+ ksh -l' output/ifs.bin; then
    echo "the secure image still starts a console shell"; exit 1
  fi
fi
grep -q early-hearing output/build/ifs.build
ls -la output/ifs.bin output/disk-qemu
