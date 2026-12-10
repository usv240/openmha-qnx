#!/bin/sh
# guard-run.sh: SLM component for hearing-guard, which owns the sound device (see guard/hearing-guard.c).
# The ceiling here (-c) is the same 0.2 full scale as openMHA's output stage, enforced again in a
# process openMHA cannot configure. Only openMHA's user (1500, see openmha-run.sh) may feed it: any other
# process, root's included, is refused. -g is the most the fallback may gain (0 dB here); within it the
# guard plays the fallback at the gain the wearer was getting from openMHA just before (guard_dsp.h).
# Test runs put GUARD_TEST="-t tone:-20 -r /tmp/guard-levels.txt" in /tmp/guard-test.env: a test signal in
# place of the microphone, and the level of every block played (see recovery-time.sh -t).
# -k -20:3: the fallback is compressed above -20 dB peak, ratio 3, so a fault does not also take away the
# protection from loud sounds (openMHA's compression is not running then).
# -U 1501: the guard drops root at once and runs as its own user, keeping only two locked abilities:
# reading openMHA's thread state from /proc and sending it SIGKILL (no other signal). Its files must be
# that user's, also when an earlier guard (or a test) left them behind as root.
# /tmp is writable by every user, and this script runs as root: the test file is read only if root wrote
# it and no one else may change it (a regular file, owned by root, not writable by group or others), and
# chown -h changes a symbolic link someone left in place of a guard file, never the file it points to.
export LD_LIBRARY_PATH=/data/snd/lib:/data/snd/dll:$LD_LIBRARY_PATH
E=/tmp/guard-test.env
if [ -f $E ] && [ ! -L $E ] && [ "$(ls -ln $E | awk '{print $3 substr($1, 6, 1) substr($1, 9, 1)}')" = "0--" ]; then
    . $E
fi
# Every process this script starts delays the guard's first block after a crash (each spawn costs
# 20-30 ms on QEMU): one chown for all the files, and the boot-log stamp in the background.
own=""
for f in /tmp/hearing-guard.status /tmp/hearing-guard.status.tmp /tmp/hearing-guard.log /tmp/guard-levels.txt /tmp/guard-out.bin; do
    { [ -e $f ] || [ -L $f ]; } && own="$own $f"
done
[ -n "$own" ] && chown -h 1501:1501 $own
/data/since-boot "hearing-guard starting" >> /tmp/hearing-boot-steps.log 2>/dev/null &
exec /data/hearing-guard -c 0.2 -g 0 -k -20:3 -d 14 -w 500 -u 1500 -a 1505 -U 1501 -p 53 \
    -s /tmp/hearing-guard.status -l /tmp/hearing-guard.log $GUARD_TEST
