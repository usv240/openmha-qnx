#!/bin/bash
# host/observe.sh - what the chain tells about itself, checked on the running QEMU target from the host:
#   1. CPU: the guard reads the CPU time of itself and of each openMHA from the kernel every 500 ms
#      (its status file: cpu_guard_pct, cpu_openmha_pct, cpu_standby_pct); averaged here over 20 s.
#   2. The QNX system log (slog2): the guard's events at a severity, and /dev/mha's audit trail, which
#      names the process and user of every change and every refusal. An alert (as the alert service's
#      user, 1505), and a refused and an accepted change through the panel (uid 1504), are looked for.
#   3. The panel's hearing-test endpoint (/api/fit): three audiograms give the tables panel/fit.h's
#      tests expect, openMHA's gain table reads back the same, and malformed tests are refused.
# Prints the results and a PASS/FAIL line per check; exits 1 if any failed. The gain table, the volume
# and the program in use before it ran are put back.
#   bash host/observe.sh > docs/results/observe-qnx.txt
# Env: QNX_SSH_KEY (default ~/.ssh/qnx_vm), QNX_SSH_PORT (2222), PANEL (http://127.0.0.1:8080).
KEY=${QNX_SSH_KEY:-$HOME/.ssh/qnx_vm}; PORT=${QNX_SSH_PORT:-2222}; PANEL=${PANEL:-http://127.0.0.1:8080}
O=(-i "$KEY" -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o ConnectTimeout=30)
q() { ssh "${O[@]}" -p "$PORT" root@127.0.0.1 "$@"; }
pass=0; fail=0
check() { if [ "$1" = 0 ]; then echo "PASS $2"; pass=$((pass + 1)); else echo "FAIL $2"; fail=$((fail + 1)); fi; }
GT=mha.mhachain.overlapadd.mhachain.dc.gtdata

echo "# host/observe.sh - $(date -u +%Y-%m-%dT%H:%MZ) - $(q 'uname -a' | cut -d' ' -f1-6)"
secure=$(q '[ -e /proc/boot/secpol.bin ] && echo "secure image (security policy enforced)" || echo "normal image"')
echo "# $secure"
# a query and its reply on one open of /dev/mha (the reply belongs to that open; the panel polls on its own)
before=$(q "echo '$GT?val' > /tmp/obs.q; sh -c 'exec 3<>/dev/mha; cat /tmp/obs.q >&3; cat <&3'" | grep '^\[' | tail -1)

echo; echo "## 1. CPU use, read from the kernel by the guard (% of one CPU, 40 samples over 20 s)"
q 'i=0; while [ $i -lt 40 ]; do grep -E "^cpu_(guard|openmha|standby)_pct " /tmp/hearing-guard.status; sleep 0.5; i=$((i+1)); done' |
  awk '{ s[$1] += $2; n[$1]++; if (!($1 in lo) || $2 < lo[$1]) lo[$1] = $2; if ($2 > hi[$1]) hi[$1] = $2 }
       END { for (k in s) printf "%s mean %.1f, range %.1f-%.1f over %d samples\n", k, s[k] / n[k], lo[k], hi[k], n[k] }' |
  sort | tee /tmp/obs-cpu.txt
grep -q '^cpu_guard_pct mean [0-9]' /tmp/obs-cpu.txt && grep -q '^cpu_openmha_pct mean [0-9]' /tmp/obs-cpu.txt &&
  grep -q '^cpu_standby_pct mean [0-9]' /tmp/obs-cpu.txt
check $? "the guard reports the CPU use of itself, the played openMHA and the standby"
q 'grep -E "^(block_ms|answer_ms|openmha_connected) " /tmp/hearing-guard.status'
q 'echo "CPUs: $(pidin info | sed -n "s/^Processor\([0-9]*\).*/\1/p" | wc -l)"'

echo; echo "## 2. The system log (slog2)"
# an alert as the car's alert service, then a refused and an accepted change through the panel (the
# panel process, uid 1504, is the writer /dev/mha sees)
q "on -u 1505:1505 /data/hearing-alert -r 1 > /dev/null"
curl -s -X POST -H 'X-Hearing-Panel: 1' "$PANEL/api/unsafe" > /dev/null
curl -s -X POST -H 'X-Hearing-Panel: 1' --data 'db=-11' "$PANEL/api/volume" > /dev/null
q "sleep 1
   echo '### slog2info -b hearing_guard (last 4)'; slog2info -b hearing_guard | tail -4
   echo '### slog2info -b mha_resmgr (last 3)'; slog2info -b mha_resmgr | tail -3" | tee /tmp/obs-slog.txt
grep -q 'hearing_guard\..*alert from pid [0-9]*: chime x1' /tmp/obs-slog.txt
check $? "the guard's alert is in the system log"
grep -q 'mha_resmgr\..*(uid 1504) refused: .*gtdata = 40 is outside the allowed range' /tmp/obs-slog.txt
check $? "/dev/mha's refusal is in the system log, with the writer's process and user"
grep -q 'mha_resmgr\..*(uid 1504) changed: mha.mhachain.volume.gains=\[-11 -11\]' /tmp/obs-slog.txt
check $? "/dev/mha's accepted change is in the system log, with the writer's process and user"

echo; echo "## 3. The panel's hearing-test endpoint (/api/fit)"
fit() { curl -s -X POST -H 'X-Hearing-Panel: 1' --data "t=$1" "$PANEL/api/fit"; }
gt_now() { q "sh -c 'exec 3<>/dev/mha; cat /tmp/obs.q >&3; cat <&3'" | grep '^\[' | tail -1; }
for c in "0,0,0,0,0,0,0,0|[[0 0 0];[0 0 0];[0 0 0];[0 0 0]]|0" \
         "20,25,45,60,25,30,50,65|[[15 11 5];[30 26 11];[18 14 6];[30 29 12]]|2" \
         "80,85,90,95,80,85,90,95|[[30 30 17];[30 30 19];[30 30 17];[30 30 19]]|8"; do
    IFS='|' read -r t want capped <<< "$c"
    r=$(fit "$t"); echo "$t -> $r"
    now=$(gt_now)
    echo "$r" | grep -qF "\"capped\":$capped,\"table\":\"$want\"" && echo "$r" | grep -q '"ok":true' &&
      [ "$(echo "$now" | tr -s ' ')" = "$(echo "$want" | tr -s ' ')" ]
    check $? "audiogram $t: table $want ($capped held to 30 dB), and openMHA plays it (read back: $now)"
done
for t in "40,40,40" "0,0,0,0,0,0,0,121" "0,0,0,0,0,0,0,x"; do
    code=$(curl -s -o /dev/null -w '%{http_code}' -X POST -H 'X-Hearing-Panel: 1' --data "t=$t" "$PANEL/api/fit")
    [ "$code" = 400 ]; check $? "malformed hearing test '$t' refused by the panel (HTTP $code), nothing sent"
done
code=$(curl -s -o /dev/null -w '%{http_code}' -X POST --data "t=0,0,0,0,0,0,0,0" "$PANEL/api/fit")
[ "$code" = 400 ]; check $? "without the panel's header (a cross-site request) it is refused (HTTP $code)"

# put back what was in use
q "echo '$GT=$before' > /tmp/obs.back; cat /tmp/obs.back > /dev/mha; echo 'mha.mhachain.volume.gains=[-10 -10]' > /tmp/obs.back
   cat /tmp/obs.back > /dev/mha; rm -f /tmp/obs.q /tmp/obs.bad /tmp/obs.ok /tmp/obs.back" > /dev/null
echo; echo "summary: $pass passed, $fail failed"
[ "$fail" = 0 ]
