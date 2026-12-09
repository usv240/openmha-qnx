# Results: raw output behind the numbers in the README

Except where a file says otherwise, every file here was produced by
[`host/collect-results.sh`](../../host/collect-results.sh) on the image from a from-scratch
`scripts/build-all.sh` of a fresh clone, booted with `host/run-qemu.ps1 -Audio silent`: QEMU 11.1, TCG,
Windows 11 host, QNX 8.0. Each file starts with the command, the time and `uname -a` of the target.

| File | What it is | README claim |
|---|---|---|
| [`build-summary.txt`](build-summary.txt) | openMHA version, patches, compiler, plugin count, build time | 110 plugins, 8 patches, built from scratch |
| [`unit-test-dirs.txt`](unit-test-dirs.txt) | Unit-test directories built, and those skipped with the reason | which tests run |
| [`unit-tests-qnx.txt`](unit-tests-qnx.txt) | openMHA's googletest runners on QNX | 228 tests in 14 runners pass |
| [`boot-qnx.txt`](boot-qnx.txt) | Boot log, the processes SLM started with their priorities and policies, the control token's permissions | chain starts at boot; priorities 60/56/53/50 |
| [`test-hearing-qnx.txt`](test-hearing-qnx.txt) | `target/test-hearing.sh` | 66 of 66 checks pass |
| [`recovery-time-qnx.txt`](recovery-time-qnx.txt) | `target/recovery-time.sh 5`: missing audio, fallback time and recovery for each fault, after a no-fault baseline | the fault table |
| [`load-test-qnx.txt`](load-test-qnx.txt) | `target/load-test.sh 10`, 3 rounds: CPU hogs at priority 20 and 51 | the runaway-task row |
| [`guard-log-qnx.txt`](guard-log-qnx.txt) | `/tmp/hearing-guard.log` after those runs: every fallback, reconnect and watchdog stop, timed by the guard | fallback durations to one block |
| [`trace-blocks-qnx.txt`](trace-blocks-qnx.txt) | `host/trace-blocks.sh 10`, 3 runs: openMHA's answer time per block from a `tracelogger` kernel trace, and the guard's fallback blocks during each trace (run separately: needs `traceprinter` from the SDP on the host) | median 4.1-4.3 ms, 99th percentile 7.4-8.6 ms of the 14 ms deadline |
| [`recovery-time-before-guard.txt`](recovery-time-before-guard.txt) | The recovery measurement before hearing-guard, when openMHA owned the device | 2.1-2.5 s and 2.8-3.7 s of silence |
| [`recovery-time-before-tuning.txt`](recovery-time-before-tuning.txt) | The same, before the recovery tuning (first clean image) | 2.2-4.2 s and 5.1-9.1 s of silence |
| [`file-tests.md`](file-tests.md), [`file-tests.json`](file-tests.json) | `tools/levels_report.py` on the recordings from `target/file-tests.sh` | compression, ceiling, delay |
| [`file-timing-qnx.txt`](file-timing-qnx.txt) | Wall time of each file run | processing speed |
| [`policy-tests-host.txt`](policy-tests-host.txt) | The `/dev/mha` policy table and property tests on the host | 0 failures |
| [`guard-tests-host.txt`](guard-tests-host.txt) | The guard's output-stage table and property tests on the host | 0 failures |
| [`measurements.jsonl`](measurements.jsonl) | `host/measure.py` runs, one JSON line each (the last two from the collection run) | priority isolation: openMHA at FIFO 50 against default priority |
