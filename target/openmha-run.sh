#!/bin/sh
# openmha-run.sh: SLM component for openMHA. Sets the environment, then exec's mha so SLM watches the
# mha process itself. The control port listens on 127.0.0.1 only: settings arrive through /dev/mha.
. /data/openmha/env.sh
export LD_LIBRARY_PATH=/data/openmha/lib:/data/snd/lib:/data/snd/dll:$LD_LIBRARY_PATH
exec /data/openmha/bin/mha --interface=127.0.0.1 --port=33337 "?read:/data/hearing-live.cfg" cmd=start
