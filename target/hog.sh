#!/bin/sh
# hog.sh <count> <priority> <seconds>: start <count> CPU hogs at the given priority (round robin) for <seconds>.
i=0; while [ $i -lt $1 ]; do on -p $2r /data/hog $3 </dev/null >/dev/null 2>&1 & i=$((i+1)); done
