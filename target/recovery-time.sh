#!/bin/sh
# recovery-time.sh: how long the sound stops when a component of the hearing chain dies, and where that
# time goes. Usage: sh recovery-time.sh [rounds]. Needs the chain from hearing-up.sh.
# For each kill, times (seconds after the kill; one poll takes ~0.3 s under QEMU, so that is the resolution):
#   proc   the killed component is running again (new pid, started by SLM)
#   mha    a new openMHA process exists
#   audio  the virtio driver's playback byte counter grows again (read from the driver, so it does not
#          depend on /dev/mha or on openMHA answering)
#   dev    /dev/mha is back (mha-resmgr has replayed the wearer's settings)
export LD_LIBRARY_PATH=/data/snd/lib:/data/snd/dll:$LD_LIBRARY_PATH
played() { /data/snd/vsnd/vsnd-info 2>/dev/null | sed -n 's/.*bytes_submitted=\([0-9]*\).*/\1/p'; }
pid() { pidin -p "$1" -F '%a' 2>/dev/null | tail -n +2 | head -1 | tr -d ' '; }
now() { date +%s.%N; }
since() { echo "$1 $(now)" | awk '{printf "%.1f", $2 - $1}'; }

measure() { # $1 = label, $2 = signal, $3 = process name
    waitfor /dev/mha 30 >/dev/null 2>&1; sleep 4
    p0=$(pid $3); m0=$(pid mha); last=$(played)
    t0=$(now); slay -s $2 $3 >/dev/null
    tp=""; tm=""; ta=""; td=""; gone=""
    while :; do
        el=$(since $t0)
        [ "${el%.*}" -ge 60 ] && { echo "$1: not recovered after 60 s (proc ${tp:--} mha ${tm:--} audio ${ta:--} dev ${td:--})"; return; }
        p=$(pid $3); m=$(pid mha); b=$(played)
        [ -z "$tp" ] && [ -n "$p" ] && [ "$p" != "$p0" ] && tp=$el
        [ -z "$tm" ] && [ -n "$m" ] && [ "$m" != "$m0" ] && tm=$el
        [ -e /dev/mha ] || gone=1
        [ -z "$td" ] && [ -n "$gone" ] && [ -e /dev/mha ] && td=$el
        # audio back: counter grows after the new openMHA exists (or after the io-snd restart)
        [ -z "$ta" ] && [ -n "$tm" ] && [ -n "$b" ] && [ -n "$last" ] && [ "$b" -gt "$last" ] && ta=$el
        [ -n "$b" ] && last=$b
        [ -n "$ta" ] && [ -n "$td" ] && break
        sleep 0.1
    done
    echo "$1: $3 running again ${tp}s, openMHA ${tm}s, audio ${ta}s, /dev/mha ${td}s"
}

# Killing mha-resmgr must not touch audio: the counter keeps growing during its restart.
waitfor /dev/mha 30 >/dev/null 2>&1; sleep 2
a=$(played); slay -s KILL mha-resmgr >/dev/null; sleep 1; b=$(played); sleep 1; c=$(played)
[ "$b" -gt "$a" ] && [ "$c" -gt "$b" ] && echo "kill -9 mha-resmgr: audio did not stop ($a -> $b -> $c bytes)" \
    || echo "kill -9 mha-resmgr: audio stopped ($a $b $c)"
for r in $(seq 1 ${1:-3}); do
    measure "kill -9 openMHA" KILL mha
    measure "SIGABRT io-snd" ABRT io-snd
done
