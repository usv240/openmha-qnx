#!/bin/sh
# recall-modes.sh: the ways a car's warning sound has failed in its audio software (NHTSA recalls, listed
# in docs/impact.md), tried one by one against this chain's safety chime. Needs the chain from
# hearing-up.sh, with the guard taking alerts from user 1505 (guard-run.sh). Takes about a minute.
#
# The guard counts what it played (hearing-guard.c): blocks with the chime in them; of those, blocks in its
# own fallback; and for the latest alert, the loudest block it was mixed into (RMS, before the duck), how
# far the rest of each block as played was under the notes (dB), and the loudest sample under a note.
# One repeat of the chime is 32 blocks of 16 ms, two are 63.
#
# A test tone at -6 dB re full scale replaces the microphone (guard -t), so the rest of the sound is loud;
# every block played in modes 1-4 (and 1b) is also recorded (-o, kept as /tmp/recall-out.bin; host/listen.py) for a
# check off the target (tools/chime_check.py).
# The microphone and the listener's volume are put back at the end.
export LD_LIBRARY_PATH=/data/snd/lib:/data/snd/dll:$LD_LIBRARY_PATH
gs() { sed -n "s/^$1 //p" /tmp/hearing-guard.status 2>/dev/null; }
value() { { echo "$1?val" >&3; cat <&3; } 3<>/dev/mha 2>/dev/null | grep -v -E '^\(MHA|^$' | tail -1; }
send() { echo "$1" > /dev/mha 2>/dev/null; }
pids() { pidin -p "$1" -F '%a' 2>/dev/null | tail -n +2 | head -1 | tr -d ' '; }
both() { i=0; while [ "$(gs openmha_connected)" != 2 ] && [ $i -lt 150 ]; do sleep 0.1; i=$((i+1)); done; }
ready() { waitfor /dev/mha 30 >/dev/null 2>&1; both; sleep 1.5; }
V=mha.mhachain.volume.gains
G=mha.mhachain.overlapadd.mhachain.dc.gtdata
A="on -u 1505:1505 /data/hearing-alert"
# chime N [wait ms]: sounds N repeats and waits for them to finish; sets out, blocks, fb (this chime's)
chime() {
    b0=$(gs alert_blocks); f0=$(gs alert_fallback_blocks)
    out=$($A -r $1 -w ${2:-3000})
    sleep $(( $1 / 2 + 2 ))
    blocks=$(( $(gs alert_blocks) - ${b0:-0} )); fb=$(( $(gs alert_fallback_blocks) - ${f0:-0} ))
}
# fixed_duck_db: what the old fixed 12 dB duck would have left: the chime's RMS (-20 dB peak: -23.0 dB)
# less the rest's loudest block, ducked by 12 dB. Negative: the chime under the rest.
measured() {
    r=$(gs last_alert_rest_db)
    echo "fixed_duck_db=$(echo "$r" | awk '{ printf "%.1f", -23.0 - ($1 - 12) }')" \
         "blocks=$blocks fallback_blocks=$fb rest_db=$(gs last_alert_rest_db) clear_db=$(gs last_alert_clear_db)" \
         "clear_blocks=$(gs last_alert_clear_blocks) peak_db=$(gs last_alert_peak_db)"
}

[ -e /dev/mha ] || { echo "no /dev/mha: run hearing-up.sh first"; exit 1; }
vol0=$(value $V); gt0=$(value $G)
echo 'GUARD_TEST="-t tone:-6 -o /tmp/guard-out.bin"' > /tmp/guard-test.env
slay -s KILL hearing-guard >/dev/null; sleep 4; ready     # SLM restarts the guard with the tone
rm -f /tmp/guard-out.bin                                     # the guard appends; start a clean record
slay -s KILL hearing-guard >/dev/null; sleep 4; ready
send "$V=[0 0]"; sleep 1
echo "# recall-modes.sh $(date -u +%Y-%m-%dT%H:%MZ) on $(uname -n) $(uname -r) $(uname -p); chime peak -20 dB re full scale"

# 1. Another sound over the warning (22V-063: the Boombox could obscure the pedestrian warning sound).
#    As loud as the listener's rules let the processing get: volume 0 dB, every compression gain 30 dB.
send "$G=[[30 30 30];[30 30 30];[30 30 30];[30 30 30]]" && g=accepted || g=refused
sleep 1; chime 2
echo "MODE loud_rest: the listener's volume at its top (0 dB), compression gains at their top (30 dB, $g), the input a -6 dB tone; $out"
echo "  $(measured)"
send "$G=$gt0"

# 1b. The sound path itself stalls: two CPU hogs above the guard (priority 54, one per CPU) for 0.4 s,
#    0.3 s into the alert, so the device runs dry (an underrun) and a block with the chime never plays.
#    The guard puts that part of the chime back and plays it next (alert_blocks_replayed).
r0=$(gs alert_blocks_replayed); b0=$(gs alert_blocks); f0=$(gs alert_fallback_blocks)
out=$($A -r 2); sleep 0.3; sh /data/hog.sh 2 54 0.4; sleep 3
blocks=$(( $(gs alert_blocks) - ${b0:-0} )); fb=$(( $(gs alert_fallback_blocks) - ${f0:-0} ))
echo "MODE audio_stall: two CPU hogs above the guard for 0.4 s during the alert; $out"
echo "  $(measured) replayed_blocks=$(( $(gs alert_blocks_replayed) - ${r0:-0} ))"

# 2. The software that makes the sound stops (14V-301, 22V-045, 25V-489, 25V-691/26V-415: a radio or
#    audio module fault, or a software error, and no sound). Here: both openMHAs killed as the chime starts.
ready
slay -s KILL mha mha-b; chime 2
echo "MODE processing_killed: both openMHAs killed (kill -9) just before the alert; $out"
echo "  $(measured)"

# 3. The software hangs. The played openMHA stopped (SIGSTOP); the guard's watchdog takes over.
ready; m0=$(pids mha)
slay -s STOP mha; chime 2
echo "MODE processing_hung: the played openMHA stopped (SIGSTOP) just before the alert; $out"
echo "  $(measured)"
i=0; while [ "$(pids mha)" = "$m0" ] && [ $i -lt 50 ]; do sleep 0.1; i=$((i+1)); done

# 4. A setting turns it down (24V-153: a factory reset muted the pedestrian warning sound).
ready
send "$V=[-100 -100]" && r=accepted || r=refused
send "$V=[-40 -40]" && l=accepted || l=refused
sleep 1; chime 1
echo "MODE volume_lowest: a request for -100 dB $r, the lowest the rules allow (-40 dB) $l, volume now $(value $V); $out"
echo "  $(measured)"

# 5. The player itself is gone (25V-389: amplifier software missing) or restarting: the guard is killed
#    and the alert is sent while it is down.
#    The restarted guard counts from 0, and its start removes the record, so the record is kept first.
send "$V=[0 0]"; ready; g0=$(pids hearing-guard)
cp /tmp/guard-out.bin /tmp/recall-out.bin 2>/dev/null
slay -s KILL hearing-guard; out=$($A -r 1 -w 8000); sleep 3
blocks=$(gs alert_blocks); fb=$(gs alert_fallback_blocks)
echo "MODE guard_killed: the guard killed (kill -9), then the alert sent; guard $g0 -> $(pids hearing-guard), alerts $(gs alerts); $out"
echo "  $(measured)"

send "$V=$vol0"; send "$G=$gt0"
rm -f /tmp/guard-test.env; slay -s KILL hearing-guard >/dev/null; sleep 3   # back to the microphone
waitfor /dev/mha 30 >/dev/null 2>&1 && echo "# back on the microphone, volume $(value $V)"
