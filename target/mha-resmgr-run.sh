#!/bin/sh
# mha-resmgr-run.sh: SLM component for /dev/mha. The rules live in /data/mha-rules.args (one place for
# them: openmha-run.sh checks the kept settings against the same file). exec keeps the pid for SLM.
#   -l var:min:max   limit rule (the wearer's volume and compression table)
#   -a prefix        may be changed; everything else is read-only
#   -x prefix        refused in any case
#   -t               openMHA's control token (hearing-up.sh), -s the wearer's kept settings
#   -U 1502          the manager's own user once /dev/mha is registered (it owns /data/var/hearing)
exec /data/mha-resmgr -m 0666 -t /data/var/run/hearing/control.token -s /data/var/hearing/user.state -U 1502 \
    $(cat /data/mha-rules.args)
