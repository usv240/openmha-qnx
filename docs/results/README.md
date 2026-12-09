# Results: raw output behind the numbers in the README

Except where a file says otherwise, every file here was produced on 2026-12-09 by
[`host/collect-results.sh`](../../host/collect-results.sh). That run used the image from a from-scratch
`scripts/build-all.sh`, booted with `host/run-qemu.ps1 -Audio silent`: QEMU 11.1, TCG, Windows 11
host, QNX 8.0.

| File | What it is | README claim |
|---|---|---|
| [`build-summary.txt`](build-summary.txt) | openMHA version, patches, compiler, plugin count, build time | 109 plugins, 7 patches, built from scratch |
| [`unit-test-dirs.txt`](unit-test-dirs.txt) | Unit-test directories built, and those skipped with the reason | which tests run |
| [`unit-tests-qnx.txt`](unit-tests-qnx.txt) | openMHA's googletest runners on QNX | 228 tests in 14 runners pass |
| [`boot-qnx.txt`](boot-qnx.txt) | Boot log, the processes SLM started with their priorities and policies, the control token's permissions | chain starts at boot; audio thread at 50f (SCHED_FIFO) |
| [`test-hearing-qnx.txt`](test-hearing-qnx.txt) | `target/test-hearing.sh` | 52 of 52 checks pass |
| [`recovery-time-qnx.txt`](recovery-time-qnx.txt) | `target/recovery-time.sh 5`: when each part is back after each kill | 2.1-2.5 s and 2.8-3.7 s |
| [`recovery-time-before-tuning.txt`](recovery-time-before-tuning.txt) | The same measurement before the recovery changes (first clean image) | 2.2-4.2 s and 5.1-9.1 s before |
| [`file-tests.md`](file-tests.md), [`file-tests.json`](file-tests.json) | `tools/levels_report.py` on the recordings from `target/file-tests.sh` | compression, ceiling, delay |
| [`file-timing-qnx.txt`](file-timing-qnx.txt) | Wall time of each file run | processing speed |
| [`policy-tests-host.txt`](policy-tests-host.txt) | The `/dev/mha` policy table and property tests on the host | 0 failures in 4,000,062 checks |
| [`measurements.jsonl`](measurements.jsonl) | `host/measure.py` dropout runs, one JSON line each (2026-12-08, before the clean-build image) | priority isolation: 4006/4015 against 274/4018 blocks |
