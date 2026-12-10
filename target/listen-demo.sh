#!/bin/sh
# listen-demo.sh: speech through the running hearing chain while parts of it are killed, recorded so that
# it can be listened to. Usage: sh listen-demo.sh [input.raw, default /data/speech.raw]. Needs the chain
# from hearing-up.sh. host/listen.py fetches the record and turns it into a WAV file and a spectrogram.
#
# hearing-guard is restarted with the file in place of the microphone (-t file:) and records every block
# it sends to io-snd (-o /tmp/guard-out.bin: time, source, samples). Faults, about 6 s apart:
#   kill -9 openMHA A        the standby (B) is played from the same block on: nothing to hear
#   kill -9 both openMHAs    the guard plays the input itself, limited and compressed, until one is back
#   SIGSTOP openMHA B        a hang: the other one is played; the guard's watchdog stops the hung one
#   kill -9 hearing-guard    the one part whose crash is silence, until SLM has restarted it
# The fault times go to /tmp/guard-faults.txt. The normal guard (microphone) is restored at the end.
IN=${1:-/data/speech.raw}
[ -r "$IN" ] || { echo "no $IN"; exit 1; }
gs() { sed -n "s/^$1 //p" /tmp/hearing-guard.status 2>/dev/null; }
both() { i=0; while [ "$(gs openmha_connected)" != 2 ] && [ $i -lt 100 ]; do sleep 0.1; i=$((i+1)); done; }
fault() { echo "$(date +%s.%N) $1" >> /tmp/guard-faults.txt; echo "$1"; }
waitfor /dev/mha 30 >/dev/null 2>&1
echo "GUARD_TEST=\"-t file:$IN -o /tmp/guard-out.bin -r /tmp/guard-levels.txt\"" > /tmp/guard-test.env
rm -f /tmp/guard-out.bin /tmp/guard-levels.txt /tmp/guard-faults.txt
slay -s KILL hearing-guard >/dev/null; sleep 3; both; sleep 3
fault "kill -9 openMHA A";     slay -s KILL mha >/dev/null;        sleep 6; both
fault "kill -9 both openMHAs"; slay -s KILL mha mha-b >/dev/null;  sleep 7; both
fault "SIGSTOP openMHA B";     slay -s STOP mha-b >/dev/null;      sleep 6; both
fault "kill -9 hearing-guard"; slay -s KILL hearing-guard >/dev/null; sleep 6
echo "record: $(ls -l /tmp/guard-out.bin | awk '{print $5}') bytes"
rm -f /tmp/guard-test.env; slay -s KILL hearing-guard >/dev/null; sleep 3   # back to the microphone
waitfor /dev/mha 30 >/dev/null 2>&1 && echo "hearing chain back on the microphone"
