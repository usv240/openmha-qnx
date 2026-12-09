# openmha-qnx: a hearing-aid research chain on QNX 8.0 that keeps sound playing when its software fails

When a hearing aid's software crashes, its wearer hears nothing until it restarts. They may then hear
it at the wrong volume, or louder than they can stand.

This repository ports [openMHA](https://github.com/HoerTech-gGmbH/openMHA), the open-source
hearing-aid signal-processing platform used in hearing research, to **QNX 8.0**, and builds the rest of
a hearing-aid processing chain around it from QNX parts. **Kill the processing in mid-sentence, hang it, or starve it of
CPU, and the wearer keeps hearing: a small guard process that owns the speaker plays the microphone
through, limited, in the same 16 ms block, until the processing is back (1.6-4.0 s later in these
runs), at the wearer's own settings.**

```
microphone ─► io-snd ─► hearing-guard ─────────────────────────────► io-snd ─► speaker
                          │   ▲  every 16 ms block: openMHA's output if it came in time,
     QNX message passing  ▼   │  else the microphone itself; always limited to the ceiling
                         openMHA (2-band compression, volume, output ceiling)
                            ▲
                 /dev/mha ──┘  QNX resource manager: the wearer's controls, and the limits on them

   QNX System Launch and Monitor starts them in order and restarts any that dies.
   Priorities: sound service 55-60 > guard 53 > openMHA 50 > everything else.
```

[![ci](https://github.com/usv240/openmha-qnx/actions/workflows/ci.yml/badge.svg)](https://github.com/usv240/openmha-qnx/actions/workflows/ci.yml)
Category: **Open-Source Contribution & Ports**, plus a [codelab](codelab/qnx-audio-qemu.md). Runs in
QEMU (x86_64) on QNX 8.0. Built from a fresh clone with one command, and every number below was
measured on the image that build produced, except where marked as an earlier run. 9 openMHA patches, 2
driver patches, all of openMHA's 233 unit tests passing on QNX, 77 on-target checks, and 81 on the
image with a QNX security policy enforced.

**Upstream pull requests** (open, awaiting review):
[openMHA #76](https://github.com/HoerTech-gGmbH/openMHA/pull/76) (QNX build and the ALSA fixes, patches 1-6),
[qnx-ports/build-files #367](https://github.com/qnx-ports/build-files/pull/367) (openMHA as a qnx-ports port),
[qnx/codelabs #120](https://github.com/qnx/codelabs/pull/120) (this project's codelab),
[qnx-virtio-snd #1](https://github.com/Midknight56/qnx-virtio-snd/pull/1) and
[#2](https://github.com/Midknight56/qnx-virtio-snd/pull/2) (the two driver patches). Patches 7-9 (the
control token and `MHAIOqnxmsg`) serve this project's guard and are on the
[`qnx-port`](https://github.com/usv240/openMHA/tree/qnx-port) branch.

> A software port and a demonstration. Not a medical device, not fitted or validated for anyone's
> hearing.

## What the wearer hears when something breaks

On QNX 8.0 in QEMU ([`recovery-time.sh`](target/recovery-time.sh), [`load-test.sh`](target/load-test.sh),
[`chaos.sh`](target/chaos.sh); raw output in [`docs/results`](docs/results); 8 rounds of each fault, 5 with
the microphone and 3 with a test tone, and 3 of each load). "Missing audio" compares the bytes the sound
driver played (its own counter, so independent of the parts under test) with the wall clock. With no
fault it reads -0.04 to +0.11 s over 6 s, so anything within about 0.1 s is noise.

| fault | missing audio | unprocessed sound (the guard's fallback) | then |
|---|---|---|---|
| `kill -9` of openMHA, mid-sentence | **none** (-0.13 to +0.05 s, within the noise) | 1.6-2.9 s | openMHA restarted by SLM, at the wearer's volume from its first block |
| openMHA hangs (`SIGSTOP`) | **none** (-0.07 to +0.09 s) | 1.9-4.0 s | the guard's watchdog sees it stopped and kills it; SLM starts a new one |
| a runaway task above openMHA's priority, 10 s | **none** (-0.07 to +0.09 s) | 10.2-10.5 s (openMHA cannot run) | the watchdog sees openMHA starved, not hung, and leaves it; its output is back when the load ends |
| `kill -9` of the guard | 0.30-1.16 s | under 0.5 s | SLM restarts it; the same openMHA reconnects |
| io-snd (the QNX sound service) aborts | 2.0-3.2 s | under 0.4 s | io-snd and the guard restart; the same openMHA reconnects |
| `kill -9` of `/dev/mha` | none | none | restarted; settings unchanged |

With a test tone in place of the microphone, the guard also records the level of every block it plays.
Across those 12 faults it played 10,953 blocks and none of them was silent
([plot](docs/results/guard-levels.png)). That count covers only what the guard played: while the guard
itself or io-snd is down, nothing is played, and those silences are the 0.3-1.2 s and 2.0-3.2 s in the
table. **Chaos test**: 30 random faults in 120 s, one every 2-5 s: kills of openMHA, the guard and
`/dev/mha`, openMHA hangs and priority-51 load (io-snd is left to the table above). The guard played
8229 blocks, 2064 of them from the fallback and none silent, and there were 6 gaps with nothing played,
1.9 s in all: 5 after guard kills and one after an openMHA hang ([output](docs/results/chaos-qnx.txt),
[plot](docs/results/chaos-levels.png)).

These restart times are slower than in an earlier run on the same host (earlier run: fallback 0.9-1.7 s for openMHA, 0.2-0.3 s
for the guard). Starting a process under QEMU's emulated CPU depends on what else the Windows host is
doing; the guard's own deadline work did not change (steady state below).

**How this got here.** The first version gave openMHA the sound device, so an openMHA crash meant
silence: 2.2-4.2 s at first, and 2.1-2.5 s after profiling removed SLM's growing back-off, a fixed 3 s
wait, and a restart at default volume ([engineering log](docs/engineering-log.md#recovery-profiled-and-cut-2026-12-09)).
To get below that, openMHA had to stop owning the device. [`hearing-guard`](guard/hearing-guard.c),
about 760 lines of C, now does:
- every 16 ms it hands openMHA the input block by **QNX message passing** (`MsgReply`) and waits for the
  processed block, with a deadline (`TimerTimeout`, 14 ms);
- if the block is late or openMHA is gone (a `_PULSE_CODE_DISCONNECT` pulse), it plays the input itself
  in that block;
- it limits **every** sample to the ceiling itself, whatever openMHA sends (NaN becomes 0);
- its channel has a **fixed priority**, so openMHA's messages cannot pull it down to openMHA's priority;
- it serves only openMHA's user (`ConnectClientInfo`), and only one client.

openMHA reaches it through a new IO library, `MHAIOqnxmsg` ([patch 0008](docs/porting.md)), which
reconnects by itself when the guard or io-snd restarts. openMHA no longer restarts with them, so the
wearer's settings never leave it.

## Why QNX

| What a hearing aid needs | The QNX part that provides it |
|---|---|
| No silence when the processing fails | **Message passing** between openMHA and the guard: a send-receive-reply exchange per block, a receive deadline, and pulses when a client dies or is killed |
| No silence when other software runs | **Priority scheduling**: sound service 55-60, guard 53, openMHA 50, set in each component's configuration. Two CPU hogs at priority 51 starve openMHA, not the sound |
| A hung processing is stopped, a starved one is not | **`/proc` thread state** (`devctl(DCMD_PROC_TIDSTATUS)`): the guard's watchdog asks the kernel what openMHA's audio thread is doing: stopped, blocked or spinning gets SIGKILL, only starved of CPU gets waited for ([table](docs/architecture.md#hearing-guard)) |
| One part cannot be turned against another | **Users and `procmgr` abilities**: openMHA, the guard and `/dev/mha` run as three users. The guard keeps two locked abilities: reading openMHA's thread state, and sending it SIGKILL, no other signal (`PROCMGR_AID_SIGNAL` with a subrange). openMHA's user cannot signal the guard |
| openMHA cannot reach the sound card, even as root | A **security policy** (`secpol`, [`hearing.policy`](target/secpol/hearing.policy)) on the `SECPOL=secure` image: SLM starts each service under its own type, and openMHA's type has no connection to io-snd, no signals and no path to register, whatever its uid. Recorded with `secpolgenerate`, enforced by procnto, 81 of 81 checks pass under it ([details](docs/architecture.md#security-policy-secpolsecure)) |
| A failed part comes back on its own | **System Launch and Monitor**: start order, session dependencies, restart with no back-off ([`slm-hearing.xml`](target/slm-hearing.xml)) |
| Limits hold, whoever asks | A **resource manager** at `/dev/mha` that any user may open but whose rules decide every write, a control token only openMHA's user and root can read, and the guard's own ceiling that no control path reaches |
| Starts at power-on with no one at a keyboard | A **`mkqnximage`** image that brings the chain up at boot ([`50-image.sh`](scripts/50-image.sh)) |

In openMHA's usual set-up the processing owns the sound device, so its crash is silence. Here it is one
process among several, separated by the microkernel and talking by messages with deadlines, so its
crash costs 1.6-4.0 s of unprocessed, limited sound in these runs, not silence.

## The wearer's controls, and what they cannot do

```sh
/data/hearing                    # program, volume, levels, ceiling, guard status, processes
/data/hearing volume up          # +3 dB
/data/hearing program noisy      # less low-frequency gain, where most background noise is
/data/hearing volume 5           # hearing: refused: ... = 5 is outside the allowed range [-40, 0]
/data/hearing log                # what SLM restarted and what the guard did
```

Every change goes through `/dev/mha`, a QNX resource manager ([`mha-resmgr`](mha-resmgr)):
- the wearer's volume (up to 0 dB) and compression program (gains -10 … 30 dB) can change within limits;
- recording can be switched on and off;
- everything else is read-only: output ceiling, calibration, processing chain, audio IO and priority;
- a write is applied whole or not at all, even if openMHA rejects a later line of it.

openMHA's configuration language can name one setting in many ways (white space around dots, `$[..]`,
`${..}`, `?addsubst`), and two ways around a text filter were found and closed: the rules check each
line in the exact form openMHA's parser will see, and send that form
([architecture](docs/architecture.md#control-path-and-rules)). openMHA patch 0007 gives its control port
a token only openMHA's user and root can read, so another user's program cannot go around `/dev/mha`.

## Where this fits

- **Hearing assistance in the car.** Cars already reinforce voices between seat rows (in-car
  communication) on the same kind of cockpit platform that QNX runs. A chain that adapts to one
  listener's hearing, that keeps playing when its processing fails and never passes its output ceiling, is a feature
  a supplier could add to a QNX cockpit. The guard pattern, a small monitor the complex part cannot
  configure, is the one such systems already use for safety functions.
- **Hearing research platforms.** openMHA's users run it on portable research devices. A QNX target
  gives them a supervised process model, priorities that hold under load, and failures that do not end
  a listening session.
- **Assistive listening in halls and clinics**, where a dropout means a missed sentence for everyone on
  the system.

## Measured results

All from this project's own software on QNX 8.0 in QEMU 11.1 (TCG, Windows 11 host). Emulation sets the
timing, so these numbers describe this setup, not QNX on hardware.

**Compression and output ceiling**: level steps through the hearing chain on QNX
([`file-tests.sh`](target/file-tests.sh), [`levels_report.py`](tools/levels_report.py),
[output](docs/results/file-tests.md)):

| input (dB RMS re full scale) | -60 | -40 | -20 | -6 | -1.9 (peak 0.99) |
|---|---|---|---|---|---|
| gain | +1.5 dB | -3.5 dB | -8.5 dB | -12.7 dB | -15.7 dB |
| output peak (ceiling 0.2) | 0.0023 | 0.0176 | 0.0992 | 0.2000 | 0.2000 |

Soft sounds get more gain than loud ones, and the output never passes the ceiling.

**Delay through the processing** (an impulse through the same chain on QNX, at four block sizes;
[output](docs/results/file-tests.md)):

| block | 16 ms | 5.3 ms | 2 ms | 1 ms |
|---|---|---|---|---|
| processing delay | 21.3 ms | 10.7 ms | 5.3 ms | 2.7 ms |

Hearing aids aim for a total delay of about 10 ms or less, which the processing reaches from 2 ms
blocks down. The live chain uses 16 ms blocks, because shorter blocks drop audio under QEMU's emulated
sound card ([engineering log](docs/engineering-log.md#block-size)); on hardware the target is 1-2 ms.
Processing speed under emulation is in [`file-timing-qnx.txt`](docs/results/file-timing-qnx.txt): 3.2
times real time at 16 ms blocks and 0.9 times at 1 ms blocks in the latest run (it varies by up to about
1x between runs; see the engineering log).

**End to end, microphone to speaker, in the live chain** ([`delay-test.sh`](target/delay-test.sh): the guard
plays clicks in place of the microphone and finds them in openMHA's output): **80 ms**. Of that, openMHA's
processing is 21.3 ms, its answer to each block 11.0 ms, and io-snd's playback queue 47.9 ms (three 16 ms
periods) ([output](docs/results/delay-qnx.txt)). That is far from a hearing aid's 10 ms. Most of it is
block size and buffering that QEMU's emulated sound card needs, and it is what real hardware with 1-2 ms
blocks would cut.

**Steady state, no faults, 60 s**: 3779 blocks, 33 of them (0.9%) played from the fallback (24 of
those because openMHA's answer came after the guard's 14 ms deadline), 0 silent ([output](docs/results/steady-state-qnx.txt)).

**openMHA's own scheduling**, without the guard: under two CPU hogs at priority 20 for 20 s, its audio
thread at SCHED_FIFO 50 processed all 1510 expected blocks, against 315 of 1567 at default priority
([measurements](docs/results/measurements.jsonl), with the earlier runs).

**How long openMHA takes per block, as the kernel saw it**: QNX ships only instrumented kernels, so
[`trace-blocks.sh`](host/trace-blocks.sh) records the running chain with `tracelogger` and
[`trace_blocks.py`](tools/trace_blocks.py) times each block from the kernel's thread-state events: from
openMHA receiving the guard's reply (the input) to its next `MsgSend` (the output). Over three 10 s
traces: median 4.6-5.3 ms, 99th percentile 9.6-10.4 ms, against the guard's 14 ms deadline. By that
measure 1 or 2 blocks in each 624 came after the deadline ([output](docs/results/trace-blocks-qnx.txt)).
The guard played its fallback for more of them (17 in the first trace), because its deadline starts
when it captures the block, and so also counts handing the block to openMHA and the wait until
openMHA's thread runs, which the trace leaves out.

**Port**: openMHA, libopenmha and 110 plugins build for QNX 8.0, and **all 233 unit tests in openMHA's
14 test runners pass on QNX**, including 5 for the new `MHAIOqnxmsg` ([output](docs/results/unit-tests-qnx.txt)).
The same build as a [qnx-ports](qnx-ports) port (`make -C ports/openMHA install check`) ran `00-gain` and
passed 113 of 113 libopenmha tests on the target.

**On the target**: [`test-hearing.sh`](target/test-hearing.sh) passes 77 of 77 checks
([output](docs/results/test-hearing-qnx.txt)). They cover every rule and known bypass, the control token,
a flood of refused messages at the guard, the three services as three users (openMHA 1500, the guard
1501, `/dev/mha` 1502) and the guard's locked abilities (`priv-probe`), every fault above with the
wearer's settings kept, the compressed fallback, a tampered settings file, a rolled-back write, and the
`hearing` command. On the `SECPOL=secure` image it passes 81 of 81
([output](docs/results/test-hearing-secure-qnx.txt)).

**On any computer**, in [CI](.github/workflows/ci.yml) under AddressSanitizer and UBSan:
- the `/dev/mha` rules ([`policy.c`](mha-resmgr/policy.c)): a table of 64 cases, a property test that
  compares every accepted line with an independent model of openMHA's parser over millions of random
  lines, and a libFuzzer target;
- the guard's output stage ([`guard_dsp.h`](guard/guard_dsp.h)): for millions of samples of any bit
  pattern (NaN, infinities included), every output sample is finite and within the ceiling.

## Codelab: sound on QNX 8.0 in QEMU

[`codelab/qnx-audio-qemu.md`](codelab/qnx-audio-qemu.md) is a 75-minute hands-on lab in the format of
[QNX's codelabs](https://qnx.github.io/codelabs/), and needs no openMHA build. It goes from a silent
VM to a supervised real-time audio app:
- give QEMU a virtio sound card and start io-snd;
- play a tone, then loop the microphone back, with QNX's libasound;
- keep audio running under CPU load with SCHED_FIFO;
- supervise it with SLM;
- guard one setting with a small resource manager;
- keep sound playing while the processing crashes, with a small guard process over message passing:
  `MsgSend`/`MsgReply` per block and a deadline on `MsgReceive` (the design of `hearing-guard`, in
  under 190 lines).

Every step has been run on QNX 8.0, and the outputs shown are from that run. Under two CPU hogs, the
loopback processed 310 of 1875 blocks at default priority and 1870 of 1875 at SCHED_FIFO 50.

## What is in this repository

| Path | What it is |
|---|---|
| [`guard/`](guard) | `hearing-guard`: owns the sound device, fallback, ceiling, watchdog; its message protocol; host tests |
| [`patches/openmha/`](patches/openmha) | 9 patches to openMHA: QNX build support, the ALSA plugin on QNX's libasound, a robust audio loop, the control token, sound IO by message passing ([details](docs/porting.md)) |
| [`patches/qnx-virtio-snd/`](patches/qnx-virtio-snd) | 2 fixes to the virtio sound driver: QEMU 11 period completion, driver thread priorities |
| [`mha-resmgr/`](mha-resmgr) | `/dev/mha`: the resource manager, its rules ([`policy.c`](mha-resmgr/policy.c)) and their host tests |
| [`target/hearing`](target/hearing) | The wearer's command: status, volume, programs, live level meter, restart log |
| [`target/slm-hearing.xml`](target/slm-hearing.xml) | QNX SLM configuration: start order, dependencies, restart policy |
| [`target/hearing-live.cfg`](target/hearing-live.cfg) | The hearing-aid chain (openMHA configuration) |
| [`target/secpol/hearing.policy`](target/secpol/hearing.policy) | QNX security policy for the `SECPOL=secure` image: a type per service |
| [`target/`](target) | Everything else that runs on QNX: start-up, tests, measurements |
| [`qnx-ports/`](qnx-ports) | openMHA as a [qnx-ports/build-files](https://github.com/qnx-ports/build-files) port (`make -C ports/openMHA install`) |
| [`scripts/`](scripts) | Reproducible host build: fetch and patch, cross-compile, image |
| [`host/`](host) | Boot QEMU, run every measurement and the kernel trace, rewrite `docs/results` |
| [`docs/`](docs) | [Architecture](docs/architecture.md), [porting notes](docs/porting.md), [engineering log](docs/engineering-log.md), [results](docs/results) |

## Evidence of QNX use

- **QNX message passing.** [`hearing-guard.c`](guard/hearing-guard.c): `ChannelCreate` with
  `_NTO_CHF_FIXED_PRIORITY`, `dispatch_create_channel`, `name_attach`, `MsgReceive` with `TimerTimeout`,
  `MsgReplyv`, `ConnectClientInfo`, disconnect and unblock pulses. openMHA's side:
  `name_open`/`MsgSendv` in `MHAIOqnxmsg` ([patch 0008](docs/porting.md)).
- **QNX resource manager.** [`mha-resmgr.c`](mha-resmgr/mha-resmgr.c): `resmgr_attach`, `iofunc_*`, a
  custom OCB, `resmgr_msgread`.
- **QNX System Launch and Monitor.** [`slm-hearing.xml`](target/slm-hearing.xml), with wrappers for
  io-snd, which daemonizes ([`io-snd-run.sh`](target/io-snd-run.sh)).
- **QNX sound architecture.** io-snd through QNX's `libasound`; driver threads created with
  `ado_thread_create()` at io-snd's configured priorities, which the image raises to 60 and 56.
- **QNX toolchain and build files.** openMHA's `configure` gains a `QNX` platform using
  `x86_64-pc-nto-qnx8.0.0-g++` ([patch 0001](patches/openmha/0001-Add-QNX-Neutrino-8.0-cross-compile-support.patch)).
- **QNX system image.** [`scripts/50-image.sh`](scripts/50-image.sh) uses `mkqnximage` snippets to start
  the chain at boot.
- **QNX security policies.** [`target/secpol/hearing.policy`](target/secpol/hearing.policy), recorded with
  `secpolgenerate` on a `--secpol=develop` image and enforced with `mkqnximage --secpol=secure
  --policy=`; `<SLM:type>` per service; checked with `secpol -f capability` and `on -T`
  ([results](docs/results/secpol-qnx.txt)).
- **QNX users and abilities.** [`guard_priv.h`](guard/guard_priv.h): `procmgr_ability()` with
  `PROCMGR_AID_XPROCESS_QUERY`, a SIGKILL-only `PROCMGR_AID_SIGNAL` subrange and `PROCMGR_AID_SETUID`
  denied, all locked before `setuid`; [`priv-probe.c`](guard/priv-probe.c) shows the result.
- **QNX scheduling.** SCHED_FIFO audio threads; load tests with `on -p`, permission tests with
  `on -u qnxuser`.
- **QNX instrumented kernel and tracing.** `tracelogger` on the target and `traceprinter` on the host
  ([`trace-blocks.sh`](host/trace-blocks.sh)) time openMHA's answer to every block from the kernel's own
  thread-state events.
- **On target.** Every test and measurement above ran on QNX 8.0 ([results](docs/results)).

## Build

Host: Linux x86_64, or WSL2 (Ubuntu 22.04). You need:
- **QNX SDP 8.0**, with the io-snd, libasound, sound utilities and mkqnximage packages. Tested with the
  October 2026 updates; the compiler is gcc 12.2.0 (`x86_64-pc-nto-qnx8.0.0`).
- git, curl, make and python3.
- To run the image: **QEMU 8.2 or later**, for `virtio-sound-pci`. Tested with QEMU 11.1 on Windows.
  Ubuntu 22.04's own QEMU 6.2 is too old.

```sh
source ~/qnx800/qnxsdp-env.sh
git clone https://github.com/usv240/openmha-qnx && cd openmha-qnx
scripts/build-all.sh ~/.ssh/id_ed25519.pub      # 6-8 min with 4 jobs; output in ~/openmha-qnx-work
```

`build-all.sh` runs these steps, each of which can also run on its own:

1. `10-fetch.sh` clones openMHA and qnx-virtio-snd at pinned commits and applies `patches/`.
2. `20-deps.sh` cross-builds libsndfile 1.2.2 and googletest 1.14.0. Downloads are checked by SHA-256.
3. `30-openmha.sh` runs `./configure --platform=QNX` and `make`, then builds the unit-test runners.
4. `40-sound.sh` builds the virtio driver, `hearing-guard`, `mha-resmgr` and the test tools, and stages
   io-snd and SLM from your SDP.
5. `50-image.sh` builds the QNX 8.0 QEMU image with the hearing-aid chain on `/data`.

`JOBS=8 scripts/build-all.sh …` builds faster. Each compiler job needs about 1 GB of memory.

The image with the security policy enforced (needs the SDP's "Security Policy" package), after a build:

```sh
SECPOL=secure scripts/50-image.sh ~/.ssh/id_ed25519.pub    # ~/openmha-qnx-work/image-secure/output
```

`SECPOL=develop` builds an image that records a new policy instead ([how](docs/architecture.md#security-policy-secpolsecure)).

## Run

Linux:

```sh
host/run-qemu.sh none                       # image from ~/openmha-qnx-work/image/output
ssh -p 2222 root@127.0.0.1                  # with the key you gave build-all.sh
```

Windows (image built in WSL):

```powershell
.\host\run-qemu.ps1 -Image \\wsl$\Ubuntu-22.04\home\<you>\openmha-qnx-work\image\output -Audio silent
ssh -i ~\.ssh\<key> -p 2222 root@127.0.0.1
```

The chain is already running: SLM started it at boot. On the target:

```sh
/data/hearing                  # status, including what the guard is playing
/data/hearing watch            # live input and output level meter
sh /data/test-hearing.sh       # 77 checks: rules, bypasses, token, guard, every fault, kept settings
sh /data/recovery-time.sh 3    # what the wearer hears after each fault
sh /data/load-test.sh          # CPU hogs below and above openMHA's priority
sh /data/file-tests.sh         # compression, ceiling, delay and speed at four block sizes
sh /data/run-unit-tests.sh     # openMHA's unit tests on QNX
```

From the host, `host/collect-results.sh` runs all of these and rewrites `docs/results`;
`host/trace-blocks.sh` adds the kernel trace (it needs `traceprinter` from the SDP).

To hear it, boot with your own speakers and microphone: `host/run-qemu.sh pa`, or `-Audio dsound` on
Windows. Use headphones: laptop speakers next to the laptop microphone can howl.

## Limitations

- So far it has run only in QEMU; real hardware is next.
- With real host audio (Windows DirectSound), about 1-3% of blocks are lost to host timing, whatever
  the QEMU buffer setting. With QEMU's timed backend the same chain loses almost nothing.
- The live chain uses 16 ms blocks, and the delay from microphone to speaker is 80 ms (see above).
- The fallback is the microphone signal at a fixed gain through a simple broadband compressor (3:1 above
  -20 dBFS), then limited: audible and not too loud, but not the wearer's own 2-band fitting. Under QEMU
  about 1 block in 100 misses its deadline and is played that way.
- The default image runs SLM and io-snd as root. The `SECPOL=secure` image confines them by type, but
  its policy was recorded from what the tests do, for this QEMU image; anything else it refuses until
  added.
- The compression programs are demonstrations, not fittings.

## Credits

- openMHA: HörTech gGmbH and Hörzentrum Oldenburg gGmbH.
- qnx-virtio-snd: Adrian Ferguson (Midknight56).

See [NOTICE.md](NOTICE.md).
