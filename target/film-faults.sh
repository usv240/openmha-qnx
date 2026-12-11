#!/bin/sh
# Faults for the Lab-tab film, at fixed times after start (the film starts ~4 s before this).
# Prints each fault with its time so captions can be matched to frames.
gs() { sed -n "s/^$1 //p" /tmp/hearing-guard.status 2>/dev/null; }
both() { i=0; while [ "$(gs openmha_connected)" != 2 ] && [ $i -lt 150 ]; do sleep 0.1; i=$((i+1)); done; }
T0=$(date +%s)
at() { while [ $(( $(date +%s) - T0 )) -lt $1 ]; do sleep 0.2; done; echo "t=$1 $2"; }
at 8 "kill -9 the openMHA being played"
kill -9 $(gs client_pid)
at 22 "hang the openMHA being played (SIGSTOP)"
kill -STOP $(gs client_pid)
at 36 "kill -9 both openMHAs, and the car sends a seat-belt chime"
slay -s KILL mha mha-b >/dev/null 2>&1; on -u 1505:1505 /data/hearing-alert -r 4 >/dev/null 2>&1
at 52 "done"
both
echo "fallback $(gs fallback) covered $(gs covered_by_standby) silent $(gs silent_blocks) alerts $(gs alerts)"
