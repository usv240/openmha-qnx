#!/bin/sh
# Starts openMHA in the background on the QNX VM with config $1, TCP control on port 33337 (no control
# token: this is the measurement set-up that host/measure.py and host/mhactl.py drive over the network).
# It first stops the SLM-supervised hearing chain (hearing-up.sh), which would otherwise restart its own
# openMHA and fight this one for the sound device. hearing-guard is stopped too: these configurations
# (live-sine.cfg) open the device themselves through MHAIOalsa, to measure openMHA's own scheduling.
# Stopping SLM stops io-snd too (io-snd-run.sh stops it on SIGTERM), so io-snd is started again here with
# the same settings (run.conf, written by hearing-up.sh). hearing-up.sh restores the chain.
. /data/openmha/env.sh
export LD_LIBRARY_PATH=/data/snd/lib:/data/snd/dll:$LD_LIBRARY_PATH
[ "$(uname -p)" = aarch64le ] && export VSND_MMIO=0x0a000000:48:32   # QEMU virt: no PCI, see io-snd-run.sh
slay -f slm mha-resmgr mha hearing-guard 2>/dev/null; sleep 1
if [ ! -e /dev/snd/pcmC0D1c ]; then
    /data/snd/bin/io-snd -c /data/snd/vsnd/run.conf </dev/null >/tmp/io-snd-bg.log 2>&1
    waitfor /dev/snd/pcmC0D1c 10 >/dev/null 2>&1 || { echo "mha-bg: io-snd did not start"; exit 1; }
fi
sed -i 's/\r$//' "$1"
nohup mha --interface=0.0.0.0 --port=33337 "?read:$1" cmd=start > /tmp/mha-bg.log 2>&1 &
sleep 3; pidin -p mha | tail -n +2 | head -3
