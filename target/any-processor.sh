#!/bin/sh
# any-processor.sh - the guard's guarantees with processing that is not openMHA.
# Pauses SLM, takes both openMHAs away and runs two copies of speech-lift (guard/speech-lift.c, written
# only against guard/guard_client.h) as openMHA's user. Checks that the guard plays the first, covers its
# kill with the second, and covers the second's kill with the microphone, with the speaker never stopping;
# then lets SLM bring both openMHAs back. Run on a chain started by hearing-up.sh. Prints PASS/FAIL lines.
pass=0; fail=0
ok()  { echo "PASS $*"; pass=$((pass+1)); }
bad() { echo "FAIL $*"; fail=$((fail+1)); }
gs() { sed -n "s/^$1 //p" /tmp/hearing-guard.status 2>/dev/null; }
export LD_LIBRARY_PATH=/data/snd/lib:/data/snd/dll:$LD_LIBRARY_PATH
played() { /data/snd/vsnd/vsnd-info 2>/dev/null | sed -n 's/.*bytes_submitted=\([0-9]*\).*/\1/p'; }
lifts() { pidin -p speech-lift -F '%a' 2>/dev/null | tail -n +2 | tr -d ' ' | tr '\n' ' '; }
has() { case " $1 " in *" $2 "*) return 0 ;; esac; return 1; }

[ -x /data/speech-lift ] || { echo "no /data/speech-lift"; exit 1; }
[ "$(gs openmha_connected)" = 2 ] || { echo "start with both openMHAs serving the guard"; exit 1; }

gpid() { pidin -p hearing-guard -F '%a' 2>/dev/null | tail -n +2 | tr -d ' '; }
g0=$(gpid)
slay -s STOP slm; slay -f -s KILL mha mha-b; sleep 0.5
on -u 1500:1500 /data/speech-lift -t 30 > /tmp/lift1.txt 2>&1 &
sleep 0.3
on -u 1500:1500 /data/speech-lift -t 30 > /tmp/lift2.txt 2>&1 &
sleep 2.5
L=$(lifts); act=$(gs client_pid); sb=$(gs standby_pid)
[ "$(gs openmha_connected)" = 2 ] && has "$L" "$act" && has "$L" "$sb" \
    && ok "two copies of speech-lift, which is not openMHA, serve the guard: pid $act active, pid $sb standby" \
    || bad "speech-lift did not take openMHA's place: connected $(gs openmha_connected), lifts '$L', active $act, standby $sb"
p0=$(gs processed); sleep 1.2; p1=$(gs processed)
[ "$p1" -gt "${p0:-0}" ] && [ "$(gs mode)" = processing ] \
    && ok "the guard plays speech-lift's output ($((p1 - p0)) blocks in 1.2 s); CPU: speech-lift $(gs cpu_openmha_pct)% of one CPU, the guard $(gs cpu_guard_pct)%" \
    || bad "speech-lift's output not played: processed $p0 -> $p1, mode $(gs mode)"

fb0=$(gs fallback); sw0=$(gs switches); a=$(played)
kill -9 "$act"; sleep 1.5
fb1=$(gs fallback); sw1=$(gs switches); now=$(gs client_pid); p2=$(gs processed); sleep 1.2; p3=$(gs processed); b=$(played)
[ "$sw1" -gt "$sw0" ] && [ "$now" = "$sb" ] && [ "$p3" -gt "$p2" ] && [ "$b" -gt "$a" ] \
    && ok "speech-lift A killed: the standby copy took over and its output is played; $((fb1 - fb0)) block(s) of 16 ms were the microphone meanwhile" \
    || bad "after killing pid $act: switches $sw0 -> $sw1, active $now (standby was $sb), processed $p2 -> $p3, bytes $a -> $b"

# 2 s is 125 blocks; under QEMU a few come late, so ask for at least 1 s of fallback, and no silent block.
fb0=$(gs fallback); s0=$(gs silent_blocks); a=$(played)
kill -9 "$sb"; sleep 2
fb1=$(gs fallback); s1=$(gs silent_blocks); b=$(played)
[ "$(gs openmha_connected)" = 0 ] && [ "$((fb1 - fb0))" -ge 62 ] && [ "$s1" = "$s0" ] && [ "$b" -gt "$a" ] \
    && ok "both copies killed: the guard plays the microphone, limited ($((fb1 - fb0)) blocks in 2 s), and not one block was silent" \
    || bad "after killing both: connected $(gs openmha_connected), fallback +$((fb1 - fb0)), silent blocks $s0 -> $s1, bytes $a -> $b"

slay -s CONT slm
i=0; while [ "$(gs openmha_connected)" != 2 ] && [ $i -lt 200 ]; do sleep 0.1; i=$((i+1)); done
[ "$(gs openmha_connected)" = 2 ] && [ -z "$(lifts)" ] && [ "$(gpid)" = "$g0" ] \
    && ok "SLM restarted both openMHAs, which serve the guard again, without the guard restarting" \
    || bad "afterwards: $(gs openmha_connected) connected, speech-lift still running: '$(lifts)', guard pid $g0 -> $(gpid)"
cat /tmp/lift1.txt /tmp/lift2.txt 2>/dev/null | sed 's/^/  /'
echo "summary: $pass passed, $fail failed"
[ "$fail" = 0 ]
