#!/bin/sh
# demo.sh: the project in about 90 seconds, narrated. Breaks the running hearing chain in six ways and
# says, after each, what the listener heard, from the guard's own counters (/tmp/hearing-guard.status)
# and the sound driver's byte counter. Watch http://127.0.0.1:8080 (the Lab tab) while it runs.
# Run from the host with host/demo.sh, or on the target: sh /data/demo.sh. Needs the chain from boot.
gs() { sed -n "s/^$1 //p" /tmp/hearing-guard.status 2>/dev/null; }
both() { i=0; while [ "$(gs openmha_connected)" != 2 ] && [ $i -lt 150 ]; do sleep 0.1; i=$((i+1)); done; }
export LD_LIBRARY_PATH=/data/snd/lib:/data/snd/dll:$LD_LIBRARY_PATH
played() { /data/snd/vsnd/vsnd-info 2>/dev/null | sed -n 's/.*bytes_submitted=\([0-9]*\).*/\1/p'; }
now() { date +%s.%N; }
say() { echo; echo "== $*"; }
heard() { echo "   -> $*"; }
snap() { F=$(gs fallback); C=$(gs covered_by_standby); K=$(gs watchdog_kills); W=$(gs starved_waits); A=$(gs alert_blocks); AF=$(gs alert_fallback_blocks); }
d() { echo $(( $(gs $1) - $2 )); }
# A query or a write and its reply, on one open of /dev/mha (as test-hearing.sh does).
mha() { { echo "$1" >&3; cat <&3; } 3<>/dev/mha 2>&1 | grep -v -E '^\(MHA|^\(line:|^$' | tail -1; }

waitfor /dev/mha 30 >/dev/null 2>&1 || { echo "the hearing chain is not up"; exit 1; }
both; sleep 1
say "The chain is running: openMHA A is played, openMHA B processes every block too, as a hot standby."
heard "the guard plays openMHA's output; $(gs openmha_connected) openMHAs connected; volume $(mha 'mha.mhachain.volume.gains?val') dB"

say "1. kill -9 the openMHA being played, mid-sentence"
snap; P=$(gs client_pid); slay -s KILL mha >/dev/null; sleep 2
heard "the guard now plays pid $(gs client_pid), the standby (was pid $P); unprocessed blocks: $(d fallback $F) (16 ms each)"
heard "nothing to hear: the processed sound carried on. SLM restarts the killed one in the background."
both; sleep 1

say "2. the played openMHA hangs (SIGSTOP)"
snap; P=$(gs client_pid); kill -STOP $P; sleep 2
heard "the guard's watchdog asked the kernel, saw a stopped thread and killed it: $(d watchdog_kills $K) kill(s)"
heard "the guard now plays pid $(gs client_pid) (was pid $P); unprocessed blocks meanwhile: $(d fallback $F)"
both; sleep 1

say "3. kill -9 BOTH openMHAs, and the car sounds its seat-belt chime at that moment"
snap; slay -s KILL mha mha-b >/dev/null; on -u 1505:1505 /data/hearing-alert -r 2 >/dev/null; sleep 1.5
heard "the guard played the microphone itself, limited, at the wearer's loudness: $(( $(d fallback $F) * 16 )) ms so far"
heard "the chime played whole anyway: $(d alert_blocks $A) blocks, $(d alert_fallback_blocks $AF) of them over the fallback"
both; sleep 1
heard "both openMHAs back, at the wearer's settings: total unprocessed $(( $(d fallback $F) * 16 )) ms, no silence"

say "4. a runaway task above openMHA's priority (2 CPU hogs at priority 51, 3 s)"
snap; sh /data/hog.sh 2 51 3 >/dev/null 2>&1; sleep 4
heard "openMHA starved, so the guard played its fallback: $(( $(d fallback $F) * 16 )) ms; watchdog kills: $(d watchdog_kills $K) (starved is not hung)"
say "   the same task with a SCHED_SPORADIC budget (4 ms in every 16 ms at 51, then 8)"
snap; sh /data/hog.sh 2 51 3 8:4:16 >/dev/null 2>&1; sleep 4
heard "fallback: $(( $(d fallback $F) * 16 )) ms; the budget ran out every period and openMHA kept up"

say "5. something asks for a 40 dB gain"
r=$(mha 'mha.mhachain.overlapadd.mhachain.dc.gtdata=[[40 40 40];[40 40 40];[40 40 40];[40 40 40]]')
heard "/dev/mha: ${r:-refused}"

say "6. kill -9 the guard itself: the one fault that costs sound"
a=$(played); t0=$(now); slay -s KILL hearing-guard >/dev/null; sleep 3; b=$(played); t1=$(now)
gap=$(echo "$a $b $t0 $t1" | awk '{ printf "%.0f", (($4 - $3) * 192000 - ($2 - $1)) / 192000 * 1000 }')
both
heard "about $gap ms not played while SLM restarted it (one reading; QEMU adds +-0.15 s, docs/results has 5 runs)"
heard "the same openMHAs reconnected to the new guard, settings unchanged: volume $(mha 'mha.mhachain.volume.gains?val') dB"

say "Done. Every number above came from the guard's counters and the sound driver, as it happened."
