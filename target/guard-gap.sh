#!/bin/sh
# guard-gap.sh [runs]: the sound lost when the guard is killed, measured with nothing watching.
# recovery-time.sh times every recovery with a 100 ms poll (pidin, the status file, the sound driver's
# counter) running through it. On QEMU's emulated CPUs that poll competes with the guard's own restart
# and lengthens the gap it is timing. Here the shell only reads the driver's byte counter before the
# kill and 4 s after it, and sleeps in between; the difference from 4 s of audio is the gap.
#   sh /data/guard-gap.sh 10
export LD_LIBRARY_PATH=/data/snd/lib:/data/snd/dll:$LD_LIBRARY_PATH
played() { /data/snd/vsnd/vsnd-info 2>/dev/null | sed -n 's/.*bytes_submitted=\([0-9]*\).*/\1/p'; }
gs() { sed -n "s/^$1 //p" /tmp/hearing-guard.status 2>/dev/null; }
now() { date +%s.%N; }
RATE=192000 # bytes per second: 48 kHz, 2 channels, 16 bit
stamp() { a=$(now); b=$(played); c=$(now); echo "$a $c $b" | awk '{printf "%.4f %s", ($1 + $2) / 2, $3}'; }
missing() { echo "$1 $2" | awk -v r=$RATE '{printf "%.0f", (($3 - $1) * r - ($4 - $2)) / r * 1000}'; }
both() { i=0; while [ "$(gs openmha_connected)" != 2 ] && [ $i -lt 150 ]; do sleep 0.1; i=$((i+1)); done; }

waitfor /dev/mha 30 >/dev/null 2>&1
both; sleep 4
for i in 1 2 3; do s0=$(stamp); sleep 4; s1=$(stamp); echo "no fault, 4 s: missing $(missing "$s0" "$s1") ms"; done
for r in $(seq 1 ${1:-5}); do
    both; sleep 4
    s0=$(stamp); slay -s KILL hearing-guard >/dev/null; sleep 4; s1=$(stamp)
    echo "kill -9 hearing-guard, unwatched: missing $(missing "$s0" "$s1") ms; openMHAs connected again: $(gs openmha_connected)"
done
