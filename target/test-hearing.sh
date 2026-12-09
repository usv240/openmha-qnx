#!/bin/sh
# Tests the hearing-aid chain as started by hearing-up.sh (QNX SLM + slm-hearing.xml).
# Part 1, /dev/mha rules: volume capped at 0 dB, compression gains within [-10, 30] dB, output ceiling and
#   input calibration locked, io and plugin structure locked, quit refused; ?read and ?save refused.
# Part 2, recovery: kill mha-resmgr, then openMHA, then io-snd, and check that SLM restores each one and
#   that audio flows again. Prints PASS/FAIL lines and a summary.
pass=0; fail=0
ok()  { echo "PASS $*"; pass=$((pass+1)); }
bad() { echo "FAIL $*"; fail=$((fail+1)); }
send()  { echo "$1" > /dev/mha 2>/dev/null; }                 # write()'s status
value() { echo "$1?val" > /dev/mha 2>/dev/null; cat /dev/mha 2>/dev/null | grep -v -E '^\(MHA|^$' | tail -1; }
blocks() { value io.processed_blocks; }
pids()  { pidin -p "$1" -F '%a' 2>/dev/null | tail -n +2 | head -1 | tr -d ' '; }
# flowing: the virtio driver's playback byte counter grows over 2 s. Read from the driver, so it does
# not depend on /dev/mha or on openMHA answering.
export LD_LIBRARY_PATH=/data/snd/lib:/data/snd/dll:$LD_LIBRARY_PATH
played() { /data/snd/vsnd/vsnd-info 2>/dev/null | sed -n 's/.*bytes_submitted=\([0-9]*\).*/\1/p'; }
flowing() { a=$(played); sleep 2; b=$(played); [ -n "$a" ] && [ -n "$b" ] && [ "$b" -gt "$a" ]; }
V=mha.mhachain.volume.gains
G=mha.mhachain.overlapadd.mhachain.dc.gtdata
C=mha.calib_out.softclip.hardlimit

[ -e /dev/mha ] || { echo "no /dev/mha: run hearing-up.sh first"; exit 1; }
flowing && ok "audio flowing at start ($(blocks) blocks)" || bad "audio not flowing at start"

echo "-- rules"
send "$V=[-20 -20]" && ok "volume -20 dB accepted" || bad "volume -20 dB"
[ "$(value $V)" = "[-20 -20]" ] && ok "volume reads back -20" || bad "volume readback ($(value $V))"
send "$V=[6 6]" && bad "volume +6 dB was accepted" || ok "volume +6 dB refused (cap 0 dB)"
[ "$(value $V)" = "[-20 -20]" ] && ok "volume unchanged after refusal" || bad "volume changed ($(value $V))"
send "$G=[[20 10 0];[25 15 5];[20 10 0];[25 15 5]]" && ok "compression table within limits accepted" || bad "compression table"
send "$G=[[40 10 0];[25 15 5];[40 10 0];[25 15 5]]" && bad "40 dB compression gain accepted" || ok "40 dB compression gain refused"
lim=$(value $C)
send "$C=1" && bad "output ceiling changed" || ok "output ceiling change refused"
[ -n "$lim" ] && [ "$(value $C)" = "$lim" ] && ok "output ceiling readable and unchanged ($lim)" || bad "ceiling now $(value $C)"
printf '%s\n' "$V=[0 0]" "mha.calib_out.do_clipping=no" > /dev/mha 2>/dev/null && bad "mixed write accepted" \
    || ok "mixed write refused (it would have turned the ceiling off)"
[ "$(value $V)" = "[-20 -20]" ] && ok "nothing from the mixed write was applied" || bad "volume now $(value $V)"
echo "mha.calib_out.softclip.hardlimit = 1" > /tmp/evil.cfg
send "mha.calib_out?read:/tmp/evil.cfg" && bad "?read accepted" || ok "?read refused (would bypass the rules)"
send "?save:/tmp/x.cfg" && bad "?save accepted" || ok "?save refused"
send "io.priority=0" && bad "io priority change accepted" || ok "io priority change refused"
send "mha.mhachain.algos=[identity]" && bad "chain change accepted" || ok "processing chain change refused"
send "cmd=quit" && bad "quit accepted" || ok "quit refused"

echo "-- recovery (SLM)"
r0=$(pids mha-resmgr); slay -s KILL mha-resmgr
a=$(played); [ -e /dev/mha ] && gone=no || gone=yes; sleep 1; b=$(played)
[ $gone = yes ] && [ -n "$a" ] && [ -n "$b" ] && [ "$b" -gt "$a" ] \
    && ok "audio kept flowing while /dev/mha was gone ($a -> $b bytes)" || bad "manager kill: gone=$gone audio $a -> $b"
waitfor /dev/mha 10 2>/dev/null; r1=$(pids mha-resmgr)
[ -n "$r1" ] && [ "$r1" != "$r0" ] && ok "SLM restarted mha-resmgr (pid $r0 -> $r1)" || bad "mha-resmgr not restarted ($r0 -> $r1)"
send "$V=[6 6]" && bad "restarted manager accepted +6 dB" || ok "restarted manager enforces the same rules"
[ "$(value $V)" = "[-20 -20]" ] && ok "openMHA kept the volume across the manager restart" || bad "volume $(value $V)"

m0=$(pids mha); slay -s KILL mha; sleep 8
m1=$(pids mha)
[ -n "$m1" ] && [ "$m1" != "$m0" ] && ok "SLM restarted openMHA (pid $m0 -> $m1)" || bad "openMHA not restarted ($m0 -> $m1)"
flowing && ok "audio flowing after the openMHA restart" || bad "no audio after the openMHA restart"
[ "$(value $V)" = "[-10 -10]" ] && ok "restarted openMHA came back at the configured volume (-10 dB)" || bad "volume $(value $V)"

i0=$(pids io-snd); m0=$(pids mha); slay -s ABRT io-snd; sleep 12
i1=$(pids io-snd); m1=$(pids mha)
[ -n "$i1" ] && [ "$i1" != "$i0" ] && ok "SLM restarted io-snd after SIGABRT (pid $i0 -> $i1)" || bad "io-snd not restarted ($i0 -> $i1)"
[ -n "$m1" ] && [ "$m1" != "$m0" ] && ok "SLM restarted openMHA with it (session dependency)" || bad "openMHA not restarted ($m0 -> $m1)"
flowing && ok "audio flowing after the io-snd restart" || bad "no audio after the io-snd restart"
send "$V=[6 6]" && bad "+6 dB accepted after recovery" || ok "rules still enforced after recovery"

echo "summary: $pass passed, $fail failed"
