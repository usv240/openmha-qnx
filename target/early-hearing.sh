#!/bin/sh
# early-hearing.sh: starts the hearing chain as early in the boot as it can run (early audio).
#
# It is in the IFS (/proc/boot), started in the background by the IFS startup script before the image's
# own startup.sh (scripts/50-image.sh: ifs_start.custom). The chain lives on /data, so it waits for
# /dev/random: the startup starts random right after mounting /system and /data and cleaning /tmp. From
# there hearing-up.sh runs in parallel with the rest of the startup (networking, sshd), instead of after
# it. Only the parts that use TCP (openMHA's control port, /dev/mha's manager, the panel) wait for the
# network stack themselves; io-snd and the guard do not, so the wearer hears sound (the guard's limited
# fallback) before openMHA is up, and processed sound as soon as openMHA delivers.
# The IFS startup runs with umask 0, so every file the chain made was writable by every user (the guard's
# status, the boot logs, SLM's log). 022 here is inherited by hearing-up.sh, SLM and every component.
umask 022
waitfor /dev/random 60 >/dev/null 2>&1 || exit 0
[ -f /data/hearing-up.sh ] || exit 0
exec ksh /data/hearing-up.sh > /tmp/hearing-boot.log 2>&1
