#!/bin/sh
# file-tests.sh: runs the hearing-aid chain (hearing-file.cfg: the live chain with file I/O) on QNX at
# four block sizes, with two inputs each:
#   levels-in.wav  2 s steps at -60, -40, -20, -6, 0 dB RMS  -> /tmp/ft/levels-<fragsize>.wav
#                  (compression curve and output ceiling; tools/levels_report.py turns them into tables)
#   probe-in.wav   four impulses in silence                  -> /tmp/ft/probe-<fragsize>.wav
#                  (processing delay: where the impulse comes out)
# and times each levels run against the 10 s of audio it holds (CPU time per block on QNX; file I/O has no
# real-time deadline, so this is how much faster than real time the processing runs).
# Runs next to the live chain (own process, no sound device, control port 33401).
# Output: /tmp/ft/*.wav and /tmp/ft/timing.txt. Copy /tmp/ft back to the host for the report.
. /data/openmha/env.sh
mkdir -p /tmp/ft
sed -i 's/\r$//' /data/hearing-file.cfg
T=/tmp/ft/timing.txt
echo "# fragsize wnd_len fftlen block_ms audio_s wall_s realtime_factor" > $T

# fragsize is locked once the chain is loaded, so each run gets its own copy of the configuration.
cfg() { # cfg <fragsize> <wnd.len> <fftlen> <in> <out> <length or 0>: writes /tmp/ft/run.cfg
    sed -e "s#^fragsize = .*#fragsize = $1#" \
        -e "s#^mha.mhachain.overlapadd.wnd.len = .*#mha.mhachain.overlapadd.wnd.len = $2#" \
        -e "s#^mha.mhachain.overlapadd.fftlen = .*#mha.mhachain.overlapadd.fftlen = $3#" \
        -e "s#^io.in = .*#io.in = $4#" -e "s#^io.out = .*#io.out = $5#" /data/hearing-file.cfg > /tmp/ft/run.cfg
    echo "io.length = $6" >> /tmp/ft/run.cfg
}
run() { # run <fragsize> <wnd.len> <fftlen> <in> <out> [length]
    cfg "$@" ${6:-0}
    mha --port=33401 "?read:/tmp/ft/run.cfg" cmd=start cmd=quit > /tmp/ft/mha-$1.log 2>&1 \
        && ! grep -q -i 'error' /tmp/ft/mha-$1.log
}

for spec in "768 1536 2048" "256 512 1024" "96 192 512" "48 96 256"; do
    set -- $spec
    t0=$(date +%s.%N); run $1 $2 $3 /data/levels-in.wav /tmp/ft/levels-$1.wav; rc=$?; t1=$(date +%s.%N)
    run $1 $2 $3 /data/probe-in.wav /tmp/ft/probe-$1.wav
    # mha start-up (reading the configuration, loading plugins) is measured with a 1-block file run.
    s0=$(date +%s.%N); run $1 $2 $3 /data/levels-in.wav /tmp/ft/null.wav $1; s1=$(date +%s.%N)
    echo "$1 $2 $3 $t0 $t1 $s0 $s1 $rc" | awk '{
        wall = ($5 - $4) - ($7 - $6); if (wall < 0.001) wall = 0.001
        printf "%d %d %d %.1f %.1f %.3f %.1f%s\n", $1, $2, $3, $1 / 48, 10, wall, 10 / wall, ($8 ? " FAILED" : "") }' >> $T
done
cat $T
