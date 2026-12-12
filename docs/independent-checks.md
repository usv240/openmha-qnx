# Independent checks: other people's QNX tools run against this chain

Our own tests check what we thought of. Three open-source tools written by other entrants of the QNX
Global Hackathon check it from outside: a fuzzer that sends a resource manager malformed messages, an auditor
of image configuration, and an analyzer of kernel traces. Each was cloned at a fixed commit, read before it
was run, and run on our images in QEMU (QNX 8.0, x86_64). Two of them found something; both are fixed below,
and the fixes are measured.

| tool (licence, commit) | what it checked | found | after the fix |
|---|---|---|---|
| [resfuzz](https://github.com/itulo/resfuzz) (Apache-2.0, 8ddd6d0) | `/dev/mha` over message passing, coverage-guided, 25 min | a query that holds `/dev/mha` for 0.36-0.49 s, every time | refused; 86,172 more test cases, slowest reply 49 ms |
| [Sentinel](https://github.com/dropjoin/sentinel-qnx) (MIT, 7f77235) | the images' buildfiles, startup script, users, ssh | a root shell on the serial console of the secure image | gone; 138 of 138 on-target checks still pass |
| [TraceLens](https://github.com/sheikh2583/QNX-Global-Hackathon) (MIT, 70410ea) | a kernel trace of a takeover | no inversion, deadlock or contention in the chain; contention inside io-snd in an older trace | an open lead for the driver, below |

## resfuzz: a fuzzer for QNX resource managers

[Raw output](results/fuzz-mha-resmgr-qnx.txt) ·
[dictionary](../tools/independent/mha.dict) · [campaign script](../tools/independent/fuzz-mha.sh)

resfuzz runs an agent on the target that opens a resource manager and sends it sequences of reads, writes and
`devctl`s through QNX message passing, mutates them, and keeps what reaches new code. We built `mha-resmgr`
with coverage (`-fsanitize-coverage=trace-pc,trace-cmp` and resfuzz's runtime) and let the agent start it as a
second instance at `/dev/mha-fuzz`, with the image's own rules, connected to the two running openMHAs. So the
fuzzer was also trying to get a setting past the rules into a real openMHA. A reply later than 100 ms counted as
a deadline event.

**Before the fix, 900 s:** 149,918 test cases, 0 crashes, 0 hangs, 33 deadline events, slowest reply 1.56 s.
resfuzz saved 3 test cases for the deadline events, all with one signature, and each missed the deadline again in
all 3 replays on a fresh manager (0.36-0.49 s). In each, the slow write starts with `?`: a query with no name and
no command. openMHA answers it with its whole configuration, and `/dev/mha` serves its clients one at a time and
waits for the answer. So any client could keep the panel and the classifier waiting, a fraction of a second per
write, for as long as it kept asking. The sound was not touched: 40 such writes in a row caused 0 blocks of
fallback, because the guard's path to the speaker does not go through `/dev/mha`.

**The fix** ([`policy.c`](../mha-resmgr/policy.c)): `/dev/mha` answers queries for one value (`?val`, `?type`,
`?range`, `?perm`, `?help`, `?cmds`, `?id`, `?version`) and refuses the ones that list a whole subtree (`name?`,
`?entries`, `?listid`, `?subst`, `?allvars`). Every client here asks `name?val`. The host policy tests pass
(4,000,074 checks, still property-tested against a model of openMHA's parser), the three saved test cases now
finish in at most 4.75 ms, and `echo '?' > /dev/mha` is refused. On x86_64 images rebuilt with the new `/dev/mha`, all 132
on-target checks pass, and 138 of 138 on the secure image.

**After the fix, 600 s:** 86,172 test cases, 0 crashes, 0 hangs, 0 deadline events, slowest reply 49 ms. Both
openMHAs stayed connected and no block was silent during either campaign.

What resfuzz did not find is also worth saying: in 236,090 test cases it never crashed `/dev/mha`, never made it
hang, and never got openMHA to report an error for a setting `/dev/mha` let through.

## Sentinel: an auditor of QNX image configuration

[Raw output](results/sentinel-qnx.txt)

Sentinel reads the files that define an image and flags settings that should not ship. On both images it found
the same critical item: `startup.sh` starts `ksh -l` on the serial console, a root shell for anyone at the
console. mkqnximage's template always does this. On the normal image that is deliberate (the codelab and every
test use it). On the secure image, the one meant to show the chain as it would ship, it is not:
[`scripts/50-image.sh`](../scripts/50-image.sh) now removes the line from the generated startup script, builds
the disk again from it, and fails the build if `ksh -l` on a console is still in the image. On the rebuilt image
no `ksh` runs, root gets in only over ssh with the key, and all 138 on-target checks and 11 observability checks
pass ([test-hearing](results/test-hearing-secure-qnx.txt), [observe](results/observe-secure-qnx.txt)).

Its other finding, no adaptive partitioning, cannot apply here: QNX SDP 8.0 as installed has no APS (no header,
no `SCHED_APS`, no `aps` utility, one kernel). The chain bounds a runaway task with `SCHED_SPORADIC` and
priorities instead, measured in the load tests.

## TraceLens: an analyzer of QNX kernel traces

[Raw output](results/tracelens-takeover-qnx.txt) · [capture script](../host/trace-takeover.sh)

TraceLens reads a `traceprinter` decoding of a kernel trace and looks for priority inversion, send/reply
deadlocks, lock contention and interrupt problems. We recorded 10 s of the running chain with `tracelogger`
while the openMHA being played was killed 4 s in. The guard's counters show the takeover: the standby covered 1
block, no block was played from the fallback, none was silent. TraceLens found two contended mutexes, both in
`io-sock` (QNX's network stack, most likely the ssh session doing the capture), and nothing in the guard, either
openMHA, io-snd or `/dev/mha`. It calls the verdict inconclusive because the emulated trace dropped events (10
thread switches with no exit), so this is evidence, not proof.

On an older 2 s trace of the chain at rest it found contention inside **io-snd**: its `dispatch_handler` and
three of its threads waited for two mutexes 16 times, p99 3.2 ms, within a 16 ms block. That is QNX's sound
server running the virtio sound driver, not code from this project, but it is on the path to the speaker. It is
a lead for the [driver](https://github.com/Midknight56/qnx-virtio-snd), which already has three fixes from this
project, and possibly for the occasional device restarts recorded in the delay tests. We have not traced it
further.

## Reproducing

The tools are not vendored here; clone them at the commits above. resfuzz: `make -C target qnx` with the SDP,
build `mha-resmgr` with `-fsanitize-coverage=trace-pc,trace-cmp` and resfuzz's `build-qnx/cov_rt.o`, copy the
agent, the manager, [`mha.dict`](../tools/independent/mha.dict) and
[`fuzz-mha.sh`](../tools/independent/fuzz-mha.sh) to `/data/fuzz` on the target and run
`sh /data/fuzz/fuzz-mha.sh 600`. Sentinel: `python -m sentinel.cli audit $WORK/image-secure/output/build`.
TraceLens: `host/trace-takeover.sh out`, `traceprinter -f out/takeover.kev > out/takeover.txt`, then
`tracelens analyze out/takeover.txt --snapshot out/takeover.pidin.txt`.
