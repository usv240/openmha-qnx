#!/bin/sh
# io-snd-run.sh: run io-snd as an SLM component.
# io-snd always daemonizes (it returns at once and keeps running in the background), so SLM cannot watch
# it directly. This wrapper stays in the foreground for SLM: it starts io-snd, waits for the capture
# device, then lives as long as the device does. When io-snd dies, its /dev/snd paths go away, the
# wrapper exits 1 and SLM restarts it (and, through the session dependency, openMHA).
# When SLM stops this component (SIGTERM), the wrapper stops io-snd too.
DEV=/dev/snd/pcmC0D1c
export LD_LIBRARY_PATH=/data/snd/lib:/data/snd/dll:$LD_LIBRARY_PATH
# QEMU's ARM virt board has no PCI for QNX: the driver searches its 32 virtio-mmio slots instead
# (0x0a000000, 0x200 apart, interrupts 48-79).
[ "$(uname -p)" = aarch64le ] && export VSND_MMIO=0x0a000000:48:32
trap 'slay -f io-snd 2>/dev/null; exit 0' TERM INT
slay -f io-snd 2>/dev/null
/data/since-boot "io-snd starting" >> /tmp/hearing-boot-steps.log 2>/dev/null
/data/snd/bin/io-snd -c /data/snd/vsnd/run.conf || exit 1
waitfor $DEV 10 >/dev/null 2>&1 || { echo "io-snd-run: $DEV did not appear"; slay -f io-snd; exit 1; }
/data/since-boot "io-snd: capture device up" >> /tmp/hearing-boot-steps.log 2>/dev/null
echo "io-snd-run: io-snd up ($(ls /dev/snd | tr '\n' ' '))"
while [ -e $DEV ]; do
    sleep 0.2
done
echo "io-snd-run: $DEV is gone, io-snd has died"
exit 1
