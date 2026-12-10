#!/usr/bin/env bash
# Build the virtio sound driver for io-snd (qnx-virtio-snd + patches) and stage the QNX sound stack and
# QNX System Launch and Monitor from the SDP, as $OUT/qnx-snd.tar and $OUT/slm-pkg.tar.
# The SDP binaries are not in this repository: they are copied from your own QNX SDP 8.0 install.
set -euo pipefail
source "$(dirname "$0")/env.sh"
T=$QNX_TARGET/$ARCH

step "virtio sound driver (sndrv-ctrl-virtio_snd.so, vsnd-info)"
V="$WORK/src/qnx-virtio-snd"; mkdir -p "$V/build/$ARCH"
cc=(qcc -Vgcc_nto$ARCH -std=gnu11 -Wall -Wextra -Werror -I"$V/src/core" -I"$V/src/qnx")
"${cc[@]}" -fPIC -shared "$V"/src/core/*.c "$V"/src/qnx/*.c -lhypS -lpci -o "$V/build/$ARCH/sndrv-ctrl-virtio_snd.so"
"${cc[@]}" "$V/tools/vsnd-info.c" -o "$V/build/$ARCH/vsnd-info"

step "sound stack (io-snd, libasound, software mixer, tools)"
S=$(mktemp -d); mkdir -p $S/bin $S/lib $S/dll $S/vsnd
cp $T/sbin/io-snd $T/usr/bin/{aplay,arecord,snd_info} $S/bin/
cp $T/lib/libasound.so.5 $S/lib/
cp $T/lib/dll/{snd-swmix.so,snd-splitter.so,snd-restore.so} $S/dll/
cp "$V/build/$ARCH/sndrv-ctrl-virtio_snd.so" "$V/build/$ARCH/vsnd-info" "$V/conf/io_snd_virtio.conf" $S/vsnd/
tar -C $S -cf "$OUT/qnx-snd.tar" bin lib dll vsnd; rm -rf $S

step "QNX System Launch and Monitor (slm, slmctl + libexpat, libqh)"
S=$(mktemp -d); mkdir -p $S/lib
cp $T/usr/sbin/slm $T/bin/slmctl $S/
cp -L $T/usr/lib/libexpat.so.2 $T/lib/libqh.so.1 $S/lib/
tar -C $S -cf "$OUT/slm-pkg.tar" .; rm -rf $S

step "hog (CPU load generator for target/hog.sh)"
qcc -Vgcc_nto$ARCH -O2 -Wall -Wextra -Werror -o "$OUT/hog" "$REPO/target/src/hog.c"
qcc -Vgcc_nto$ARCH -O2 -Wall -Wextra -Werror -o "$OUT/since-boot" "$REPO/target/src/since-boot.c"

step "mhatalk (minimal openMHA control client for the tests)"
qcc -Vgcc_nto$ARCH -std=gnu11 -O2 -Wall -Wextra -Werror -o "$OUT/mhatalk" "$REPO/target/src/mhatalk.c" -lsocket

step "mha-resmgr (/dev/mha)"
qcc -Vgcc_nto$ARCH -std=gnu11 -O2 -Wall -Wextra -Werror -o "$OUT/mha-resmgr" "$REPO/mha-resmgr/mha-resmgr.c" "$REPO/mha-resmgr/policy.c" -lsocket -lslog2

step "hearing-guard (owns the sound device; openMHA reaches it by message passing), hearing-alert, guard-probe and priv-probe"
qcc -Vgcc_nto$ARCH -std=gnu11 -O2 -Wall -Wextra -Werror -I"$REPO/codelab/src" \
    -o "$OUT/hearing-guard" "$REPO/guard/hearing-guard.c" -lasound -lm -lslog2
qcc -Vgcc_nto$ARCH -std=gnu11 -O2 -Wall -Wextra -Werror -o "$OUT/hearing-alert" "$REPO/guard/hearing-alert.c"
qcc -Vgcc_nto$ARCH -std=gnu11 -O2 -Wall -Wextra -Werror -o "$OUT/guard-probe" "$REPO/guard/guard-probe.c"
qcc -Vgcc_nto$ARCH -std=gnu11 -O2 -Wall -Wextra -Werror -o "$OUT/priv-probe" "$REPO/guard/priv-probe.c"
qcc -Vgcc_nto$ARCH -std=gnu11 -O2 -Wall -Wextra -Werror -o "$OUT/speech-lift" "$REPO/guard/speech-lift.c" -lm # a second supplier's processing, on guard_client.h

step "hearing-scene (scene classifier: reads the guard's input from shared memory, writes programs to /dev/mha)"
qcc -Vgcc_nto$ARCH -std=gnu11 -O2 -Wall -Wextra -Werror -o "$OUT/hearing-scene" "$REPO/scene/hearing-scene.c" -lm

step "hearing-panel (the wearer's and the lab's web page on port 8080; a client of /dev/mha like any other)"
qcc -Vgcc_nto$ARCH -std=gnu11 -O2 -Wall -Wextra -Werror -o "$OUT/hearing-panel" "$REPO/panel/hearing-panel.c" -lsocket
ls -la "$OUT"
