#!/bin/sh
# Runs openMHA's 00-gain example (WAV in -> gain -> WAV out) on the QNX target.
. /data/openmha/env.sh
cd /data/openmha/examples/00-gain || exit 1
rm -f 1speaker_diffNoise_2ch_OUT.wav
echo "== run =="
start=$(date +%s)
mha "?read:gain_getting_started.cfg" cmd=start cmd=quit > /tmp/mha-run.log 2>&1
rc=$?
end=$(date +%s)
tail -20 /tmp/mha-run.log
echo "mha rc=$rc wall=$((end-start))s"
ls -la *.wav
