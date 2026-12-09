#!/bin/sh
# chaos.sh: random faults against the running hearing chain for a while, with a test tone in place of the
# microphone, then one count of what the wearer would have heard. Usage: sh chaos.sh [seconds, default 60]
# [seed]. Needs the chain from hearing-up.sh.
#
# Every 2-5 s (random) one of these, chosen at random:
#   kill -9 openMHA A or B | SIGSTOP openMHA A or B (a hang: the guard's watchdog stops it) | two CPU hogs
#   at priority 51 for 2 s (both openMHAs starved) | kill -9 mha-resmgr | kill -9 hearing-guard |
#   kill -9 of both openMHAs at once
# Faults land wherever they land: during a restart, during another fault's recovery.
# The guard records every block it plays (-r /tmp/guard-levels.txt). At the end:
#   silent blocks   blocks played more than 40 dB below a non-silent input (guard_dsp.h)
#   fallback        blocks played from the guard's own fallback (openMHA was down, late or starved)
#   gaps            stretches of more than 3 blocks with no block played at all: only a restart of the
#                   guard itself (it owns the device) should make one
# The normal guard (microphone) is restored at the end.
export LD_LIBRARY_PATH=/data/snd/lib:/data/snd/dll:$LD_LIBRARY_PATH
secs=${1:-60}
[ -n "$2" ] && RANDOM=$2
gs() { sed -n "s/^$1 //p" /tmp/hearing-guard.status 2>/dev/null; }
waitfor /dev/mha 30 >/dev/null 2>&1

echo 'GUARD_TEST="-t tone:-26 -r /tmp/guard-levels.txt"' > /tmp/guard-test.env
slay -s KILL hearing-guard >/dev/null; sleep 4    # SLM restarts the guard with the test tone
rm -f /tmp/guard-levels.txt /tmp/guard-faults.txt
slay -s KILL hearing-guard >/dev/null; sleep 4    # a clean record, starting with this guard
start=$(date +%s); n=0
while [ $(( $(date +%s) - start )) -lt $secs ]; do
    sleep $(( 2 + RANDOM % 4 ))
    t=$(date +%s.%N)
    [ $(( RANDOM % 2 )) = 0 ] && w=mha || w=mha-b   # openMHA A or B
    case $(( RANDOM % 6 )) in
    0) f="kill -9 openMHA $w";     slay -s KILL $w >/dev/null 2>&1 ;;
    1) f="SIGSTOP openMHA $w";     slay -s STOP $w >/dev/null 2>&1 ;;
    2) f="starve openMHA 2 s";     sh /data/hog.sh 2 51 2 >/dev/null 2>&1 & ;;
    3) f="kill -9 mha-resmgr";     slay -s KILL mha-resmgr >/dev/null 2>&1 ;;
    4) f="kill -9 hearing-guard";  slay -s KILL hearing-guard >/dev/null 2>&1 ;;
    5) f="kill -9 both openMHAs";  slay -s KILL mha mha-b >/dev/null 2>&1 ;;
    esac
    n=$((n + 1)); echo "$t $f" >> /tmp/guard-faults.txt; echo "fault $n: $f"
done
sleep 6; wait
awk '{ $1 = ""; print }' /tmp/guard-faults.txt | sort | uniq -c | sed 's/^/  /'
awk -v faults=$n -v secs=$secs '
    /^#/ { next }
    { n++; if ($3 == "F") f++; if ($4 > -50 && $5 < $4 - 40) s++
      if (t && $1 - t > 0.048) { g++; gt += $1 - t - 0.016 } t = $1 }
    END { printf "%d faults in %d s: %d blocks played, %d from the fallback, %d silent; %d gaps (%.0f ms in all)\n",
                 faults, secs, n, f, s, g, gt * 1000 }' /tmp/guard-levels.txt
# Each gap, with the fault before it: a guard restart is expected; a gap seconds after any fault is
# the host (under QEMU, the virtual CPU or the device stalls), not the chain.
awk 'FNR == NR { ft[++nf] = $1; $1 = ""; fn[nf] = $0; next }
     /^#/ { next }
     { if (t && $1 - t > 0.048) { p = 0; for (i = 1; i <= nf; ++i) if (ft[i] <= $1) p = i
           printf "  gap %.0f ms, %.2f s after%s\n", ($1 - t - 0.016) * 1000, p ? $1 - ft[p] : 0, p ? fn[p] : " the start" }
       t = $1 }' /tmp/guard-faults.txt /tmp/guard-levels.txt
rm -f /tmp/guard-test.env; slay -s KILL hearing-guard >/dev/null; sleep 3   # back to the microphone
waitfor /dev/mha 30 >/dev/null 2>&1 && echo "hearing chain back on the microphone"
