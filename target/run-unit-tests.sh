#!/bin/sh
# Runs openMHA's googletest unit-test runners on the QNX target and prints a summary line per runner.
. /data/openmha/env.sh
cd /data && tar xf mha-unit-tests.tar && cd ut-stage
# The libmha runner records libopenmha.so by its relative build path.
for b in x86_64-QNX-gcc aarch64le-QNX-gcc; do mkdir -p $b && ln -sf /data/openmha/lib/libopenmha.so $b/libopenmha.so; done
export GCOV_PREFIX=/tmp/gcov GCOV_PREFIX_STRIP=10
pass=0; fail=0
for t in mha_*; do
  ./$t > /tmp/ut-$t.log 2>&1; rc=$?
  sum=$(grep -E '^\[  PASSED  \]|^\[  FAILED  \] [0-9]+ test' /tmp/ut-$t.log | tr '\n' ' ')
  echo "$t rc=$rc $sum"
  [ $rc = 0 ] && pass=$((pass+1)) || fail=$((fail+1))
done
echo "runners passed=$pass failed=$fail"
echo "total tests: $(cat /tmp/ut-mha_*.log | grep -E '^\[==========\] [0-9]+ tests? from' | grep ran | awk '{s+=$2} END {print s}')"
