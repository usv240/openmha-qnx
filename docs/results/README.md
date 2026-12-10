# Results: raw output behind the numbers in the README

Except where a file says otherwise, every file here was produced by
[`host/collect-results.sh`](../../host/collect-results.sh) on the image from a from-scratch
`scripts/build-all.sh` of a fresh clone, booted with `host/run-qemu.ps1 -Audio silent`: QEMU 11.1, TCG,
Windows 11 host, QNX 8.0. Each file starts with the command, the time and `uname -a` of the target.
Files marked *earlier run* are kept for comparison and are not the README's current numbers. The two
secure-image files (`test-hearing-secure-qnx.txt`, `secpol-qnx.txt`) come from
[`host/collect-secure.sh`](../../host/collect-secure.sh) on the `SECPOL=secure` image instead.

| File | What it is | README claim |
|---|---|---|
| [`build-summary.txt`](build-summary.txt) | openMHA version, patches, compiler, plugin count | 110 plugins, 9 patches, built from scratch (the x86_64 records predate openMHA patch 0010, which only widens one unit test's tolerance for ARM) |
| [`unit-test-dirs.txt`](unit-test-dirs.txt) | Unit-test directories built, and those skipped with the reason | which tests run |
| [`unit-tests-qnx.txt`](unit-tests-qnx.txt) | openMHA's googletest runners on QNX | 233 tests in 14 runners pass |
| [`boot-qnx.txt`](boot-qnx.txt) | Boot log, the processes SLM started with their priorities and policies, the control token's permissions | chain starts at boot; priorities 60/56/53/50 |
| [`boot-time-qnx.txt`](boot-time-qnx.txt) | `host/boot-time.sh 3`: three reboots, each step of the start-up and each component's start in seconds since the kernel started, and the guard's first block and first processed block | the first sound plays 4.7-5.1 s after the kernel starts |
| [`test-hearing-qnx.txt`](test-hearing-qnx.txt) | `target/test-hearing.sh` on the normal image | 132 of 132 checks pass |
| [`test-hearing-secure-qnx.txt`](test-hearing-secure-qnx.txt) | `target/test-hearing.sh` on the `SECPOL=secure` image | 138 of 138 checks pass under the security policy |
| [`secpol-qnx.txt`](secpol-qnx.txt) | The loaded policy, each service's type (`pidin %_`), and the abilities of each type (`mha_t`, `hearing_guard_t`, `mha_resmgr_t`, `scene_t`, `panel_t`), and what openMHA's, the classifier's and the panel's types are refused even as uid 0 | the security-policy row and section |
| [`build-aarch64le.txt`](build-aarch64le.txt) | `ARCH=aarch64le` scripts 20-40: what the 64-bit ARM cross build produced, as `file` sees it | openMHA's 109 plugins, 14 unit-test runners, the chain and the driver as aarch64 ELF |
| [`unit-tests-aarch64le.txt`](unit-tests-aarch64le.txt) | `target/run-unit-tests.sh` on the ARM image (QEMU `virt`, Cortex-A76, emulated) | 14 of 14 runners, 233 tests |
| [`test-hearing-aarch64le.txt`](test-hearing-aarch64le.txt) | `target/test-hearing.sh` on the ARM image | 132 passed, 0 failed |
| [`observe-aarch64le.txt`](observe-aarch64le.txt), [`any-processor-aarch64le.txt`](any-processor-aarch64le.txt) | `host/observe.sh` and `target/any-processor.sh` (5 runs) on the ARM image | 11 of 11, and 25 of 25 |
| [`boot-aarch64le.txt`](boot-aarch64le.txt) | the ARM image's first boot: when each part started, the guard's first blocks, the chain's users | sound path first, then openMHA A and B; timings are emulated, not ARM hardware |
| [`guard-gap-qnx.txt`](guard-gap-qnx.txt) | `target/guard-gap.sh 10`: the guard killed 10 times with nothing polling during its restart (the sound driver's byte counter read before and 4 s after) | the guard row's first figure, 0.15-0.27 s |
| [`recovery-time-qnx.txt`](recovery-time-qnx.txt) | `target/recovery-time.sh 5`: missing audio, fallback time and recovery for each fault, after a no-fault baseline | the fault table (5 of its 8 rounds); `tools/fault_table.py` works out every figure in the table from this file and the next, and CI checks the README against it |
| [`recovery-tone-qnx.txt`](recovery-tone-qnx.txt) | `target/recovery-time.sh -t 3`: the same with a test tone, and silent blocks counted per fault | the fault table (3 of its 8 rounds); 13,745 blocks played over 18 faults, none silent |
| [`guard-faults.txt`](guard-faults.txt), [`guard-levels.txt`](guard-levels.txt), [`guard-levels-summary.txt`](guard-levels-summary.txt), [`guard-levels.png`](guard-levels.png) | The guard's per-block level record from that tone run, the fault times, and `host/plot-levels.py`'s summary and plot | the tone-run plot and the per-fault fallback |
| [`chaos-qnx.txt`](chaos-qnx.txt) | `target/chaos.sh 120`: 32 random faults (kills of either or both openMHAs, the guard and `/dev/mha`; hangs; starvation) | 8138 blocks, 819 fallback, 0 silent, 4 gaps (1.2 s), each after a guard kill |
| [`chaos-faults.txt`](chaos-faults.txt), [`chaos-levels.txt`](chaos-levels.txt), [`chaos-levels-summary.txt`](chaos-levels-summary.txt), [`chaos-levels.png`](chaos-levels.png) | The chaos run's fault times, level record, summary and plot. The summary's per-fault "nothing played" lines pair each gap with every fault in a window; `chaos-qnx.txt` attributes each gap to one fault | the chaos plot |
| [`load-test-qnx.txt`](load-test-qnx.txt) | `target/load-test.sh 10`, 3 rounds: CPU hogs at priority 20 and 51, and at 51 with a `SCHED_SPORADIC` budget | the runaway-task and CPU-budget rows |
| [`steady-state-qnx.txt`](steady-state-qnx.txt) | 60 s of the running chain with no faults | 3757 blocks, 0 fallback, 0 silent |
| [`delay-qnx.txt`](delay-qnx.txt) | `target/delay-test.sh 20`: clicks in place of the microphone, found in openMHA's output | 82 ms end to end, 21.3 ms in openMHA |
| [`guard-log-qnx.txt`](guard-log-qnx.txt) | `/tmp/hearing-guard.log` after those runs: every fallback, reconnect and watchdog stop, timed by the guard | fallback durations to one block |
| [`trace-blocks-qnx.txt`](trace-blocks-qnx.txt) | `host/trace-blocks.sh 10`, 3 runs: openMHA's answer time per block from a `tracelogger` kernel trace, and the guard's fallback blocks during each trace (run separately: needs `traceprinter` from the SDP on the host) | median 4.1-9.8 ms, 99th percentile 7.8-23.9 ms of the 14 ms deadline; 0-146 late blocks, 0 fallback blocks |
| [`any-processor-qnx.txt`](any-processor-qnx.txt) | `target/any-processor.sh`, 5 runs: both openMHAs replaced by two copies of `speech-lift`, a second processor written only against `guard/guard_client.h`, then each killed | 25 of 25 checks; the standby copy took over with 0 fallback blocks each time; then the microphone, no silent block |
| [`observe-qnx.txt`](observe-qnx.txt), [`observe-secure-qnx.txt`](observe-secure-qnx.txt) | `host/observe.sh` on each image: CPU per process, the system log after an alert and two changes, the hearing-test starting tables | 11 of 11 checks on each |
| [`recovery-time-before-guard.txt`](recovery-time-before-guard.txt) | *Earlier run*: the recovery measurement before hearing-guard, when openMHA owned the device | 2.1-2.5 s and 2.8-3.7 s of silence |
| [`recovery-time-before-tuning.txt`](recovery-time-before-tuning.txt) | *Earlier run*: the same, before the recovery tuning (first clean image) | 2.2-4.2 s and 5.1-9.1 s of silence |
| [`file-tests.md`](file-tests.md), [`file-tests.json`](file-tests.json) | `tools/levels_report.py` on the recordings from `target/file-tests.sh` | compression, ceiling, delay |
| [`file-timing-qnx.txt`](file-timing-qnx.txt) | Wall time of each file run | processing speed |
| [`policy-tests-host.txt`](policy-tests-host.txt) | The `/dev/mha` policy table and property tests on the host | 0 failures |
| [`guard-tests-host.txt`](guard-tests-host.txt) | The guard's output-stage table and property tests on the host | 0 failures |
| [`measurements.jsonl`](measurements.jsonl) | `host/measure.py` runs, one JSON line each (the last two from the collection run, the rest *earlier runs*) | priority isolation: openMHA at FIFO 50 against default priority |
