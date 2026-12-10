#!/bin/sh
# hearing-up.sh: start the hearing-aid chain under QNX System Launch and Monitor (SLM).
#   io-snd (virtio sound, software mixer off) -> openMHA (hearing-live.cfg) -> mha-resmgr (/dev/mha)
# SLM starts them in dependency order and restarts any that is killed (see slm-hearing.xml).
# Stop everything with: slay slm io-snd hearing-guard mha mha-resmgr
S=/data/snd
# The boot timeline, in seconds since the kernel started (/tmp/hearing-boot.log).
stamp() { /data/since-boot "$@" 2>/dev/null || echo "$*"; }
stamp "hearing-up.sh started"
rm -f /tmp/hearing-boot-steps.log   # SLM's components add their start times to it
# A restart stops the running chain first; at boot there is none, so the boot does not wait for it.
pidin -F '%N' 2>/dev/null | awk '{ print $1 }' | grep -qE '^(slm|mha-resmgr|mha|mha-b|hearing-guard|io-snd)$' && { slay -f slm mha-resmgr mha mha-b hearing-guard io-snd 2>/dev/null; sleep 1; }

# First boot of a fresh image: unpack openMHA (mha, libopenmha, plugins).
[ -x /data/openmha/bin/mha ] || (cd /data && tar xf /data/openmha-qnx.tar)
# openMHA B, the hot standby, is the same binary under its own name, so tools can tell the two apart.
ln -f /data/openmha/bin/mha /data/openmha/bin/mha-b 2>/dev/null || cp /data/openmha/bin/mha /data/openmha/bin/mha-b

# A tar is unpacked again only when it changed (its size and time, kept next to what it unpacked), so
# an ordinary boot does not spend its time unpacking what is already there.
umask 022   # also when run by hand: no file of the chain is writable by other users (early-hearing.sh)
unpacked() { [ "$(cat "$2/.from" 2>/dev/null)" = "$(ls -ln "$1")" ]; }
mark() { ls -ln "$1" > "$2/.from"; }
# Sound stack staging (same as snd-start.sh, without starting io-snd).
mkdir -p $S && cd $S
unpacked /data/qnx-snd.tar $S || { tar xf /data/qnx-snd.tar && cp vsnd/sndrv-ctrl-virtio_snd.so dll/ && ln -sf /proc/boot/libpci.so.3.0 lib/libpci.so && mark /data/qnx-snd.tar $S; }
sed -e "s/^sw_mixer_ms=.*/sw_mixer_ms=16/" -e "s/^disable_sw_mixer=.*/disable_sw_mixer=1/" \
    $S/vsnd/io_snd_virtio.conf | awk '{ print } /^.global.$/ { print "intr_thread_prio=60"; print "data_thread_prio=56" }' \
    > $S/vsnd/run.conf
# Priorities: the sound path runs above all other work, so no application load can stop the sound:
#   io-snd interrupt thread 60, io-snd and driver data threads 56 and 55 (driver patch 0002 honours these;
#   io-snd refuses a data priority just below the interrupt priority, so 60 and 56),
#   hearing-guard 53 (guard-run.sh), openMHA's audio thread 50 (hearing-live.cfg), everything else below.
sed -i 's/\r$//' /data/hearing-live.cfg /data/slm-hearing.xml /data/io-snd-run.sh /data/openmha-run.sh \
    /data/mha-resmgr-run.sh /data/guard-run.sh /data/mha-rules.args

stamp "sound stack and openMHA staged"
# Control token: openMHA answers only TCP connections whose first line is this token (openMHA patch
# 0007, --token-file). Readable by root only, and mha-resmgr is the one client that reads it, so
# processes of other users reach openMHA only through /dev/mha and its rules. New on every start.
R=/data/var/run/hearing
# openMHA runs as its own user, 1500 (openmha-run.sh), so the token belongs to that user: root and
# openMHA can read it, no one else.
# openMHA's user owned the directory last time, so it starts afresh: root never writes through a symbolic
# link that user may have left in it (rm -rf does not follow links).
rm -rf $R && mkdir -p $R && chmod 700 $R
# 16 bytes from the kernel's random source, as hex (od, not openssl: spawning openssl cost 0.4 s of the boot).
(umask 077; { od -An -tx1 -N16 /dev/urandom | tr -d ' \n'; echo; } > $R/control.token)
chown 1500:1500 $R $R/control.token && chmod 400 $R/control.token
# The wearer's settings as checked for each openMHA's start (openmha-run.sh): root's, readable by all.
rm -rf /data/var/run/hearing-kept && mkdir -p /data/var/run/hearing-kept && chmod 755 /data/var/run/hearing-kept
stamp "control token made"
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
mkdir -p /data/slm && cd /data/slm && { unpacked /data/slm-pkg.tar /data/slm || { tar xf /data/slm-pkg.tar && mark /data/slm-pkg.tar /data/slm; }; }
export LD_LIBRARY_PATH=/data/slm/lib:$LD_LIBRARY_PATH
# With a security policy in the image, SLM itself runs as slm_t (and starts each service as its own type).
T=; { [ -e /proc/boot/secpol.bin ] || [ -e /dev/secpolgenerate ]; } && T="-T slm_t"
stamp "set up (unpacking only what changed, the control token, permissions); starting SLM"
on $T /data/slm/slm -V -v -R 10/min /data/slm-hearing.xml </dev/null >/tmp/slm.log 2>&1 &
if waitfor /dev/mha 40 2>/dev/null; then
    stamp "/dev/mha registered"
    echo "hearing chain up: $(ls /dev/snd | tr '\n' ' ')/dev/mha"
    # The guard records when it played its first block, and its first block of openMHA's output.
    i=0; while ! grep -q "^first_processed_s [1-9]" /tmp/hearing-guard.status 2>/dev/null && [ $i -lt 100 ]; do sleep 0.1; i=$((i+1)); done
    sed -n 's/^first_block_s \(.*\)/\1 s: the guard played its first block (sound)/p; s/^first_processed_s \(.*\)/\1 s: first block of openMHA'"'"'s output played (processed sound)/p' /tmp/hearing-guard.status
    echo "each component's start, as SLM ran it:"; sort -n /tmp/hearing-boot-steps.log 2>/dev/null
else
    echo "hearing chain did not come up; see /tmp/slm.log /tmp/io-snd.log /tmp/mha.log /tmp/mha-resmgr.log"
    exit 1
fi
