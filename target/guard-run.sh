#!/bin/sh
# guard-run.sh: SLM component for hearing-guard, which owns the sound device (see guard/hearing-guard.c).
# The ceiling here (-c) is the same 0.2 full scale as openMHA's output stage, enforced again in a
# process openMHA cannot configure. Only root (uid 0, openMHA's user in this image) may feed it.
export LD_LIBRARY_PATH=/data/snd/lib:/data/snd/dll:$LD_LIBRARY_PATH
exec /data/hearing-guard -c 0.2 -g 0 -d 14 -w 500 -u 0 -p 53 \
    -s /tmp/hearing-guard.status -l /tmp/hearing-guard.log
