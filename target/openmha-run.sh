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
. /data/openmha/env.sh
export LD_LIBRARY_PATH=/data/openmha/lib:/data/snd/lib:/data/snd/dll:$LD_LIBRARY_PATH
/data/mha-resmgr $(cat /data/mha-rules.args) -C /data/var/hearing/user.state > /tmp/hearing-kept.cfg
exec on -u 1500:1500 /data/openmha/bin/mha --interface=127.0.0.1 --port=33337 --token-file=/data/var/run/hearing/control.token \
    "?read:/data/hearing-live.cfg" "?read:/tmp/hearing-kept.cfg" cmd=start
