#!/bin/sh
# hearing-up.sh: start the hearing-aid chain under QNX System Launch and Monitor (SLM).
#   io-snd (virtio sound, software mixer off) -> openMHA (hearing-live.cfg) -> mha-resmgr (/dev/mha)
# SLM starts them in dependency order and restarts any that is killed (see slm-hearing.xml).
# Stop everything with: slay slm io-snd mha mha-resmgr
S=/data/snd
slay -f slm mha-resmgr mha io-snd 2>/dev/null; sleep 1

# First boot of a fresh image: unpack openMHA (mha, libopenmha, plugins).
[ -x /data/openmha/bin/mha ] || (cd /data && tar xf /data/openmha-qnx.tar)

# Sound stack staging (same as snd-start.sh, without starting io-snd).
mkdir -p $S && cd $S && tar xf /data/qnx-snd.tar && cp vsnd/sndrv-ctrl-virtio_snd.so dll/ && ln -sf /proc/boot/libpci.so.3.0 lib/libpci.so
sed -e "s/^sw_mixer_ms=.*/sw_mixer_ms=16/" -e "s/^disable_sw_mixer=.*/disable_sw_mixer=1/" \
    $S/vsnd/io_snd_virtio.conf > $S/vsnd/run.conf
sed -i 's/\r$//' /data/hearing-live.cfg /data/slm-hearing.xml /data/io-snd-run.sh /data/openmha-run.sh \
    /data/mha-resmgr-run.sh /data/mha-rules.args

# Control token: openMHA answers only TCP connections whose first line is this token (openMHA patch
# 0007, --token-file). Readable by root only, and mha-resmgr is the one client that reads it, so
# processes of other users reach openMHA only through /dev/mha and its rules. New on every start.
R=/data/var/run/hearing
mkdir -p $R && chmod 700 $R
(umask 077; openssl rand -hex 16 2>/dev/null > $R/control.token || od -An -tx1 -N16 /dev/urandom | tr -d ' \n' > $R/control.token)

# SLM itself and the two libraries it needs that the image lacks. -R 10/min: up to 10 restarts
# per component per minute (default 2/min) before SLM gives up on a crash-looping component.
mkdir -p /data/slm && cd /data/slm && tar xf /data/slm-pkg.tar
export LD_LIBRARY_PATH=/data/slm/lib:$LD_LIBRARY_PATH
/data/slm/slm -V -v -R 10/min /data/slm-hearing.xml </dev/null >/tmp/slm.log 2>&1 &
if waitfor /dev/mha 40 2>/dev/null; then
    echo "hearing chain up: $(ls /dev/snd | tr '\n' ' ')/dev/mha"
else
    echo "hearing chain did not come up; see /tmp/slm.log /tmp/io-snd.log /tmp/mha.log /tmp/mha-resmgr.log"
    exit 1
fi
