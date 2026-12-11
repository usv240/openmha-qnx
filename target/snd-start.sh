#!/bin/sh
# Starts io-snd with the virtio sound driver from /data/snd (staged, not in the boot image).
# Usage: snd-start.sh [mixer period in ms, default 16] [mix|nomix, default nomix]
# nomix opens the virtio PCM directly (no io-snd software mixer): one client,
# lowest latency, and no swmix drain path on client xruns.
S=/data/snd
# scp from Windows (over \\wsl$) drops the execute bit: put it back on the codelab's programs.
for f in tone loopback toned guard proc hog; do [ -f /data/$f ] && chmod 755 /data/$f; done
slay -f mha 2>/dev/null; slay -f io-snd 2>/dev/null; sleep 1
mkdir -p $S && cd $S && tar xf /data/qnx-snd.tar && cp vsnd/sndrv-ctrl-virtio_snd.so dll/ && ln -sf /proc/boot/libpci.so.3.0 lib/libpci.so
export LD_LIBRARY_PATH=$S/lib:$S/dll:$LD_LIBRARY_PATH PATH=$S/bin:$S/vsnd:$PATH
[ "$(uname -p)" = aarch64le ] && export VSND_MMIO=0x0a000000:48:32   # QEMU virt: no PCI, see io-snd-run.sh
[ "${2:-nomix}" = nomix ] && D=1 || D=0
sed -e "s/^sw_mixer_ms=.*/sw_mixer_ms=${1:-16}/" -e "s/^disable_sw_mixer=.*/disable_sw_mixer=$D/" \
    $S/vsnd/io_snd_virtio.conf > $S/vsnd/run.conf
io-snd -c $S/vsnd/run.conf </dev/null >/data/snd/io-snd.log 2>&1 &
for i in 1 2 3 4 5 6 7 8 9 10; do [ -e /dev/snd/pcmC0D0p ] && break; sleep 1; done
ls /dev/snd | tr '\n' ' '; echo
