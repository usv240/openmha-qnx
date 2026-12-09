#!/bin/bash
# qrun.sh <local-script.sh>: copy a shell script to the QNX VM and run it there (avoids PowerShell/ssh quoting).
f="$1"; sed -i 's/\r$//' "$f"
MSYS_NO_PATHCONV=1 powershell -NoProfile -File "$(dirname "$0")/qssh.ps1" put "$f" /data/tmp-run.sh >/dev/null &&
MSYS_NO_PATHCONV=1 powershell -NoProfile -File "$(dirname "$0")/qssh.ps1" run "sh /data/tmp-run.sh 2>&1"
