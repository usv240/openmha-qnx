#!/bin/sh
# hearing-up.sh: start the hearing-aid chain under QNX System Launch and Monitor (SLM).
#   io-snd (virtio sound, software mixer off) -> openMHA (hearing-live.cfg) -> mha-resmgr (/dev/mha)
# SLM starts them in dependency order and restarts any that is killed (see slm-hearing.xml).
# Stop everything with: slay slm io-snd hearing-guard mha mha-resmgr
S=/data/snd
slay -f slm mha-resmgr mha hearing-guard io-snd 2>/dev/null; sleep 1

# First boot of a fresh image: unpack openMHA (mha, libopenmha, plugins).
[ -x /data/openmha/bin/mha ] || (cd /data && tar xf /data/openmha-qnx.tar)
# openMHA B, the hot standby, is the same binary under its own name, so tools can tell the two apart.
ln -f /data/openmha/bin/mha /data/openmha/bin/mha-b 2>/dev/null || cp /data/openmha/bin/mha /data/openmha/bin/mha-b

# Sound stack staging (same as snd-start.sh, without starting io-snd).
mkdir -p $S && cd $S && tar xf /data/qnx-snd.tar && cp vsnd/sndrv-ctrl-virtio_snd.so dll/ && ln -sf /proc/boot/libpci.so.3.0 lib/libpci.so
sed -e "s/^sw_mixer_ms=.*/sw_mixer_ms=16/" -e "s/^disable_sw_mixer=.*/disable_sw_mixer=1/" \
    $S/vsnd/io_snd_virtio.conf | awk '{ print } /^.global.$/ { print "intr_thread_prio=60"; print "data_thread_prio=56" }' \
    > $S/vsnd/run.conf
# Priorities: the sound path runs above all other work, so no application load can stop the sound:
#   io-snd interrupt thread 60, io-snd and driver data threads 56 and 55 (driver patch 0002 honours these;
#   io-snd refuses a data priority just below the interrupt priority, so 60 and 56),
#   hearing-guard 53 (guard-run.sh), openMHA's audio thread 50 (hearing-live.cfg), everything else below.
sed -i 's/\r$//' /data/hearing-live.cfg /data/slm-hearing.xml /data/io-snd-run.sh /data/openmha-run.sh \
    /data/mha-resmgr-run.sh /data/guard-run.sh /data/mha-rules.args

# Control token: openMHA answers only TCP connections whose first line is this token (openMHA patch
# 0007, --token-file). Readable by root only, and mha-resmgr is the one client that reads it, so
# processes of other users reach openMHA only through /dev/mha and its rules. New on every start.
R=/data/var/run/hearing
# openMHA runs as its own user, 1500 (openmha-run.sh), so the token belongs to that user: root and
# openMHA can read it, no one else.
# openMHA's user owned the directory last time, so it starts afresh: root never writes through a symbolic
# link that user may have left in it (rm -rf does not follow links).
rm -rf $R && mkdir -p $R && chmod 700 $R
(umask 077; openssl rand -hex 16 2>/dev/null > $R/control.token || od -An -tx1 -N16 /dev/urandom | tr -d ' \n' > $R/control.token)
chown 1500:1500 $R $R/control.token && chmod 400 $R/control.token
rm -f /tmp/hear-in-* /tmp/hear-out-*   # recordings of an earlier run may belong to another user
rm -f /dev/shmem/hearing-input        # made by the guard (its user) at its start; no one else may own it
# The wearer's kept settings belong to mha-resmgr's user, 1502 (it drops root once /dev/mha exists).
# That user may have left symbolic links in it: they are removed, and chown -h never follows one, so root
# cannot be made to give that user a file outside the directory.
mkdir -p /data/var/hearing
find /data/var/hearing -type l -exec rm -f {} \;
[ -f /data/hearing-user.state ] && [ ! -f /data/var/hearing/user.state ] && mv /data/hearing-user.state /data/var/hearing/user.state
chown -Rh 1502:1502 /data/var/hearing && chmod 755 /data/var/hearing

# SLM itself and the two libraries it needs that the image lacks. -R 10/min: up to 10 restarts
# per component per minute (default 2/min) before SLM gives up on a crash-looping component.
mkdir -p /data/slm && cd /data/slm && tar xf /data/slm-pkg.tar
export LD_LIBRARY_PATH=/data/slm/lib:$LD_LIBRARY_PATH
# With a security policy in the image, SLM itself runs as slm_t (and starts each service as its own type).
T=; { [ -e /proc/boot/secpol.bin ] || [ -e /dev/secpolgenerate ]; } && T="-T slm_t"
on $T /data/slm/slm -V -v -R 10/min /data/slm-hearing.xml </dev/null >/tmp/slm.log 2>&1 &
if waitfor /dev/mha 40 2>/dev/null; then
    echo "hearing chain up: $(ls /dev/snd | tr '\n' ' ')/dev/mha"
else
    echo "hearing chain did not come up; see /tmp/slm.log /tmp/io-snd.log /tmp/mha.log /tmp/mha-resmgr.log"
    exit 1
fi
