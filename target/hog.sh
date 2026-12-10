#!/bin/sh
# hog.sh <count> <priority> <seconds> [sporadic spec]: start <count> CPU hogs at the given priority (round
# robin) for <seconds>. With a spec (low:budget_ms:period_ms, see src/hog.c) each hog runs SCHED_SPORADIC:
# at <priority> only for its budget in each period, at priority <low> otherwise.
i=0; while [ $i -lt $1 ]; do on -p $2r /data/hog $3 $4 </dev/null >/dev/null 2>&1 & i=$((i+1)); done
