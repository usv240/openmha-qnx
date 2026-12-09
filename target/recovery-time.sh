#!/bin/sh
# recovery-time.sh: seconds from killing a component until openMHA processes audio again (SLM restarts it).
# Usage: sh recovery-time.sh [rounds]. Needs the chain from hearing-up.sh. 1 s resolution.
# "audio back" = the playback byte counter grows between two reads 1 s apart.
# Audio flow is read from the virtio driver's playback counter, independent of /dev/mha and openMHA.
export LD_LIBRARY_PATH=/data/snd/lib:/data/snd/dll:$LD_LIBRARY_PATH
blocks() { /data/snd/vsnd/vsnd-info 2>/dev/null | sed -n 's/.*bytes_submitted=\([0-9]*\).*/\1/p'; }
measure() { # $1 = label, $2 = signal, $3 = process
    waitfor /dev/mha 20 >/dev/null 2>&1; sleep 3
    t0=$(date +%s); slay -s $2 $3 >/dev/null; sleep 1; last=""
    while :; do
        now=$(date +%s); [ $((now - t0)) -gt 60 ] && { echo "$1: no audio after 60 s"; return; }
        b=$(blocks)
        if [ -n "$b" ] && [ -n "$last" ] && [ "$b" -gt "$last" ] && [ "$b" -gt 5 ]; then
            echo "$1: audio back after $((now - t0)) s"; return
        fi
        [ -n "$b" ] && last=$b; sleep 1
    done
}
# Killing mha-resmgr must not touch audio: check the counter keeps growing during its restart.
waitfor /dev/mha 20 >/dev/null 2>&1; sleep 2
a=$(blocks); slay -s KILL mha-resmgr >/dev/null; sleep 1; b=$(blocks); sleep 1; c=$(blocks)
[ "$b" -gt "$a" ] && [ "$c" -gt "$b" ] && echo "kill -9 mha-resmgr: audio did not stop ($a -> $b -> $c bytes)" || echo "kill -9 mha-resmgr: audio stopped ($a $b $c)"
for r in $(seq 1 ${1:-3}); do
    measure "kill -9 openMHA" KILL mha
    measure "SIGABRT io-snd (crash)" ABRT io-snd
done
