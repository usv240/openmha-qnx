#!/bin/sh
# openmha-run.sh: SLM component for openMHA. Sets the environment, then exec's mha so SLM watches the
# mha process itself. The control port listens on 127.0.0.1 only and answers only connections that
# send the control token first (hearing-up.sh creates it, root-only): settings arrive through /dev/mha.
#
# The wearer's kept settings (volume, program) are loaded before cmd=start, after passing the same rules
# as /dev/mha (mha-resmgr -C, rules in /data/mha-rules.args). So after a crash the sound comes back at
# the wearer's settings, never at the configuration's defaults.
#
# openMHA runs as its own user ID, 1500, not root: it needs no device and no privilege (hearing-guard owns
# the sound device), its SCHED_FIFO 50 is within what QNX allows any user, and hearing-guard serves only
# this user. `on -u` exec's mha, so SLM still watches the mha process itself.
#
# Hot standby: SLM runs this twice, `openmha-run.sh` (openMHA A: process `mha`, control port 33337) and
# `openmha-run.sh b` (openMHA B: process `mha-b`, a hard link to the same binary, port 33338). Both connect
# to hearing-guard and process every block; the guard plays one and keeps the other ready, so a crash or
# hang of either one costs no processing. mha-resmgr applies every setting to both.
case $1 in
b) BIN=/data/openmha/bin/mha-b; PORT=33338; KEPT=/tmp/hearing-kept-b.cfg ;;
*) BIN=/data/openmha/bin/mha; PORT=33337; KEPT=/tmp/hearing-kept.cfg ;;
esac
. /data/openmha/env.sh
export LD_LIBRARY_PATH=/data/openmha/lib:/data/snd/lib:/data/snd/dll:$LD_LIBRARY_PATH
/data/mha-resmgr $(cat /data/mha-rules.args) -C /data/var/hearing/user.state > $KEPT
exec on -u 1500:1500 $BIN --interface=127.0.0.1 --port=$PORT --token-file=/data/var/run/hearing/control.token \
    "?read:/data/hearing-live.cfg" "?read:$KEPT" cmd=start
