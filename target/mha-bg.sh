#!/bin/sh
# Starts openMHA in the background on the QNX VM with config $1, TCP control on port 33337 (no control
# token: this is the measurement set-up that host/measure.py and host/mhactl.py drive over the network).
# It first stops the SLM-supervised hearing chain (hearing-up.sh), which would otherwise restart its own
# openMHA and fight this one for the sound device. hearing-guard is stopped too: these configurations
# (live-sine.cfg) open the device themselves through MHAIOalsa, to measure openMHA's own scheduling.
# io-snd is left running. hearing-up.sh restores the chain.
. /data/openmha/env.sh
export LD_LIBRARY_PATH=/data/snd/lib:/data/snd/dll:$LD_LIBRARY_PATH
slay -f slm mha-resmgr mha hearing-guard 2>/dev/null; sleep 1
sed -i 's/\r$//' "$1"
nohup mha --interface=0.0.0.0 --port=33337 "?read:$1" cmd=start > /tmp/mha-bg.log 2>&1 &
sleep 3; pidin -p mha | tail -n +2 | head -3
