#!/bin/sh
# live-demo.sh: the hearing chain on a real microphone and headphones, with faults made on cue, for a live
# demo or the video. Boot the normal image with  run-qemu.ps1 -Audio dsound  (the Windows microphone and
# speakers) and WEAR HEADPHONES: on speakers the microphone hears its own output and it howls.
#
#   sh /data/live-demo.sh guard     the chain as shipped: the guard owns the sound device, two openMHAs
#   sh /data/live-demo.sh noguard   the same openMHA settings straight on the sound card (MHAIOalsa), with
#                                   QNX's launcher (SLM, restart at once) as the only repair, as before the guard
#   sh /data/live-demo.sh back      the normal chain again (hearing-up.sh)
# Add "auto" (sh live-demo.sh guard auto) to make the faults by themselves, for a speaker who has no hand
# free: the openMHA being heard is killed about 10 s after the start, and both openMHAs during a seat-belt
# chime at about 28 s (in noguard mode, two single kills); it ends at 38 s.
# Every fault is announced with a countdown (3, 2, 1, now) so the speaker can time the sentence.
# WAIT=n (default 16) caps the seconds spent waiting for a whole played second after a fault; on a slow
# host a smaller cap keeps the faults on time (the guard's own counts do not depend on it).
#
# Then type a key and Enter (Enter alone = k):
#   k  kill -9 the openMHA being heard        b  kill -9 both openMHAs (guard mode)
#   s  SIGSTOP the openMHA being heard (a hang; guard mode)
#   c  kill -9 both openMHAs while the car sends a seat-belt chime (guard mode)
#   q  end, and print what each fault cost
# After each fault the script prints the audio the sound card did not play around it (the virtio driver's own
# byte counter against wall time, the meter of recovery-time.sh), and in guard mode what the guard played
# instead (the standby, its own fallback, or silence). Guard mode also records every block the guard sent
# to the speaker (/dev/shmem/guard-out.bin, fetched and played back by host/listen.py), so the sound of the
# video can be QNX's own output rather than a recording of the room. The record is kept in RAM (about 23 MB
# a minute): /tmp is on the disk, and writing 384 KB/s through QEMU's emulated IDE disk made the guard late.
export LD_LIBRARY_PATH=/data/snd/lib:/data/snd/dll:/data/slm/lib:$LD_LIBRARY_PATH
RATE=192000   # bytes per second at the card: 48 kHz, 2 channels, 16 bit
LOG=/tmp/live-demo.txt
played() { /data/snd/vsnd/vsnd-info 2>/dev/null | sed -n 's/.*bytes_submitted=\([0-9]*\).*/\1/p'; }
gs() { sed -n "s/^$1 //p" /tmp/hearing-guard.status 2>/dev/null; }
pid() { pidin -F '%a %N' 2>/dev/null | awk -v n="$1" '$2 == n { print $1; exit }'; }
now() { date +%s.%N; }
stamp() { a=$(now); b=$(played); c=$(now); echo "$a $c $b" | awk '{printf "%.4f %s", ($1 + $2) / 2, $3}'; }
missing() { echo "$1 $2" | awk -v r=$RATE '{m = (($3 - $1) * r - ($4 - $2)) / r * 1000; printf "%.0f", m < 0 ? 0 : m}'; }
say() { echo "$*"; echo "$*" >> $LOG; }
both() { i=0; while [ "$(gs openmha_connected)" != 2 ] && [ $i -lt 40 ]; do sleep 0.5; i=$((i+1)); done; }
MODE=$1; AUTO=$2; T0=

stop_all() { slay -f slm hearing-panel hearing-scene mha-resmgr mha mha-b hearing-guard io-snd 2>/dev/null; sleep 1; }

# Before any fault the chain is whole again and has run 3 s: a key typed while the last fault was still
# being measured waits for that, so no fault lands on an openMHA that has only just restarted.
settle() {
    [ $MODE = guard ] && both
    if [ "$1" = "no fault" ]; then sleep 3; return; fi
    for n in 3 2 1; do echo "   $n"; sleep 1; done
    echo "   now: $1"
}

# A fault and its cost. $1 = what was done ("no fault" measures the meter's own noise). The meter reads the
# card's counter just before the fault, 4 s after it, and then once a second until a whole second has
# played (at most 20 s), so a gap that has not ended yet is never under-counted. It reads seldom on purpose:
# every reading starts processes, and on QEMU a poll every 0.1 s slows the very restarts it times.
fault() {
    settle "$1"
    fb0=$(gs fallback); cv0=$(gs covered_by_standby); sl0=$(gs silent_blocks)
    s0=$(stamp); t=$(echo "$T0 $(now)" | awk '{printf "%.1f", $2 - $1}')
    echo "$(now) $1" >> /tmp/guard-faults.txt
    case $1 in
        "kill -9 the openMHA being heard") if [ $MODE = guard ]; then kill -9 $(gs client_pid); else slay -s KILL mha; fi ;;
        "kill -9 both openMHAs") slay -s KILL mha mha-b ;;
        "SIGSTOP the openMHA being heard") kill -STOP $(gs client_pid) ;;
        "kill -9 both openMHAs during a seat-belt chime")
            slay -s KILL mha mha-b; on -u 1505:1505 /data/hearing-alert -r 4 ;;
    esac >/dev/null 2>&1
    sleep 4; last=$(stamp); i=0
    while [ $i -lt ${WAIT:-16} ]; do
        sleep 1; i=$((i+1)); cur=$(stamp)
        [ "$(missing "$last" "$cur")" -lt 50 ] && break
        last=$cur
    done
    last=$cur
    m=$(missing "$s0" "$last")
    if [ $MODE = guard ]; then
        both
        say "t=$t s  $1: audio not played ${m} ms; the guard played the standby for $(( $(gs covered_by_standby) - cv0 )) blocks, its own fallback for $(( $(gs fallback) - fb0 )), silence for $(( $(gs silent_blocks) - sl0 ))"
    else
        say "t=$t s  $1: audio not played ${m} ms"
    fi
    [ "$AUTO" = auto ] || echo "ready"
}

keys() {
    T0=$(now); rm -f /tmp/guard-faults.txt
    fault "no fault"   # the meter's noise, to read the faults against
    if [ "$AUTO" = auto ]; then
        say "automatic faults at about 10 s and 28 s; talk now"
        while [ "$(echo "$T0 $(now)" | awk '{print int($2 - $1)}')" -lt 7 ]; do sleep 0.2; done
        fault "kill -9 the openMHA being heard"
        while [ "$(echo "$T0 $(now)" | awk '{print int($2 - $1)}')" -lt 25 ]; do sleep 0.2; done
        if [ $MODE = guard ]; then fault "kill -9 both openMHAs during a seat-belt chime"
        else fault "kill -9 the openMHA being heard"; fi
        while [ "$(echo "$T0 $(now)" | awk '{print int($2 - $1)}')" -lt 38 ]; do sleep 0.2; done
        return
    fi
    echo "ready: k (or Enter) kills the openMHA you hear, b both, c both during a chime, s hangs it, q ends"
    while read k; do
        case ${k:-k} in
            k) fault "kill -9 the openMHA being heard" ;;
            b) [ $MODE = guard ] && fault "kill -9 both openMHAs" || echo "noguard has one openMHA: use k" ;;
            s) [ $MODE = guard ] && fault "SIGSTOP the openMHA being heard" || echo "noguard: use k" ;;
            c) [ $MODE = guard ] && fault "kill -9 both openMHAs during a seat-belt chime" || echo "noguard: use k" ;;
            q) break ;;
            *) echo "k, b, c, s or q" ;;
        esac
    done
}

case $MODE in
guard)
    [ -e /dev/mha ] || sh /data/hearing-up.sh >/dev/null 2>&1
    waitfor /dev/mha 30 >/dev/null 2>&1 || { echo "the hearing chain is not up"; exit 1; }
    : > $LOG; say "live demo, guard mode, $(date)"
    # The guard keeps the microphone (no -t) and records what it plays; SLM restarts it with this.
    (umask 022; echo 'GUARD_TEST="-o /dev/shmem/guard-out.bin"' > /tmp/guard-test.env)
    rm -f /dev/shmem/guard-out.bin
    slay -s KILL hearing-guard >/dev/null 2>&1; sleep 2; both
    say "the guard is playing openMHA $( [ "$(gs client_pid)" = "$(pid mha)" ] && echo A || echo B ) on the microphone; panel: http://127.0.0.1:8080"
    keys
    say "totals: standby $(gs covered_by_standby) blocks, fallback $(gs fallback), silent $(gs silent_blocks); record /dev/shmem/guard-out.bin, $(ls -l /dev/shmem/guard-out.bin 2>/dev/null | awk '{print $5}') bytes"
    # Stop recording and go back to the plain microphone guard. The record stays in RAM for listen.py.
    rm -f /tmp/guard-test.env; slay -s KILL hearing-guard >/dev/null 2>&1
    ;;
noguard)
    stop_all
    : > $LOG; say "live demo, no guard: openMHA on the sound card, SLM restarts it at once, $(date)"
    # The live settings with openMHA's own sound IO in place of the guard. The output ceiling stays in
    # openMHA's calibration stage (0.2 full scale), so the headphones are protected as in guard mode.
    awk '/^iolib = MHAIOqnxmsg/ { print "iolib = MHAIOalsa"; next }
         /^io.name = hearing-guard/ { print "io.in.device = default"; print "io.out.device = default"
                                      print "io.format = S16_LE"; print "io.link = no"; next }
         { print }' /data/hearing-live.cfg > /tmp/noguard.cfg
    grep -q '^iolib = MHAIOalsa' /tmp/noguard.cfg || { echo "could not make /tmp/noguard.cfg"; exit 1; }
    cat > /tmp/noguard-mha.sh <<'EOF'
. /data/openmha/env.sh
export LD_LIBRARY_PATH=/data/openmha/lib:/data/snd/lib:/data/snd/dll:$LD_LIBRARY_PATH
exec on -u 1500:1500 /data/openmha/bin/mha --interface=127.0.0.1 --port=33337 "?read:/tmp/noguard.cfg" cmd=start
EOF
    cat > /tmp/slm-noguard.xml <<'EOF'
<SLM:system>
  <SLM:component name="io-snd">
    <SLM:command>/bin/sh</SLM:command>
    <SLM:args>/data/io-snd-run.sh</SLM:args>
    <SLM:stdout iomode="a">/tmp/io-snd.log</SLM:stdout>
    <SLM:stderr iomode="a">/tmp/io-snd.log</SLM:stderr>
    <SLM:waitfor wait="pathname" polltime="100:10000">/dev/snd/pcmC0D1c</SLM:waitfor>
    <SLM:repair backoff="0">restart</SLM:repair>
  </SLM:component>
  <SLM:component name="openmha">
    <SLM:command>/bin/sh</SLM:command>
    <SLM:args>/tmp/noguard-mha.sh</SLM:args>
    <SLM:depend>io-snd</SLM:depend>
    <SLM:stdout iomode="a">/tmp/mha.log</SLM:stdout>
    <SLM:stderr iomode="a">/tmp/mha.log</SLM:stderr>
    <SLM:repair backoff="0">restart</SLM:repair>
  </SLM:component>
</SLM:system>
EOF
    /data/slm/slm -V -v -R 10/min /tmp/slm-noguard.xml </dev/null >/tmp/slm.log 2>&1 &
    # Up when openMHA runs and the card's counter grows (at most 30 s).
    i=0; a=$(played)
    while [ $i -lt 60 ]; do
        sleep 0.5; i=$((i+1)); b=$(played)
        [ -n "$a" ] && [ -n "$b" ] && [ "$b" -gt "$a" ] && [ -n "$(pid mha)" ] && break
        a=$b
    done
    [ -n "$(pid mha)" ] || { echo "openMHA did not start; see /tmp/mha.log /tmp/slm.log"; exit 1; }
    say "openMHA is on the sound card, no guard"
    keys
    say "back to the normal chain with: sh /data/live-demo.sh back"
    ;;
back)
    rm -f /tmp/guard-test.env; stop_all
    sh /data/hearing-up.sh | grep -E '^hearing chain'
    ;;
*)
    awk 'NR > 1 && !/^#/ { exit } NR > 1 { sub(/^# ?/, ""); print }' $0; exit 1 ;;
esac
exit 0
