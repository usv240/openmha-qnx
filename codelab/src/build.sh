#!/usr/bin/env bash
# build.sh: build everything the codelab "Sound on QNX 8.0 in QEMU" puts on the target, into $LAB/out.
# It runs the build commands of steps 4 to 9 of the codelab (codelab/qnx-audio-qemu.md) in one go.
#   source ~/qnx800/qnxsdp-env.sh
#   codelab/src/build.sh                 # LAB defaults to ~/qnx-audio-lab
# Then copy the result to the target:  scp -O -P 2222 ~/qnx-audio-lab/out/* root@127.0.0.1:/data/
# VSND=<dir> uses an existing qnx-virtio-snd checkout that already has the patches applied.
set -euo pipefail
: "${QNX_TARGET:?source the QNX SDP 8.0 environment first: source ~/qnx800/qnxsdp-env.sh}"
SRC="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO="$(cd "$SRC/../.." && pwd)"
LAB=${LAB:-$HOME/qnx-audio-lab}
OUT=$LAB/out
VSND=${VSND:-$LAB/qnx-virtio-snd}
T=$QNX_TARGET/x86_64
mkdir -p "$OUT"

echo "==> virtio sound driver (qnx-virtio-snd 109716e + patches/qnx-virtio-snd)"
if [ ! -d "$VSND/.git" ]; then
    git clone --quiet https://github.com/Midknight56/qnx-virtio-snd.git "$VSND"
    git -C "$VSND" checkout --quiet 109716e022f6fabc489b217b2614a41dc83ae62b
    git -C "$VSND" -c user.name=lab -c user.email=lab@localhost am --quiet "$REPO"/patches/qnx-virtio-snd/*.patch
fi
cc=(qcc -Vgcc_ntox86_64 -std=gnu11 -Wall -Wextra -Werror -I"$VSND/src/core" -I"$VSND/src/qnx")
B=$(mktemp -d)
"${cc[@]}" -fPIC -shared "$VSND"/src/core/*.c "$VSND"/src/qnx/*.c -lhypS -lpci -o "$B/sndrv-ctrl-virtio_snd.so"
"${cc[@]}" "$VSND/tools/vsnd-info.c" -o "$B/vsnd-info"

echo "==> sound stack from your SDP (io-snd, libasound, aplay/arecord, mixer DLLs) -> qnx-snd.tar"
S=$(mktemp -d); mkdir -p "$S"/bin "$S"/lib "$S"/dll "$S"/vsnd
cp "$T"/sbin/io-snd "$T"/usr/bin/aplay "$T"/usr/bin/arecord "$T"/usr/bin/snd_info "$S"/bin/
cp "$T"/lib/libasound.so.5 "$S"/lib/
cp "$T"/lib/dll/snd-swmix.so "$T"/lib/dll/snd-splitter.so "$T"/lib/dll/snd-restore.so "$S"/dll/
cp "$B"/sndrv-ctrl-virtio_snd.so "$B"/vsnd-info "$VSND"/conf/io_snd_virtio.conf "$S"/vsnd/
tar -C "$S" -cf "$OUT"/qnx-snd.tar bin lib dll vsnd
rm -rf "$S" "$B"

echo "==> QNX System Launch and Monitor from your SDP (slm, slmctl, libexpat, libqh) -> slm-pkg.tar"
S=$(mktemp -d); mkdir -p "$S"/lib
cp "$T"/usr/sbin/slm "$T"/bin/slmctl "$S"/
cp -L "$T"/usr/lib/libexpat.so.2 "$T"/lib/libqh.so.1 "$S"/lib/
tar -C "$S" -cf "$OUT"/slm-pkg.tar .
rm -rf "$S"

echo "==> codelab programs: tone, loopback, toned, guard, proc, hog"
for p in tone loopback toned guard; do
    qcc -Vgcc_ntox86_64 -Wall -Wextra -Werror -o "$OUT/$p" "$SRC/$p.c" -lasound -lm
done
qcc -Vgcc_ntox86_64 -Wall -Wextra -Werror -o "$OUT/proc" "$SRC/proc.c"
qcc -Vgcc_ntox86_64 -O2 -Wall -Wextra -Werror -o "$OUT/hog" "$REPO/target/src/hog.c"

echo "==> target scripts (line endings made Unix, in case the repo was checked out on Windows)"
for f in "$REPO"/target/snd-start.sh "$REPO"/target/io-snd-run.sh "$REPO"/target/hog.sh \
         "$SRC"/loopback-run.sh "$SRC"/slm-audio.xml; do
    sed 's/\r$//' "$f" > "$OUT/$(basename "$f")"
done
chmod 755 "$OUT"/*.sh "$OUT"/tone "$OUT"/loopback "$OUT"/toned "$OUT"/guard "$OUT"/proc "$OUT"/hog
ls -l "$OUT"
