#!/bin/sh
# hearing-scene-run.sh: SLM component for hearing-scene, the acoustic-scene classifier (scene/).
#
# It runs as its own user, 1503, at priority 8 (below the shell's 10 and far below the audio chain's
# SCHED_FIFO 50-60), so it only ever gets the CPU the hearing chain leaves over. It maps hearing-guard's
# input blocks read-only (/dev/shmem/hearing-input, mode 0644, used only if the guard's user, 1501, owns
# it), and its only way to change anything is writing a program to /dev/mha, where mha-resmgr checks it
# against the fitted limits like any other writer's. It holds no openMHA token. "hearing auto off" stops
# it changing programs.
exec on -u 1503:1503 -p 8 /data/hearing-scene -u 1501
