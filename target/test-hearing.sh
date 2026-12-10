#!/bin/sh
# Tests the hearing-aid chain as started by hearing-up.sh (QNX SLM + slm-hearing.xml).
# Part 1, /dev/mha rules: volume capped at 0 dB, compression gains within [-10, 30] dB, everything else
#   read-only (output ceiling, calibration, io, plugin structure, record paths), quit refused; ?read, ?save,
#   ?addsubst, $-expansion and other spellings that openMHA's parser would turn into a locked setting are
#   refused; openMHA's TCP port refuses other users' connections (control token), /dev/mha serves them.
# Part 2, recovery: kill mha-resmgr, then openMHA A, B and both (hot standby), then io-snd; check that SLM restores each one, that
#   audio flows again and that the wearer's settings come back (mha-resmgr -s state file).
# Part 3, the state file cannot carry an out-of-range value; the hearing command works through the rules.
# Part 4, hearing-scene (the scene classifier) changes the program only through /dev/mha, within its rules,
#   leaves a program set by hand alone, and its crash costs the sound nothing. Prints PASS/FAIL lines and a summary.
pass=0; fail=0
ok()  { echo "PASS $*"; pass=$((pass+1)); }
bad() { echo "FAIL $*"; fail=$((fail+1)); }
send()  { echo "$1" > /dev/mha 2>/dev/null; }                 # write()'s status
# The query and its reply on one open: hearing-scene uses /dev/mha too, and a second open would show
# whichever reply the manager gave last.
value() { { echo "$1?val" >&3; cat <&3; } 3<>/dev/mha 2>/dev/null | grep -v -E '^\(MHA|^$' | tail -1; }
blocks() { value io.processed_blocks; }
gs() { sed -n "s/^$1 //p" /tmp/hearing-guard.status 2>/dev/null; }
# openMHA's output is playing: the guard's count of blocks it played from openMHA grows (its status is written
# every 500 ms). A single look at the mode is not enough: under QEMU a block in 25-50 comes late.
processing() { p0=$(gs processed); sleep 1.2; [ "$(gs processed)" -gt "${p0:-0}" ]; }
pids()  { pidin -p "$1" -F '%a' 2>/dev/null | tail -n +2 | head -1 | tr -d ' '; }
# Under a QNX security policy (SECPOL=secure images) a process's abilities come from its type, not its user,
# so a check that stands in for a service runs under that service's type: "on $(ST mha_t) ...".
ST() { [ -e /proc/boot/secpol.bin ] && echo "-T $1"; }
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
# The scene classifier would change the program while the checks below expect exact tables: it is off
# until its own section, then put back as it was.
SOFF=/tmp/hearing-scene.off; [ -e $SOFF ] && auto_was=off || auto_was=on; : > $SOFF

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
# Both lines pass the rules, but openMHA rejects the second (wrong table size): the first is put back.
printf '%s\n' "$V=[-25 -25]" "$G=[1 2 3]" > /dev/mha 2>/dev/null && bad "write with a rejected line succeeded" \
    || ok "write refused by openMHA on its second line"
[ "$(value $V)" = "[-20 -20]" ] && ok "its first line was put back (volume still -20)" || bad "volume now $(value $V)"
echo "mha.calib_out.softclip.hardlimit = 1" > /tmp/evil.cfg
send "mha.calib_out?read:/tmp/evil.cfg" && bad "?read accepted" || ok "?read refused (would bypass the rules)"
send "?save:/tmp/x.cfg" && bad "?save accepted" || ok "?save refused"
send "io.priority=0" && bad "io priority change accepted" || ok "io priority change refused"
send "mha.mhachain.algos=[identity]" && bad "chain change accepted" || ok "processing chain change refused"
send "cmd=quit" && bad "quit accepted" || ok "quit refused"
send "mha.mhachain.rec_in.prefix=/data/x-" && bad "record path change accepted" \
    || ok "record file path refused (default deny: only volume, program and recording on/off may change)"

echo "-- spellings openMHA's parser accepts cannot get around the rules"
send "mha?addsubst:C calib_out" && bad "?addsubst accepted" || ok "?addsubst refused"
send 'mha.$[C].softclip.hardlimit=0.9' && bad '$[..] substitution accepted' || ok '$[..] substitution refused'
send 'mha.${HOME}.x=1' && bad '${..} expansion accepted' || ok '${..} environment expansion refused'
send "mha . mhachain.volume . gains=[6 6]" && bad "+6 dB with spaces around '.' accepted" \
    || ok "+6 dB spelled with spaces around '.' refused"
send "mha . mhachain . volume.gains = [-15 -15]" && [ "$(value $V)" = "[-15 -15]" ] \
    && ok "in-range value with spaces around '.' accepted and applied" || bad "spaced volume ($(value $V))"
printf '%s\r%s\n' "$V=[0 0]" "mha.calib_out.do_clipping=no" > /dev/mha 2>/dev/null && bad "line with an embedded CR accepted" \
    || ok "line with an embedded CR refused"
send "?saveshort:/tmp/x.cfg" && bad "?saveshort accepted" || ok "?saveshort refused"
[ "$(value $C)" = "$lim" ] && ok "output ceiling still $lim after all of the above" || bad "ceiling now $(value $C)"
send "$V=[-20 -20]"

echo "-- openMHA's control port: other users have to come through /dev/mha"
TOK=/data/var/run/hearing/control.token
U="on -u qnxuser"
$U cat $TOK >/dev/null 2>&1 && bad "qnxuser can read the control token" || ok "control token readable only by openMHA's user (and root)"
$U /data/mhatalk "$C=0.9" >/dev/null 2>&1; rc=$?
[ $rc -ne 0 ] && [ "$(value $C)" = "$lim" ] && ok "qnxuser's direct TCP connection to openMHA refused (no token), ceiling unchanged" \
    || bad "qnxuser reached openMHA over TCP (rc $rc, ceiling $(value $C))"
$U sh -c "echo '$V=[-18 -18]' > /dev/mha" && [ "$(value $V)" = "[-18 -18]" ] \
    && ok "qnxuser can change the volume through /dev/mha" || bad "qnxuser volume via /dev/mha ($(value $V))"
$U sh -c "echo '$V=[6 6]' > /dev/mha" 2>/dev/null && bad "qnxuser +6 dB accepted" || ok "qnxuser +6 dB refused by the same rules"
/data/mhatalk "$(cat $TOK)" "$V?val" >/dev/null 2>&1 && ok "root with the token is answered (mha-resmgr's path)" \
    || bad "token holder refused"
send "$V=[-20 -20]"

echo "-- recovery (SLM)"
r0=$(pids mha-resmgr); slay -s KILL mha-resmgr
a=$(played); [ -e /dev/mha ] && gone=no || gone=yes; sleep 1; b=$(played)
[ $gone = yes ] && [ -n "$a" ] && [ -n "$b" ] && [ "$b" -gt "$a" ] \
    && ok "audio kept flowing while /dev/mha was gone ($a -> $b bytes)" || bad "manager kill: gone=$gone audio $a -> $b"
waitfor /dev/mha 10 2>/dev/null; r1=$(pids mha-resmgr)
[ -n "$r1" ] && [ "$r1" != "$r0" ] && ok "SLM restarted mha-resmgr (pid $r0 -> $r1)" || bad "mha-resmgr not restarted ($r0 -> $r1)"
send "$V=[6 6]" && bad "restarted manager accepted +6 dB" || ok "restarted manager enforces the same rules"
[ "$(value $V)" = "[-20 -20]" ] && ok "openMHA kept the volume across the manager restart" || bad "volume $(value $V)"

echo "-- hot standby: two openMHAs process every block"
[ "$(gs openmha_connected)" = 2 ] && [ -n "$(pids mha-b)" ] \
    && ok "openMHA A (pid $(pids mha)) and B (pid $(pids mha-b)) are both the guard's clients" \
    || bad "clients connected $(gs openmha_connected), mha-b $(pids mha-b)"
c0=$(gs compared_blocks); sleep 2
[ "$(gs compared_blocks)" -gt "$c0" ] && [ "$(gs mismatch_episodes)" = 0 ] && [ "$(gs matching_blocks)" -gt 0 ] \
    && ok "their outputs match sample for sample ($(gs matching_blocks) of $(gs compared_blocks) blocks compared)" \
    || bad "outputs: compared $(gs compared_blocks), matching $(gs matching_blocks), mismatches $(gs mismatch_episodes)"
send "$V=[-14 -14]"
[ "$(/data/mhatalk "$(cat $TOK)" "$V?val" 2>/dev/null | grep -v '^(MHA' | head -1)" = "[-14 -14]" ] \
    && [ "$(/data/mhatalk -P 33338 "$(cat $TOK)" "$V?val" 2>/dev/null | grep -v '^(MHA' | head -1)" = "[-14 -14]" ] \
    && ok "a /dev/mha write reaches both openMHAs" || bad "volume on A and B after a write differs"
send "$V=[-20 -20]"; sleep 1
for who in mha mha-b; do
    m0=$(pids $who); r0=$(pids mha-resmgr); fb0=$(gs fallback); cv0=$(gs covered_by_standby); a=$(played)
    l0=$(wc -l < /tmp/hearing-guard.log)
    slay -s KILL $who; sleep 0.5; [ -e /dev/mha ] && up=yes || up=no; sleep 2.5; b=$(played)
    # The other openMHA takes over in the same block, so the kill costs no stretch of unprocessed sound.
    # Single late blocks still happen, as without a fault: under QEMU both openMHAs share two emulated
    # CPUs with the guard and io-snd and sometimes miss the same deadline (fallback runs of 1-2 blocks,
    # in the steady state too). So the check is the longest fallback run after the kill, from the
    # guard's log, against what a restart without a standby costs (1.6-4 s): at most 3 blocks (48 ms).
    nf=$(( $(gs fallback) - fb0 ))
    run=$(tail -n +$((l0 + 1)) /tmp/hearing-guard.log | sed -n 's/.*after [0-9]* ms of fallback (\([0-9]*\) blocks).*/\1/p' | sort -n | tail -1)
    [ "${run:-0}" -le 3 ] && [ "$b" -gt "$a" ] \
        && ok "kill -9 of $who: the other openMHA took over in the same block (longest fallback run after it ${run:-0} blocks; $nf single late blocks in 3 s)" \
        || bad "kill -9 of $who: longest fallback run ${run:-0} blocks, $nf in 3 s, bytes $a -> $b"
    [ $up = yes ] && [ "$(pids mha-resmgr)" = "$r0" ] && ok "/dev/mha stayed up while $who restarted" \
        || bad "/dev/mha up=$up, mha-resmgr $r0 -> $(pids mha-resmgr)"
    i=0; while [ "$(gs openmha_connected)" != 2 ] && [ $i -lt 100 ]; do sleep 0.1; i=$((i+1)); done
    [ -n "$(pids $who)" ] && [ "$(pids $who)" != "$m0" ] && [ "$(gs openmha_connected)" = 2 ] \
        && ok "SLM restarted $who (pid $m0 -> $(pids $who)) and it is the standby again" \
        || bad "$who not back: $m0 -> $(pids $who), connected $(gs openmha_connected)"
done
sleep 1; mm0=$(gs mismatch_episodes); c0=$(gs compared_blocks); sleep 2
[ "$(gs compared_blocks)" -gt "$c0" ] && [ "$(gs mismatch_episodes)" = "$mm0" ] \
    && ok "the restarted openMHAs match the running one again (in $(gs last_match_ms) ms)" \
    || bad "after restarts: compared $c0 -> $(gs compared_blocks), mismatches $mm0 -> $(gs mismatch_episodes)"
[ "$(value $V)" = "[-20 -20]" ] && [ "$(/data/mhatalk -P 33338 "$(cat $TOK)" "$V?val" 2>/dev/null | grep -v '^(MHA' | head -1)" = "[-20 -20]" ] \
    && ok "both restarted openMHAs have the wearer's volume" || bad "volume after the restarts: A $(value $V)"

echo "-- both openMHAs down: the guard's own fallback"
m0=$(pids mha); r0=$(pids mha-resmgr); fb0=$(gs fallback); a=$(played); slay -s KILL mha mha-b
sleep 0.5; b=$(played); sleep 0.5; c=$(played)
[ -n "$a" ] && [ "$b" -gt "$a" ] && [ "$c" -gt "$b" ] \
    && ok "sound kept playing while both openMHAs were down ($a -> $b -> $c bytes): the guard's fallback" \
    || bad "sound stopped when openMHA died ($a $b $c)"
# Ask the new openMHA directly (root, with the token) as soon as it answers: it must already have the
# wearer's volume, before mha-resmgr is back (openmha-run.sh loads the kept settings before cmd=start).
first=""; i=0
while [ -z "$first" ] && [ $i -lt 100 ]; do
    first=$(/data/mhatalk "$(cat $TOK)" "$V?val" 2>/dev/null | grep -v '^(MHA' | grep -v '^mhatalk' | head -1)
    i=$((i+1)); [ -z "$first" ] && sleep 0.1
done
[ "$first" = "[-20 -20]" ] && ok "restarted openMHA's first answer is already the wearer's volume ($first), not the default" \
    || bad "restarted openMHA first answered volume '$first'"
waitfor /dev/mha 15 >/dev/null 2>&1; sleep 1
m1=$(pids mha); r1=$(pids mha-resmgr)
[ -n "$m1" ] && [ "$m1" != "$m0" ] && ok "SLM restarted openMHA (pid $m0 -> $m1)" || bad "openMHA not restarted ($m0 -> $m1)"
[ -n "$r1" ] && [ "$r1" = "$r0" ] && ok "/dev/mha stayed up: mha-resmgr was not restarted, it reconnected to the new openMHAs" || bad "mha-resmgr restarted ($r0 -> $r1)"
flowing && ok "audio flowing after the openMHA restart" || bad "no audio after the openMHA restart"
processing && [ "$(gs fallback)" -gt "$fb0" ] \
    && ok "the guard played $(( ($(gs fallback) - fb0) * 16 )) ms unprocessed, then openMHA's output again" \
    || bad "guard mode $(gs mode), fallback $fb0 -> $(gs fallback)"
[ "$(value $V)" = "[-20 -20]" ] && ok "wearer's volume (-20 dB) restored after the openMHA crash, not the default -10" || bad "volume after crash $(value $V)"
[ "$(value $G | tr -s ' ')" = "[[20 10 0];[25 15 5];[20 10 0];[25 15 5]]" ] && ok "wearer's compression table restored too" || bad "gtdata after crash $(value $G)"

i0=$(pids io-snd); g0=$(pids hearing-guard); m0=$(pids mha); slay -s ABRT io-snd; sleep 8; waitfor /dev/mha 15 >/dev/null 2>&1
i1=$(pids io-snd); g1=$(pids hearing-guard); m1=$(pids mha)
[ -n "$i1" ] && [ "$i1" != "$i0" ] && ok "SLM restarted io-snd after SIGABRT (pid $i0 -> $i1)" || bad "io-snd not restarted ($i0 -> $i1)"
[ -n "$g1" ] && [ "$g1" != "$g0" ] && ok "SLM restarted hearing-guard with it (session dependency)" || bad "guard not restarted ($g0 -> $g1)"
i=0; while [ "$(gs openmha_connected)" != 2 ] && [ $i -lt 50 ]; do sleep 0.1; i=$((i+1)); done
[ -n "$m1" ] && [ "$m1" = "$m0" ] && [ "$(gs openmha_connected)" = 2 ] \
    && ok "openMHA A (pid $m1) and B kept running and reconnected to the new guard" || bad "openMHA $m0 -> $m1, guard client $(gs client_pid)"
flowing && ok "audio flowing after the io-snd restart" || bad "no audio after the io-snd restart"
[ "$(value $V)" = "[-20 -20]" ] && ok "wearer's volume restored after the io-snd crash" || bad "volume after io-snd crash $(value $V)"
send "$V=[6 6]" && bad "+6 dB accepted after recovery" || ok "rules still enforced after recovery"

echo "-- hearing-guard: owns the device, limits the output, covers for openMHA"
gp=$(pidin -p hearing-guard -F '%b %p' 2>/dev/null | awk '$1 == 1 { print $2 }')
wp=$(pidin -p hearing-guard -F '%b %p' 2>/dev/null | awk '$1 == 2 { print $2 }')
[ "$gp" = "53f" ] && ok "hearing-guard's audio thread runs at SCHED_FIFO 53, above openMHA's audio thread (50)" || bad "guard priority $gp"
[ "$wp" = "10r" ] && ok "its log and status writer runs at 10: no file I/O at the audio thread's priority" || bad "writer priority $wp"
[ "$(gs fallback_compression)" = "-20:3.0" ] && ok "the guard compresses its fallback (above -20 dB, ratio 3), so a fault keeps loud sounds down" || bad "fallback compression $(gs fallback_compression)"
[ "$(gs ceiling)" = "0.2" ] && ok "the guard limits every block to 0.2 full scale itself, whatever openMHA sends" || bad "guard ceiling $(gs ceiling)"
processing && { [ "$(gs client_pid)" = "$(pids mha)" ] || [ "$(gs client_pid)" = "$(pids mha-b)" ]; } \
    && ok "openMHA (pid $(gs client_pid)) is the guard's active client, and its output is playing" || bad "guard mode $(gs mode) client $(gs client_pid)"
[ "$(pidin -p mha -F '%U' 2>/dev/null | tail -1 | tr -d ' ')" = 1500 ] \
    && ok "openMHA runs as its own user (1500), not root" || bad "openMHA uid $(pidin -p mha -F '%U' | tail -1)"
$U /data/guard-probe 2>&1 | grep -q "Operation not permitted" \
    && ok "qnxuser cannot even connect to the guard (only openMHA's user may)" || bad "qnxuser: $($U /data/guard-probe 2>&1)"
/data/guard-probe 2>&1 | grep -q "Operation not permitted" \
    && ok "root cannot connect to the guard either" || bad "root: $(/data/guard-probe 2>&1)"
on -u 1500:1500 /data/guard-probe 2>&1 | grep -q "busy" && ok "a third client of openMHA's user is refused while A and B are connected" \
    || bad "second client: $(on -u 1500:1500 /data/guard-probe 2>&1)"
[ "$(pidin -p mha-b -F '%U' 2>/dev/null | tail -1 | tr -d ' ')" = 1500 ] && ok "openMHA B runs as the same user (1500)" || bad "mha-b uid $(pidin -p mha-b -F '%U' | tail -1)"
[ "$(pidin -p mha-resmgr -F '%U' 2>/dev/null | tail -1 | tr -d ' ')" = 1502 ] \
    && ok "mha-resmgr runs as its own user (1502) once /dev/mha is registered" || bad "mha-resmgr uid $(pidin -p mha-resmgr -F '%U' | tail -1)"
b0=$(gs blocks); a=$(played)
for i in 1 2 3 4 5 6 7 8 9 10; do on -u 1500:1500 /data/guard-probe -f 5 >/dev/null 2>&1 & done; wait
n=$(( $(gs blocks) - b0 )); b=$(played)
[ "$n" -ge 250 ] && [ "$b" -gt "$a" ] \
    && ok "20 threads flooding the guard with refused messages for 5 s did not stop the sound ($n blocks played)" \
    || bad "flood: $n blocks in 5 s, bytes $a -> $b"
# A common-mode fault: both openMHAs answer every block in time, but with NaN (as a bad setting or input
# could make both do, since they run the same code). SLM is paused so two broken clients take their
# places; the guard must play neither, so the wearer gets the fallback, not silence or noise.
slay -s STOP slm; slay -f -s KILL mha mha-b; sleep 0.5
br0=$(gs broken_blocks); fb0=$(gs fallback); a=$(played)
on -u 1500:1500 /data/guard-probe -x 3 > /tmp/probe-x1.txt 2>&1 &
on -u 1500:1500 /data/guard-probe -x 3 > /tmp/probe-x2.txt 2>&1 &
wait; sleep 0.6
br=$(( $(gs broken_blocks) - br0 )); fb=$(( $(gs fallback) - fb0 )); b=$(played)
slay -s CONT slm
i=0; while [ "$(gs openmha_connected)" != 2 ] && [ $i -lt 150 ]; do sleep 0.1; i=$((i+1)); done
[ "$br" -ge 100 ] && [ "$fb" -ge 150 ] && [ "$b" -gt "$a" ] \
    && ok "both openMHAs sending NaN in time (a common-mode fault): none of their $br blocks played, the fallback played $fb blocks, sound never stopped" \
    || bad "common-mode NaN: broken $br, fallback $fb, bytes $a -> $b; $(cat /tmp/probe-x1.txt /tmp/probe-x2.txt | tr '\n' ' ')"
[ "$(gs openmha_connected)" = 2 ] && ok "after it, SLM restarted both openMHAs and both serve the guard again" \
    || bad "after the common-mode test: $(gs openmha_connected) openMHAs connected"
if [ ! -e /proc/boot/secpol.bin ]; then
on -u 1500:1500 sleep 30 & sleep 1; sp=$(pidin -F '%a %U %N' | awk '$2 == 1500 && $3 == "sleep" { print $1; exit }')
/data/priv-probe 1501 "$sp" > /tmp/priv-probe.txt 2>&1 \
    && ok "the guard's privileges, applied by priv-probe: openMHA's thread state readable, SIGKILL allowed, SIGTERM, SIGSTOP and setuid(0) refused" \
    || bad "priv-probe: $(tr '\n' ';' < /tmp/priv-probe.txt)"
else
# Under a security policy the guard's abilities come from hearing_guard_t (procmgr_ability() cannot widen
# them), and root's shell may not become that type (secpolcompile refuses it), so read them from the policy.
c=$(secpol -t hearing_guard_t -f capability 2>/dev/null)
one() { l=$(echo "$c" | grep "^ *$1 "); [ "$(echo "$l" | grep -c .)" = 1 ] && echo "$l" | grep -q "$2\$"; }
conns=$(echo "$c" | sed -n 's/^ *CHANNEL_CONNECT .*(\(.*\))$/\1/p' | sort | tr '\n' ' ')
one SIGNAL 'subrange 9-9' && one SETUID 'subrange 1501-1501' && one XPROCESS_QUERY 'subrange 1500-1500' \
    && [ "$conns" = "io_snd_t slogger_t " ] \
    && ok "the guard's type in the loaded policy: SIGKILL only, setuid to 1501 only, thread state of uid 1500 only, connects to io-snd and the system logger only" \
    || bad "hearing_guard_t in the policy: $(echo "$c" | grep -E '^ *(SIGNAL|SETUID|XPROCESS_QUERY|CHANNEL_CONNECT) ' | tr '\n' ';')"
fi
gpid=$(pids hearing-guard)
[ "$(pidin -p hearing-guard -F '%U' 2>/dev/null | tail -1 | tr -d ' ')" = 1501 ] \
    && ok "the guard runs as its own user (1501), not root and not openMHA's" || bad "guard uid $(pidin -p hearing-guard -F '%U' | tail -1)"
on $(ST mha_t) -u 1500:1500 /bin/sh -c "kill -STOP $gpid" 2>/dev/null && { kill -CONT $gpid; bad "openMHA's user could stop the guard"; } \
    || ok "openMHA's user cannot signal the guard"
[ "$(pids hearing-guard)" = "$gpid" ] && ok "the guard was not touched by that attempt" || bad "guard pid $gpid -> $(pids hearing-guard)"
# QNX security policy (images built with SECPOL=secure): each service runs as its own type, and the policy
# (target/secpol/hearing.policy) refuses openMHA's type what openMHA does not need, whatever its user.
if [ -e /proc/boot/secpol.bin ]; then
    ty() { pidin -p "$1" -F '%_' 2>/dev/null | tail -1 | tr -d ' '; }
    t="slm=$(ty slm) io-snd=$(ty io-snd) guard=$(ty hearing-guard) mha=$(ty mha) mha-b=$(ty mha-b) mha-resmgr=$(ty mha-resmgr) scene=$(ty hearing-scene) panel=$(ty hearing-panel)"
    [ "$t" = "slm=slm_t io-snd=io_snd_t__run guard=hearing_guard_t mha=mha_t mha-b=mha_t mha-resmgr=mha_resmgr_t scene=scene_t panel=panel_t" ] \
        && ok "security policy: each service runs as its own type ($t)" || bad "security types: $t"
    on -T mha_t /bin/sh -c 'exit 0' 2>/dev/null; e=$?
    : < /dev/snd/pcmC0D0p 2>/dev/null; r=$?
    on -T mha_t /bin/sh -c ': < /dev/snd/pcmC0D0p' 2>/dev/null; m=$?
    [ $e = 0 ] && [ $r = 0 ] && [ $m != 0 ] \
        && ok "openMHA's type cannot open the sound card, even as uid 0 (root's own type can)" \
        || bad "sound card open: mha_t runs $e, root $r, mha_t $m"
    on -T mha_t /bin/sh -c "kill -STOP $gpid" 2>/dev/null && { kill -CONT $gpid; bad "openMHA's type stopped the guard as uid 0"; } \
        || ok "openMHA's type cannot signal the guard, even as uid 0"
    [ "$(pids hearing-guard)" = "$gpid" ] && processing && ok "the guard was not touched, and the chain still processes" \
        || bad "guard after the type checks: $(pids hearing-guard), was $gpid"
    # The classifier's type may open a connection to /dev/mha and to nothing else: not io-snd, not the
    # guard, not the TCP stack (openMHA's control port), so the rules are its only way to change a setting.
    sc=$(secpol -t scene_t -f capability 2>/dev/null | grep '^ *CHANNEL_CONNECT ')
    [ "$(echo "$sc" | grep -c .)" = 1 ] && echo "$sc" | grep -q '(mha_resmgr_t)$' \
        && ok "the classifier's type in the loaded policy connects to /dev/mha's manager only" \
        || bad "scene_t connections: $sc"
    on -T scene_t -u 1503:1503 /bin/sh -c ': < /dev/snd/pcmC0D0p' 2>/dev/null \
        && bad "the classifier's type opened the sound card" || ok "the classifier's type cannot open the sound card"
fi
m0=$(pids mha); k0=$(gs watchdog_kills); s0=$(gs starved_waits); sh /data/hog.sh 2 51 3 >/dev/null 2>&1; sleep 4
[ "$(pids mha)" = "$m0" ] && [ "$(gs watchdog_kills)" = "$k0" ] && [ "$(gs starved_waits)" -gt "$s0" ] \
    && ok "openMHA starved by priority-51 load for 3 s: the guard saw it was starved, not hung, and left it running" \
    || bad "starved: mha $m0 -> $(pids mha), kills $k0 -> $(gs watchdog_kills), starved $s0 -> $(gs starved_waits)"
waitfor /dev/mha 15 >/dev/null 2>&1; sleep 1
m0=$(pids mha); k0=$(gs watchdog_kills); fb0=$(gs fallback); a=$(played); slay -s STOP mha; sleep 1; b=$(played)
i=0; while [ "$(pids mha)" = "$m0" ] && [ $i -lt 30 ]; do sleep 0.1; i=$((i+1)); done
[ "$(gs watchdog_kills)" -gt "$k0" ] && [ "$(pids mha)" != "$m0" ] \
    && ok "hung openMHA (SIGSTOP) stopped by the guard's watchdog, and SLM started a new one" || bad "hang: kills $k0 -> $(gs watchdog_kills), mha $m0 -> $(pids mha)"
[ -n "$a" ] && [ "$b" -gt "$a" ] && ok "sound kept playing while openMHA was hung ($a -> $b bytes)" || bad "sound stopped during the hang ($a $b)"
nf=$(( $(gs fallback) - fb0 )); [ "$nf" -le 3 ] && ok "openMHA B covered the hang in the same block ($nf blocks from the fallback during it, not seconds)" || bad "hang: $nf fallback blocks"
waitfor /dev/mha 15 >/dev/null 2>&1; sleep 1
m0=$(pids mha); g0=$(pids hearing-guard); slay -s KILL hearing-guard; sleep 3
i=0; while [ "$(gs openmha_connected)" != 2 ] && [ $i -lt 50 ]; do sleep 0.1; i=$((i+1)); done
[ "$(pids mha)" = "$m0" ] && [ "$(pids hearing-guard)" != "$g0" ] && [ "$(gs openmha_connected)" = 2 ] && processing \
    && ok "after a guard crash, SLM restarted it and the same two openMHAs reconnected" || bad "guard crash: mha $m0 -> $(pids mha), guard $g0 -> $(pids hearing-guard), client $(gs client_pid), mode $(gs mode)"
[ "$(value $V)" = "[-20 -20]" ] && ok "volume untouched by the guard crash" || bad "volume after guard crash $(value $V)"

echo "-- safety alerts: the guard plays a car's chime itself, whatever openMHA is doing"
# hearing-alert asks the guard (message passing) for a chime of N repeats of 500 ms; the guard mixes it
# into whatever block it plays, before the ceiling. Only user 1505 (the car's alert service) may ask.
# One repeat is 32 blocks of 16 ms, two are 63.
A="on -u 1505:1505 /data/hearing-alert"
both2() { i=0; while [ "$(gs openmha_connected)" != 2 ] && [ $i -lt 100 ]; do sleep 0.1; i=$((i+1)); done; }
waitfor /dev/mha 15 >/dev/null 2>&1; both2
on $(ST mha_t) -u 1500:1500 /data/hearing-alert -w 300 2>&1 | grep -q "refused: Operation not permitted" \
    && ok "openMHA's user cannot sound an alert (it may only connect to send blocks)" || bad "openMHA's user: $(on $(ST mha_t) -u 1500:1500 /data/hearing-alert -w 300 2>&1)"
/data/hearing-alert -w 300 2>&1 | grep -q "refused" && ok "root cannot sound an alert either" || bad "root: $(/data/hearing-alert -w 300 2>&1)"
$A -r 9 -w 300 2>&1 | grep -q "refused: Invalid argument" && ok "an alert of 9 repeats is refused (1-8)" || bad "9 repeats: $($A -r 9 -w 300 2>&1)"
ab0=$(gs alert_blocks); out=$($A -r 1); sleep 1.5
[ "$(( $(gs alert_blocks) - ab0 ))" = 32 ] && processing \
    && ok "the alert user's chime played whole over openMHA's output: 32 blocks (500 ms); $out" || bad "chime: $ab0 -> $(gs alert_blocks) blocks; $out"
ab0=$(gs alert_blocks); af0=$(gs alert_fallback_blocks); slay -s KILL mha mha-b; out=$($A -r 2); sleep 1.5
nb=$(( $(gs alert_blocks) - ab0 )); nf=$(( $(gs alert_fallback_blocks) - af0 ))
[ "$nb" = 63 ] && [ "$nf" -gt 0 ] \
    && ok "with both openMHAs killed, the chime still played whole: $nb blocks, $nf of them over the guard's fallback" || bad "chime, both killed: $nb blocks, $nf in fallback; $out"
waitfor /dev/mha 15 >/dev/null 2>&1; both2; sleep 1
m0=$(pids mha); ab0=$(gs alert_blocks); slay -s STOP mha; out=$($A -r 1); sleep 1.5
[ "$(( $(gs alert_blocks) - ab0 ))" = 32 ] && ok "with the played openMHA hung, the chime played whole (32 blocks)" || bad "chime, hang: $ab0 -> $(gs alert_blocks); $out"
i=0; while [ "$(pids mha)" = "$m0" ] && [ $i -lt 30 ]; do sleep 0.1; i=$((i+1)); done
waitfor /dev/mha 15 >/dev/null 2>&1; both2; sleep 1
g0=$(pids hearing-guard); slay -s KILL hearing-guard; out=$($A -r 1 -w 8000); sleep 2
ms=$(echo "$out" | sed -n 's/alert delivered after \([0-9]*\) ms.*/\1/p')
[ -n "$ms" ] && [ "$(pids hearing-guard)" != "$g0" ] && [ "$(gs alerts)" = 1 ] && [ "$(gs alert_blocks)" = 32 ] \
    && ok "an alert sent as the guard was killed was delivered to the restarted guard after $ms ms and played whole: late, not lost" \
    || bad "chime across a guard restart: '$out', guard $g0 -> $(pids hearing-guard), alerts $(gs alerts), blocks $(gs alert_blocks)"
both2

echo "-- kept settings cannot smuggle a value past the rules"
cp /data/var/hearing/user.state /tmp/state.bak
printf '%s\n' "$V=[6 6]" > /data/var/hearing/user.state        # edited on disk, out of range
slay -s KILL mha-resmgr; sleep 2; waitfor /dev/mha 15 >/dev/null 2>&1
[ "$(value $V)" = "[-20 -20]" ] && ok "out-of-range value in the state file was not replayed" || bad "state file replayed: $(value $V)"
cat /dev/mha | grep -q "refused 1" && ok "the manager reports the refused replay" || bad "no refused replay in status"
cp /tmp/state.bak /data/var/hearing/user.state; send "$V=[-20 -20]" >/dev/null

echo "-- the hearing command"
H=/data/hearing
$H volume -12 >/dev/null && [ "$(value $V)" = "[-12 -12]" ] && ok "hearing volume -12" || bad "hearing volume -12 ($(value $V))"
$H volume up >/dev/null && [ "$(value $V)" = "[-9 -9]" ] && ok "hearing volume up (+3 dB)" || bad "hearing volume up ($(value $V))"
$H volume 5 2>&1 | grep -q "outside the allowed range \[-40, 0\]" && [ "$(value $V)" = "[-9 -9]" ] \
    && ok "hearing volume 5 refused with the reason, volume unchanged" || bad "hearing volume 5 ($($H volume 5 2>&1))"
$H program noisy >/dev/null && $H program | grep -q '\* noisy' && ok "hearing program noisy, and it reads back as current" || bad "hearing program noisy"
$H | grep -q "program   noisy" && ok "hearing status shows the program" || bad "hearing status"
$H program everyday >/dev/null; $H volume -10 >/dev/null

echo "-- hearing-scene: the scene classifier proposes, /dev/mha decides"
ss() { sed -n "s/^$1 //p" /tmp/hearing-scene.status 2>/dev/null; }
table() { case $1 in quiet) echo "[[20 14 4];[30 20 8];[20 14 4];[30 20 8]]" ;; everyday) echo "[[15 10 0];[25 15 5];[15 10 0];[25 15 5]]" ;;
          noisy) echo "[[5 0 -6];[20 10 0];[5 0 -6];[20 10 0]]" ;; music) echo "[[10 8 4];[12 10 6];[10 8 4];[12 10 6]]" ;; esac; }
gtd() { value $G | tr -s ' '; }
[ "$(pidin -p hearing-scene -F '%U' 2>/dev/null | tail -1 | tr -d ' ')" = 1503 ] \
    && ok "hearing-scene runs as its own user (1503)" || bad "hearing-scene uid $(pidin -p hearing-scene -F '%U' | tail -1)"
pr=$(pidin -p hearing-scene -F '%p' 2>/dev/null | tail -1 | tr -d ' ')
[ "${pr%[a-z]}" = 8 ] && ok "hearing-scene runs at priority 8, below everything in the audio path" || bad "hearing-scene priority $pr"
[ "$(ls -ln /dev/shmem/hearing-input 2>/dev/null | awk '{print substr($1, 2), $3}')" = "rw-r--r-- 1501" ] \
    && ok "the guard shares its input read-only: /dev/shmem/hearing-input belongs to the guard's user, mode 0644" \
    || bad "shared input: $(ls -ln /dev/shmem/hearing-input 2>&1)"
on -u 1503:1503 sh -c 'echo x > /dev/shmem/hearing-input' 2>/dev/null \
    && bad "hearing-scene's user could write the guard's input" || ok "hearing-scene's user cannot write the guard's input"
d0=$(ss decisions); sleep 1.6; d1=$(ss decisions)
[ "${d1:-0}" -gt "${d0:-0}" ] && ok "it classifies the input every 0.5 s ($d0 -> $d1 decisions)" || bad "no new decisions ($d0 -> $d1)"
rm -f $SOFF; slay -s KILL hearing-scene >/dev/null; rm -f /tmp/hearing-scene.status   # a fresh one, automatic changes on
i=0; while [ $i -lt 30 ] && { [ -z "$(ss scene)" ] || [ "$(ss program)" != "$(ss scene)" ]; }; do sleep 0.5; i=$((i+1)); done
s=$(ss scene)
[ -n "$s" ] && [ "$(gtd)" = "$(table $s)" ] \
    && ok "on its own it moved openMHA to the program for what it hears ($s), through /dev/mha" \
    || bad "automatic program: scene $s, program $(ss program), table $(gtd)"
[ $s = music ] && hand=quiet || hand=music
$H program $hand >/dev/null; sleep 2.5
[ "$(ss state)" = paused ] && [ "$(gtd)" = "$(table $hand)" ] \
    && ok "a program the wearer chose by hand is left alone (state paused, still $hand)" || bad "hand-set program: state $(ss state), table $(gtd)"
before=$(gtd)
on -u 1503:1503 /data/hearing-scene -1 noisy -P "noisy=[[40 40 40];[40 40 40];[40 40 40];[40 40 40]]" > /tmp/scene-refused.txt 2>&1
rc=$?
[ $rc = 2 ] && grep -q "outside the allowed range" /tmp/scene-refused.txt && [ "$(gtd)" = "$before" ] \
    && ok "a 40 dB table from the classifier is refused by /dev/mha (EPERM), openMHA's program unchanged" \
    || bad "out-of-range table: status $rc, $(cat /tmp/scene-refused.txt), table $(gtd)"
on -u 1503:1503 /data/mhatalk -P 33337 "$G=[[40 40 40];[40 40 40];[40 40 40];[40 40 40]]" >/dev/null 2>&1
[ "$(gtd)" = "$before" ] && ok "hearing-scene's user cannot go around /dev/mha to openMHA's port" || bad "direct port write as 1503 changed $G"
f0=$(gs fallback); z0=$(gs silent_blocks); sp=$(pids hearing-scene)
slay -s KILL hearing-scene >/dev/null; sleep 3
[ "$(gs silent_blocks)" = "$z0" ] && [ $(( $(gs fallback) - f0 )) -le 3 ] && processing && [ -n "$(pids hearing-scene)" ] && [ "$(pids hearing-scene)" != "$sp" ] \
    && ok "a crash of hearing-scene costs the sound nothing ($(( $(gs fallback) - f0 )) fallback blocks in 3 s), SLM restarted it" \
    || bad "hearing-scene crash: fallback $f0 -> $(gs fallback), silent $z0 -> $(gs silent_blocks), pid $sp -> $(pids hearing-scene)"
$H auto off >/dev/null; sleep 1.2
[ "$(ss state)" = off ] && ok "hearing auto off: it stops changing the program" || bad "hearing auto off: state $(ss state)"
$H | grep -q "scene     sounds like" && ok "hearing status shows what the classifier hears" || bad "hearing status scene line"
$H program everyday >/dev/null
[ $auto_was = on ] && rm -f $SOFF || : > $SOFF

echo "-- hearing-panel: the web page is one more client of /dev/mha"
# Its API on 127.0.0.1:8080 with the target's own curl. The panel has no privilege: what it may change is
# what /dev/mha allows any writer.
api() { curl -s -m 5 -H "X-Hearing-Panel: 1" "$@" 2>/dev/null; }
i=0; while [ $i -lt 40 ] && ! api -o /dev/null http://127.0.0.1:8080/api/state; do sleep 0.5; i=$((i+1)); done
[ "$(pidin -p hearing-panel -F '%U' 2>/dev/null | tail -1 | tr -d ' ')" = 1504 ] \
    && ok "hearing-panel runs as its own user (1504)" || bad "hearing-panel uid $(pidin -p hearing-panel -F '%U' | tail -1)"
pr=$(pidin -p hearing-panel -F '%p' 2>/dev/null | tail -1 | tr -d ' ')
[ "${pr%[a-z]}" = 10 ] && ok "hearing-panel runs at priority 10, below everything in the audio path" || bad "hearing-panel priority $pr"
st=$(api http://127.0.0.1:8080/api/state)
echo "$st" | grep -q '"mode":"processing"' && echo "$st" | grep -q '"mha_reachable":true' && echo "$st" | grep -q '"uid":1500' \
    && ok "GET /api/state: the guard's status, openMHA's values through /dev/mha and the chain's processes" \
    || bad "api/state: $(echo "$st" | head -c 300)"
api http://127.0.0.1:8080/ | grep -q '<title>Hearing-loss processing on QNX (demo)</title>' && ok "GET /: the page" || bad "GET / did not return the page"
r=$(curl -s -m 5 -X POST -d db=-19 http://127.0.0.1:8080/api/volume 2>/dev/null)
r2=$(api -H "Host: evil.example:8080" http://127.0.0.1:8080/api/state)
case "$r$r2" in *'"ok"'*|*'"guard"'*) bad "a request another site could make was served: $r $r2" ;;
    *) ok "a POST without the panel's header, and a request for another host name, are refused (another web site cannot use the panel)" ;; esac
before=$(gtd)
r=$(api -X POST -d x=1 http://127.0.0.1:8080/api/unsafe)
echo "$r" | grep -q '"ok":false' && echo "$r" | grep -q "outside the allowed range" && [ "$(gtd)" = "$before" ] \
    && ok "a 40 dB table through the panel is refused by /dev/mha, and the refusal is shown word for word" \
    || bad "unsafe through the panel: $r, table $(gtd)"
v0=$(value $V | tr -s ' ')
r=$(api -X POST -d db=-19 http://127.0.0.1:8080/api/volume)
echo "$r" | grep -q '"ok":true' && [ "$(value $V | tr -s ' ')" = "[-19 -19]" ] \
    && ok "a volume within the fitted range through the panel is applied (-19 dB)" || bad "volume through the panel: $r, $(value $V)"
r=$(api -X POST -d db=6 http://127.0.0.1:8080/api/volume)
echo "$r" | grep -q '"ok":false' && [ "$(value $V | tr -s ' ')" = "[-19 -19]" ] \
    && ok "+6 dB through the panel is refused (above the fitted 0 dB)" || bad "volume +6 through the panel: $r"
api -X POST -d "db=$(echo "$v0" | sed 's/^\[\(-*[0-9]*\).*/\1/')" http://127.0.0.1:8080/api/volume >/dev/null
on -u 1504:1504 cat /data/var/run/hearing/control.token >/dev/null 2>&1 \
    && bad "the panel's user can read openMHA's control token" || ok "the panel's user cannot read openMHA's control token"
on -u 1504:1504 /data/mhatalk -P 33337 "$G=[[40 40 40];[40 40 40];[40 40 40];[40 40 40]]" >/dev/null 2>&1
[ "$(gtd)" = "$before" ] && ok "the panel's user cannot go around /dev/mha to openMHA's port" || bad "direct port write as 1504 changed $G"
f0=$(gs fallback); z0=$(gs silent_blocks); pp=$(pids hearing-panel)
slay -s KILL hearing-panel >/dev/null; sleep 3
[ "$(gs silent_blocks)" = "$z0" ] && [ $(( $(gs fallback) - f0 )) -le 3 ] && processing && [ -n "$(pids hearing-panel)" ] && [ "$(pids hearing-panel)" != "$pp" ] \
    && ok "a crash of hearing-panel costs the sound nothing ($(( $(gs fallback) - f0 )) fallback blocks in 3 s), SLM restarted it" \
    || bad "hearing-panel crash: fallback $f0 -> $(gs fallback), silent $z0 -> $(gs silent_blocks), pid $pp -> $(pids hearing-panel)"

echo "-- files the chain believes: no other user can rewrite them"
# The panel and these tests read the guard's and the classifier's status; a restarted openMHA loads the
# kept settings; mha-resmgr replays user.state at its start. Each is written by its owner (or root) only.
for f in /tmp/hearing-guard.status /tmp/hearing-scene.status /data/var/hearing/user.state \
         /data/var/run/hearing-kept/a.cfg /data/var/run/hearing-kept/b.cfg /tmp/hearing-boot-steps.log /tmp/slm.log; do
    m=$(ls -ln $f 2>/dev/null | awk '{print $1}')
    case $m in
    "") bad "$f is missing" ;;
    ?????w*|????????w*) bad "$f is writable by other users ($m)" ;;
    *) ok "$f: $m, written by its owner only" ;;
    esac
done
# The settings each openMHA restarts with were checked by mha-resmgr's rules: the other openMHA (the same
# user) must not be able to change them between the check and the read.
K=/data/var/run/hearing-kept
on -u 1500:1500 sh -c ": < $K/a.cfg && : < $K/b.cfg" 2>/dev/null \
    && ok "openMHA's user can read the settings it restarts with" || bad "openMHA's user cannot read $K"
on -u 1500:1500 sh -c "echo 'mha.mhachain.volume.gains=[30 30]' >> $K/b.cfg" 2>/dev/null \
    && bad "openMHA's user can change the settings the other openMHA restarts with" \
    || ok "openMHA's user cannot change the settings the other openMHA restarts with"
on -u 1500:1500 sh -c ": > $K/c.cfg" 2>/dev/null \
    && bad "openMHA's user can put a file beside the kept settings" || ok "openMHA's user cannot put a file beside them"

echo "summary: $pass passed, $fail failed"
