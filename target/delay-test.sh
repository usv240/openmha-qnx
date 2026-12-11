#!/bin/sh
# delay-test.sh: the delay from microphone to speaker through the running hearing chain, measured by
# hearing-guard. Usage: sh delay-test.sh [seconds, default 20] [more guard flags, e.g. "-q 1"].
# Needs the chain from hearing-up.sh.
# The guard is restarted with clicks in place of the microphone (-t click: one sample at -6 dB full scale
# every 64 blocks) and adds up, for a sound at the start of a block:
#   capture backlog    audio already waiting in the capture buffer when the guard reads a block
#   answer             the guard's time from reading a block to writing the result (openMHA's turn included)
#   playback queue     audio queued in front of the block when it is written (snd_pcm_delay)
#   openMHA's delay    from a click in openMHA's input block to the largest sample of its output
#                      (its filterbank's delay; 0 in the fallback)
# The 16 ms of the block itself is not added: the first sample of a block waits for the block, the last
# does not. The normal guard (microphone) is restored at the end.
gs() { sed -n "s/^$1 //p" /tmp/hearing-guard.status 2>/dev/null; }
waitfor /dev/mha 30 >/dev/null 2>&1
echo "GUARD_TEST=\"-t click:-6 $2\"" > /tmp/guard-test.env
slay -s KILL hearing-guard >/dev/null; sleep ${1:-20}
echo "test signal: $(gs test_signal); $(gs blocks) blocks, $(gs processed) from openMHA"
echo "capture backlog $(gs capture_backlog_ms) ms, answer $(gs answer_ms) ms, playback queue $(gs playback_queue_ms) ms" \
     "(averages per block)"
echo "openMHA's delay $(gs openmha_delay_ms) ms (range $(gs openmha_delay_range_ms) ms over $(gs delay_measurements) clicks)"
echo "end to end: $(gs end_to_end_ms) ms"
echo "guard flags: -t click:-6 $2; sound device restarts $(gs device_restarts), fallback blocks $(gs fallback), late blocks $(gs late), silent blocks $(gs silent_blocks)"
rm -f /tmp/guard-test.env; slay -s KILL hearing-guard >/dev/null; sleep 3
