#!/bin/sh
# recovery-time.sh: what the wearer hears when a part of the hearing chain fails, and for how long.
# Usage: sh recovery-time.sh [-t] [rounds]. Needs the chain from hearing-up.sh.
#   -t  restarts hearing-guard with a test tone in place of the microphone (-26 dB RMS, four sines) and a
#       record of every block it plays (/tmp/guard-levels.txt; fault times in /tmp/guard-faults.txt), so
#       the output can be checked for silence, not only for bytes: QEMU's timed audio backend gives the
#       guest a silent microphone. The normal guard is restored at the end.
#       host/plot-levels.py draws the record.
# For each fault:
#   missing    audio that did not play, in ms: over a window from just before the fault to 3 s after
#              recovery, the bytes the virtio driver played (its own counter, so independent of the parts
#              under test) against 48 kHz x 2 ch x 2 bytes of wall time. A run with no fault first shows
#              the error of this method (the counter is read by a separate program, ~0.15 s each).
#   fallback   how long hearing-guard played the input itself (unprocessed, limited) before openMHA's
#              output was back. Counted by the guard in 16 ms blocks, so exact to one block.
#   standby    blocks the active openMHA missed and the hot standby's output was played instead, and
#              when both openMHAs were serving the guard again.
#   openMHA    whether openMHA had to restart (it reconnects to a restarted guard instead).
#   /dev/mha   when the control path is back, if it went away (the manager reconnects by itself now, so
#              it should stay up).
#   silent     (-t) blocks the guard played silent although its input was not (guard_dsp.h: output more
#              than 40 dB below the input). A gap in the device (guard or io-snd restart) is not a block:
#              it shows as missing audio, and as missing time in the level record.
export LD_LIBRARY_PATH=/data/snd/lib:/data/snd/dll:$LD_LIBRARY_PATH
played() { /data/snd/vsnd/vsnd-info 2>/dev/null | sed -n 's/.*bytes_submitted=\([0-9]*\).*/\1/p'; }
pid() { pidin -F '%a %N' 2>/dev/null | awk -v n="$1" '$2 == n { print $1; exit }'; }
gs() { sed -n "s/^$1 //p" /tmp/hearing-guard.status 2>/dev/null; }
now() { date +%s.%N; }
RATE=192000 # bytes per second: 48 kHz, 2 channels, 16 bit
# stamp: "time bytes", the time taken half-way through reading the counter
stamp() { a=$(now); b=$(played); c=$(now); echo "$a $c $b" | awk '{printf "%.4f %s", ($1 + $2) / 2, $3}'; }
# missing <stamp before> <stamp after>: ms of audio not played in between
missing() { echo "$1 $2" | awk -v r=$RATE '{printf "%.0f", (($3 - $1) * r - ($4 - $2)) / r * 1000}'; }
since() { echo "$1 $(now)" | awk '{printf "%.1f", $2 - $1}'; }

measure() { # $1 = label, $2 = signal, $3 = process name(s)
    waitfor /dev/mha 30 >/dev/null 2>&1; sleep 4
    i=0; while [ "$(gs openmha_connected)" != 2 ] && [ $i -lt 100 ]; do sleep 0.1; i=$((i+1)); done
    m0=$(pid mha); mb0=$(pid mha-b); g0=$(pid hearing-guard); fb0=$(gs fallback); k0=$(gs watchdog_kills); last=$(played)
    sl0=$(gs silent_blocks); cv0=$(gs covered_by_standby)
    s0=$(stamp); t0=$(now); echo "$t0 $1" >> /tmp/guard-faults.txt; slay -s $2 $3 >/dev/null
    stopped=""; ta=""; tp=""; td=""; gone=""; down=""; tr=""
    while :; do
        el=$(since $t0)
        [ "${el%.*}" -ge 60 ] && { echo "$1: not recovered after 60 s"; return; }
        b=$(played)
        if [ -n "$b" ] && [ -n "$last" ] && [ "$b" -gt "$last" ]; then
            [ -n "$stopped" ] && [ -z "$ta" ] && ta=$el
        elif [ -z "$ta" ]; then
            stopped=1
        fi
        [ -n "$b" ] && last=$b
        [ -e /dev/mha ] || gone=1
        [ -z "$td" ] && [ -n "$gone" ] && [ -e /dev/mha ] && td=$el
        g=$(pid hearing-guard); c=$(gs openmha_connected); md=$(gs mode)
        # A fallback after an earlier "processing" means the output was not back yet: with "both
        # openMHAs", slay can kill one a moment before the other, and the standby covers a block in
        # between. Only a processing that lasts counts.
        [ "$md" = fallback ] && [ "$tp" != 0.0 ] && tp=""
        if [ -z "$tp" ] && [ "$md" = processing ]; then
            # openMHA's output is playing again: through a new guard, or after a fallback of this one;
            # or it never stopped (the standby covered) and the failed openMHA has been replaced
            if [ -n "$g" ] && [ "$g" != "$g0" ]; then tp=$el
            elif [ "$(gs fallback)" -gt "$fb0" ]; then tp=$el
            elif [ "$(pid mha)" != "$m0" ] || [ "$(pid mha-b)" != "$mb0" ]; then tp=0.0; fi
        fi
        # Redundancy: both openMHAs serving the guard again after one (or the guard) went away
        [ "$c" != 2 ] && down=1
        [ -z "$tr" ] && [ -n "$down" ] && [ "$c" = 2 ] && tr=$el
        [ -n "$tp" ] && { [ -z "$down" ] || [ -n "$tr" ]; } && { [ -z "$gone" ] || [ -n "$td" ]; } \
            && { [ -z "$stopped" ] || [ -n "$ta" ]; } && break
        sleep 0.1
    done
    sleep 3; s1=$(stamp)
    if [ "${s1#* }" -lt "${s0#* }" ]; then
        # io-snd restarted, and the driver's counter with it: only the poll can say when sound was back.
        s="silent until ${ta} s (driver restarted; poll resolution ~0.3 s)"
    else
        s="missing $(missing "$s0" "$s1") ms"
    fi
    # Blocks the guard played from its fallback in this window (a restarted guard counts from 0).
    [ "$(pid hearing-guard)" = "$g0" ] && fb=$(( $(gs fallback) - fb0 )) || fb=$(gs fallback)
    [ "$(pid hearing-guard)" = "$g0" ] && sl=$(( $(gs silent_blocks) - sl0 )) || sl=$(gs silent_blocks)
    [ -n "$TEST" ] && sl="; silent blocks $sl" || sl=""
    [ "$(pid hearing-guard)" = "$g0" ] && cv=$(( $(gs covered_by_standby) - cv0 )) || cv=0
    if [ "$(pid mha)" = "$m0" ] && [ "$(pid mha-b)" = "$mb0" ]; then m="openMHA kept running"
    else m="openMHA restarted"; fi
    [ -n "$gone" ] && m="$m, /dev/mha back after ${td} s" || m="$m, /dev/mha stayed up"
    [ -n "$tr" ] && m="$m; both openMHAs serving again after ${tr} s"
    w=""; [ "$(gs watchdog_kills)" != "$k0" ] && [ "$(pid hearing-guard)" = "$g0" ] && w=", stopped by the guard's watchdog"
    echo "$1: $s; unprocessed (fallback) $(( fb * 16 )) ms, standby covered $cv block(s), openMHA output at ${tp} s; $m$w$sl"
}

TEST=""; [ "$1" = -t ] && { TEST=1; shift; }
if [ -n "$TEST" ]; then
    echo 'GUARD_TEST="-t tone:-26 -r /tmp/guard-levels.txt"' > /tmp/guard-test.env
    rm -f /tmp/guard-levels.txt /tmp/guard-faults.txt
    slay -s KILL hearing-guard >/dev/null; sleep 3   # SLM restarts it with the test signal
    echo "test signal: $(gs test_signal), level record /tmp/guard-levels.txt"
fi
waitfor /dev/mha 30 >/dev/null 2>&1; sleep 2
for i in 1 2 3; do s0=$(stamp); sleep 6; s1=$(stamp); echo "no fault, 6 s: missing $(missing "$s0" "$s1") ms"; done
# Killing mha-resmgr must not touch audio: the counter keeps growing during its restart.
a=$(played); slay -s KILL mha-resmgr >/dev/null; sleep 1; b=$(played); sleep 1; c=$(played)
[ "$b" -gt "$a" ] && [ "$c" -gt "$b" ] && echo "kill -9 mha-resmgr: sound never stopped ($a -> $b -> $c bytes)" \
    || echo "kill -9 mha-resmgr: audio stopped ($a $b $c)"
for r in $(seq 1 ${1:-3}); do
    measure "kill -9 openMHA A" KILL mha
    measure "SIGSTOP openMHA A (hang)" STOP mha
    measure "kill -9 openMHA B" KILL mha-b
    measure "kill -9 both openMHAs" KILL "mha mha-b"
    measure "kill -9 hearing-guard" KILL hearing-guard
    measure "SIGABRT io-snd" ABRT io-snd
done
if [ -n "$TEST" ]; then
    sleep 3
    awk '!/^#/ { n++; if ($3 == "F") f++ } END { printf "level record: %d blocks, %d from the fallback\n", n, f }' /tmp/guard-levels.txt
    rm -f /tmp/guard-test.env; slay -s KILL hearing-guard >/dev/null; sleep 3   # back to the microphone
fi
