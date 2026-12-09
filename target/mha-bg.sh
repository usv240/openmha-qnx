#!/bin/sh
# Starts openMHA in the background on the QNX VM with config $1, TCP control on port 33337.
. /data/openmha/env.sh
export LD_LIBRARY_PATH=/data/snd/lib:/data/snd/dll:$LD_LIBRARY_PATH
slay -f mha 2>/dev/null; sleep 1
sed -i 's/\r$//' "$1"
nohup mha --interface=0.0.0.0 --port=33337 "?read:$1" cmd=start > /tmp/mha-bg.log 2>&1 &
sleep 3; pidin -p mha | tail -n +2 | head -3
