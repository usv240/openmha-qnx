#!/bin/sh
# guard-run.sh: SLM component for hearing-guard, which owns the sound device (see guard/hearing-guard.c).
# The ceiling here (-c) is the same 0.2 full scale as openMHA's output stage, enforced again in a
# process openMHA cannot configure. Only openMHA's user (1500, see openmha-run.sh) may feed it: any other
# process, root's included, is refused. -g is the fallback gain, a fitting value (0 dB here).
# Test runs put GUARD_TEST="-t tone:-20 -r /tmp/guard-levels.txt" in /tmp/guard-test.env: a test signal in
# place of the microphone, and the level of every block played (see recovery-time.sh -t).
export LD_LIBRARY_PATH=/data/snd/lib:/data/snd/dll:$LD_LIBRARY_PATH
[ -f /tmp/guard-test.env ] && . /tmp/guard-test.env
exec /data/hearing-guard -c 0.2 -g 0 -d 14 -w 500 -u 1500 -p 53 \
    -s /tmp/hearing-guard.status -l /tmp/hearing-guard.log $GUARD_TEST
