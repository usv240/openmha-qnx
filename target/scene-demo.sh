#!/bin/sh
# scene-demo.sh: a minute through five places played through the running chain, with hearing-scene
# choosing the program as it goes. Usage: sh scene-demo.sh [input.raw, default /data/day.raw]. Needs the
# chain from hearing-up.sh. scene/plot-day.py turns the records into a picture.
#
# /data/day.raw (scene/make-day.py): a quiet room, a conversation, a cafeteria, music, a conversation
# again, from a voice the classifier was not trained on. hearing-guard plays it in place of the
# microphone (-t file:) and records every block it sends to io-snd (-o /tmp/guard-out.bin). Every 0.5 s
# the classifier's status goes to /tmp/scene-timeline.txt: what it hears, and the program openMHA runs,
# read back through /dev/mha.
#
# At the end the classifier is made to propose a compression table above the fitted limit (as a corrupted
# model or table would): /dev/mha refuses it, and the program in openMHA does not change.
IN=${1:-/data/day.raw}
[ -r "$IN" ] || { echo "no $IN"; exit 1; }
G=mha.mhachain.overlapadd.mhachain.dc.gtdata
program() { { echo "$G?val" >&3; cat <&3; } 3<>/dev/mha | grep -v '^(MHA' | tail -1; }
waitfor /dev/mha 30 >/dev/null 2>&1
rm -f /tmp/hearing-scene.off /tmp/guard-out.bin /tmp/scene-timeline.txt
/data/hearing program everyday >/dev/null
echo "GUARD_TEST=\"-t file:$IN -o /tmp/guard-out.bin\"" > /tmp/guard-test.env
slay -s KILL hearing-guard >/dev/null
slay -s KILL hearing-scene >/dev/null   # restarted by SLM with no memory of the hand-set program
rm -f /tmp/hearing-scene.status         # so the timeline has only the new one's
secs=$(( $(ls -l "$IN" | awk '{print $5}') / 192000 ))
echo "playing $IN ($secs s) in place of the microphone"
end=$(( $(date +%s) + secs ))
while [ "$(date +%s)" -lt $end ]; do
    [ -r /tmp/hearing-scene.status ] && echo "$(date +%s.%N) $(tr '\n' ' ' < /tmp/hearing-scene.status)" >> /tmp/scene-timeline.txt
    sleep 0.5
done
grep -E "scene |refused|wearer" /tmp/hearing-scene.log | tail -8
before=$(program)
echo "the classifier proposes 40 dB of gain for 'noisy' (the fitted limit is 30 dB):"
on -u 1503:1503 /data/hearing-scene -1 noisy -P "noisy=[[40 40 40];[40 40 40];[40 40 40];[40 40 40]]"
echo "refused with status $?; the program in openMHA is still: $(program)"
[ -n "$before" ] && echo "(before: $before)"
echo "record: $(ls -l /tmp/guard-out.bin | awk '{print $5}') bytes"
rm -f /tmp/guard-test.env; slay -s KILL hearing-guard >/dev/null; sleep 3   # back to the microphone
waitfor /dev/mha 30 >/dev/null 2>&1 && echo "hearing chain back on the microphone"
