#!/bin/sh
# fuzz-mha.sh: resfuzz (github.com/itulo/resfuzz) against a second, coverage-instrumented mha-resmgr at /dev/mha-fuzz
# with the image's own rules (docs/independent-checks.md). Usage on the target: sh /data/fuzz/fuzz-mha.sh [seconds]
cd /data/fuzz
chmod 755 resfuzz-agent mha-resmgr-cov mha-resmgr-g
SECS=${1:-600}
RULES="$(cat /data/mha-rules.args)"
SPAWN="/data/fuzz/mha-resmgr-cov -p /dev/mha-fuzz -P 33337 -P 33338 -m 0666 -t /data/var/run/hearing/control.token -s /tmp/fuzz.state $RULES"
rm -rf out corpus; mkdir -p corpus
./resfuzz-agent --target /dev/mha-fuzz --spawn "$SPAWN" --cov --dict mha.dict --corpus corpus --out out \
  --seconds $SECS --deadline-us 100000 --hang-ms 3000 --seed 1 2>&1 | tail -40
