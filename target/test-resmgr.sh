#!/bin/sh
# End-to-end test of /dev/mha on the QNX VM. Prints PASS/FAIL lines and a summary.
. /data/openmha/env.sh
export LD_LIBRARY_PATH=/data/snd/lib:/data/snd/dll:$LD_LIBRARY_PATH PATH=/data/snd/vsnd:$PATH
pass=0; fail=0
ok()  { echo "PASS $*"; pass=$((pass+1)); }
bad() { echo "FAIL $*"; fail=$((fail+1)); }
bytes() { vsnd-info | tail -1 | sed 's/.*bytes_submitted=\([0-9]*\).*/\1/'; }

slay -f mha-resmgr 2>/dev/null; sh /data/mha-bg.sh /data/live-sine.cfg >/dev/null; sleep 2
/data/mha-resmgr -l mha.sine.lev:0:85 -x cmd=quit -m 0666 </dev/null >/tmp/resmgr.log 2>&1 &
waitfor /dev/mha 5 >/dev/null 2>&1
ls -l /dev/mha
cat /dev/mha | head -4

echo "mha.sine.lev=70" > /dev/mha && ok "set allowed value (70)" || bad "set allowed value"
cat /dev/mha | grep -q 'MHA:success' && ok "openMHA confirmed the change" || bad "no success reply"
echo "mha.sine.lev?val" > /dev/mha; v=$(cat /dev/mha | grep -E '^[0-9.]+$' | tail -1)
[ "$v" = 70 ] && ok "read back value 70" || bad "read back value ($v)"

if echo "mha.sine.lev=100" > /dev/mha 2>/tmp/err; then bad "100 dB accepted"; else ok "100 dB refused: $(cat /tmp/err)"; fi
cat /dev/mha | grep -q 'outside the allowed range' && ok "refusal explained" || bad "no refusal text"
echo "mha.sine.lev?val" > /dev/mha; v=$(cat /dev/mha | grep -E '^[0-9.]+$' | tail -1)
[ "$v" = 70 ] && ok "value unchanged after refusal ($v)" || bad "value changed after refusal ($v)"

printf 'mha.sine.lev=60\nmha.sine.lev=999\n' > /dev/mha 2>/dev/null && bad "mixed write accepted" || ok "mixed write refused"
echo "mha.sine.lev?val" > /dev/mha; v=$(cat /dev/mha | grep -E '^[0-9.]+$' | tail -1)
[ "$v" = 70 ] && ok "nothing from the refused write was applied ($v)" || bad "partial apply ($v)"

echo "cmd=quit" > /dev/mha 2>/dev/null && bad "cmd=quit accepted" || ok "cmd=quit refused"
pidin -p mha | grep -q mha && ok "openMHA still running" || bad "openMHA gone"

b0=$(bytes); slay -f mha-resmgr; sleep 3; b1=$(bytes)
[ ! -e /dev/mha ] && ok "/dev/mha removed when the manager was killed" || bad "/dev/mha still present"
[ "$b1" -gt "$b0" ] && ok "audio kept flowing with the manager killed ($((b1-b0)) bytes in 3 s)" || bad "audio stopped ($b0 -> $b1)"

/data/mha-resmgr -l mha.sine.lev:0:85 -x cmd=quit -m 0666 </dev/null >>/tmp/resmgr.log 2>&1 &
waitfor /dev/mha 5 >/dev/null 2>&1
echo "mha.sine.lev?val" > /dev/mha; v=$(cat /dev/mha | grep -E '^[0-9.]+$' | tail -1)
[ "$v" = 70 ] && ok "restarted manager reads the kept setting ($v)" || bad "after restart ($v)"
echo "summary: $pass passed, $fail failed"
