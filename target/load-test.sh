#!/bin/sh
# load-test.sh: what the wearer hears while other software loads the CPUs.
# Usage: sh load-test.sh [seconds, default 10] [hog priorities, default "20 51"]. Needs the chain from
# hearing-up.sh. For each priority, starts 2 CPU hogs (the VM has 2 CPUs) at that QNX priority and reports:
#   missing     audio that did not play, from the virtio driver's byte counter (as in recovery-time.sh)
#   openMHA     blocks of openMHA's output the guard played, and blocks it played from its fallback
#   watchdog    times the guard found openMHA starved (ready to run, no CPU: left running) and times it
#               stopped a hung openMHA, and whether openMHA was restarted
# Priority 20 is ordinary load, below openMHA's audio thread (50). Priority 51 is a runaway task above
# openMHA but below the sound path (hearing-guard 53, io-snd 55-60): openMHA cannot run at all, and the
# guard has to carry the sound. "51s" is the same runaway task under a CPU budget: SCHED_SPORADIC at 51
# for 4 ms in every 16 ms, then priority 8 (src/hog.c), so it cannot hold openMHA off for longer.
export LD_LIBRARY_PATH=/data/snd/lib:/data/snd/dll:$LD_LIBRARY_PATH
played() { /data/snd/vsnd/vsnd-info 2>/dev/null | sed -n 's/.*bytes_submitted=\([0-9]*\).*/\1/p'; }
pid() { pidin -F '%a %N' 2>/dev/null | awk -v n="$1" '$2 == n { print $1; exit }'; }
gs() { sed -n "s/^$1 //p" /tmp/hearing-guard.status 2>/dev/null; }
now() { date +%s.%N; }
stamp() { a=$(now); b=$(played); c=$(now); echo "$a $c $b" | awk '{printf "%.4f %s", ($1 + $2) / 2, $3}'; }
missing() { echo "$1 $2" | awk '{printf "%.0f", (($3 - $1) * 192000 - ($4 - $2)) / 192000 * 1000}'; }

secs=${1:-10}
for prio in ${2:-20 51}; do
    waitfor /dev/mha 30 >/dev/null 2>&1; sleep 4
    m0=$(pid mha); p0=$(gs processed); f0=$(gs fallback); k0=$(gs watchdog_kills); w0=$(gs starved_waits); s0=$(stamp)
    case $prio in *s) p=${prio%s}; spec=8:4:16; kind="SCHED_SPORADIC at $p (4 ms per 16 ms, then 8)";;
                  *) p=$prio; spec=""; kind="priority $prio";; esac
    sh /data/hog.sh 2 $p $secs $spec
    sleep $((secs + 1))            # with hogs above us this shell only runs again once they end
    s1=$(stamp); p1=$(gs processed); f1=$(gs fallback); k1=$(gs watchdog_kills); w1=$(gs starved_waits)
    [ "$(pid mha)" = "$m0" ] && m="openMHA kept running" || m="openMHA restarted by SLM after the load"
    echo "2 hogs at $kind for $secs s: missing $(missing "$s0" "$s1") ms;" \
         "openMHA output $((p1 - p0)) blocks, guard fallback $((f1 - f0)) blocks ($(( (f1 - f0) * 16 )) ms);" \
         "watchdog: starved $((w1 - w0)) times, stopped $((k1 - k0)); $m"
done
