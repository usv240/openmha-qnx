#!/bin/sh
# loopback-run.sh: SLM component for the loopback program (codelab step 6).
# It sets the library path (libasound.so.5 lives in /data/snd/lib), then exec's loopback, so SLM watches
# the loopback process itself (same pid). 0 = run until killed, 50 = SCHED_FIFO priority of the audio thread.
export LD_LIBRARY_PATH=/data/snd/lib:$LD_LIBRARY_PATH
exec /data/loopback 0 50
