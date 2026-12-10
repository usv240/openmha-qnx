#!/bin/sh
# mha-resmgr-run.sh: SLM component for /dev/mha. The rules live in /data/mha-rules.args (one place for
# them: openmha-run.sh checks the kept settings against the same file). exec keeps the pid for SLM.
#   -l var:min:max   limit rule (the wearer's volume and compression table)
#   -a prefix        may be changed; everything else is read-only
#   -x prefix        refused in any case
#   -t               openMHA's control token (hearing-up.sh), -s the wearer's kept settings
#   -P 33337 -P 33338  openMHA A and its hot standby B: every accepted write goes to both, and an openMHA
#                    the manager reconnects to (after a restart) gets the kept settings first
#   -U 1502          the manager's own user once /dev/mha is registered (it owns /data/var/hearing)
# Early boot: it uses TCP (127.0.0.1), and the chain starts before the network stack (early-hearing.sh).
waitfor /dev/socket/2 30 >/dev/null 2>&1
exec /data/mha-resmgr -P 33337 -P 33338 -m 0666 -t /data/var/run/hearing/control.token -s /data/var/hearing/user.state -U 1502 \
    $(cat /data/mha-rules.args)
