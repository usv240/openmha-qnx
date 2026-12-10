#!/bin/sh
# hearing-panel-run.sh: SLM component for hearing-panel (panel/), the wearer's and the lab's web page,
# served by the target on port 8080 (host/run-qemu forwards 127.0.0.1:8080 to it).
#
# It runs as its own user, 1504, at priority 10 (an ordinary user's; the audio chain is SCHED_FIFO
# 50-60), so a busy browser cannot take CPU from the sound. It has no authority of its own: every change
# is one line to /dev/mha, where mha-resmgr applies the fitted limits as for any other writer, and it
# cannot read openMHA's control token (root and openMHA's user only), so it cannot reach openMHA's TCP
# port either. On the SECPOL=secure image its type, panel_t, may connect only to /dev/mha's manager and
# the TCP stack. If it crashes, the sound does not notice.
# Early boot: the chain starts before the network stack (early-hearing.sh); hearing-panel waits for it
# itself (its type, panel_t, may not run waitfor here).
exec on -u 1504:1504 -p 10 /data/hearing-panel -p 8080 -w /data/panel.html
