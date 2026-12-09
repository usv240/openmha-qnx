# openmha-qnx: a hearing-aid chain on QNX 8.0 that comes back from a crash in seconds

When a hearing aid's software crashes, its wearer hears nothing until it restarts. They may then hear
it at the wrong volume, or louder than they can stand.

This repository ports [openMHA](https://github.com/HoerTech-gGmbH/openMHA), the open-source
hearing-aid signal-processing platform used in hearing research, to **QNX 8.0**. It then builds the
rest of a hearing aid around it from QNX parts. **Kill any part of the chain in mid-sentence and the
sound is back in 2 to 4 seconds, at the wearer's own volume. Only root can raise the output past its
limit.**

```
microphone ─► virtio-snd ─► io-snd ─► openMHA ─► io-snd ─► virtio-snd ─► speaker
                                        ▲          (2-band compression, volume,
                       /dev/mha ────────┘           hard output ceiling)
           (QNX resource manager: the wearer's controls, and the limits on them)

     QNX System Launch and Monitor starts all three in order and restarts any that dies.
```

Category: **Open-Source Contribution & Ports**. Runs in QEMU (x86_64) on QNX 8.0. Built from scratch
with one command, then tested on the image that build produced.

> A software port and a demonstration. Not a medical device, not fitted or validated for anyone's
> hearing.

## What happens when something breaks

5 rounds each on the image from a clean build ([`recovery-time.sh`](target/recovery-time.sh), [output](docs/results/recovery-time-qnx.txt); audio is read
from the sound driver's own byte counter, so the measurement does not depend on the parts under test):

| fault | sound back after | settings after restart |
|---|---|---|
| `kill -9` of openMHA (the signal processing) | **2.1-2.5 s** | the wearer's, from the first block ([test](target/test-hearing.sh)) |
| io-snd (the QNX sound service) aborts | **2.8-3.7 s** | the wearer's |
| `kill -9` of `/dev/mha` (the control manager) | sound never stops | unchanged |

When this was first measured ([output](docs/results/recovery-time-before-tuning.txt)), an openMHA crash cost 2.2-4.2 s of silence, an io-snd crash 5.1-9.1 s, and each restart in the same
minute was slower than the one before. Recovery also passed through a few seconds at the
configuration's default volume before the wearer's setting came back. Profiling found three causes,
and each was fixed:

1. **SLM's restart back-off grows with every restart.** Set to 0; `slm -R 10/min` still stops a
   component that keeps crashing.
2. **The control manager waited a fixed 3 s.** It now starts as soon as openMHA does and connects
   in 0.1 s steps.
3. **openMHA started at its defaults.** It now loads the wearer's kept settings before it starts
   processing. They are checked against the same rules as `/dev/mha` (`mha-resmgr -C`).

## The wearer's controls, and what they cannot do

```sh
/data/hearing                    # program, volume, input/output level, ceiling, audio health, processes
/data/hearing volume up          # +3 dB
/data/hearing program noisy      # less low-frequency gain, where most background noise is
/data/hearing volume 5           # hearing: refused: ... = 5 is outside the allowed range [-40, 0]
```

Every change goes through `/dev/mha`, a QNX resource manager ([`mha-resmgr`](mha-resmgr)):
- The wearer's volume (up to 0 dB) and compression program (gains -10 … 30 dB) can change within limits.
- Recording can be switched on and off.
- Everything else is read-only: output ceiling, calibration, processing chain, audio device and priority.

openMHA's configuration language can name a setting in many ways. It trims white space around dots,
expands `$[..]` substitutions and `${..}` variables, and has `?read`, `?addsubst` and `?save`. A filter
that compares text can be walked around, and two such bypasses were found and closed while building
this. The rules now check each line in the canonical form openMHA's parser will see, and send that
form ([architecture](docs/architecture.md#control-path-and-rules)).

openMHA patch 0007 gives openMHA's control port a token that only root can read, so no other user's
process can go around `/dev/mha` (checked as `qnxuser` on the target).

## Why QNX

| What a hearing aid needs | The QNX part that provides it |
|---|---|
| Sound keeps flowing while other software runs | Priority scheduling. openMHA's audio thread runs at SCHED_FIFO 50, and the sound driver's threads at io-snd's configured priorities ([driver patch](patches/qnx-virtio-snd/0002-Run-driver-threads-at-io-snd-s-configured-priorities.patch)). Under two CPU hogs it processed 4006 of 4015 blocks, against 274 of 4018 at default priority. |
| A crash costs seconds, not the day | System Launch and Monitor. Dependencies make an io-snd restart take openMHA and `/dev/mha` with it ([`slm-hearing.xml`](target/slm-hearing.xml)). |
| Limits hold, whoever asks | A resource manager at a path in the OS namespace (`/dev/mha`), with POSIX permissions, plus the root-only control token. |
| Starts on power-up with no one at a keyboard | A `mkqnximage` image whose start-up script brings the chain up at boot ([`50-image.sh`](scripts/50-image.sh)). |

**Where this is useful.** The same chain fits anywhere QNX already processes sound in real time:
- speech enhancement and hearing assistance in a vehicle cabin;
- assistive-listening systems in halls and clinics;
- research hearing platforms that need repeatable timing and a supervised process model.

openMHA already runs there on Linux. This port gives it a QNX target, with the supervision and policy
layer such systems need.

## Measured results

All from this project's own software on QNX 8.0 in QEMU 11.1 (TCG, Windows 11 host). Raw output is in
[`docs/results/`](docs/results). Emulation sets the timing, so these numbers describe this setup, not
QNX on hardware.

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

Processing speed under emulation (TCG, with the live chain running alongside, three runs) was:
- 2.6-3.3 times real time at 16 ms blocks;
- 0.6-1.1 times at 1 ms blocks, the edge of real time for this emulated CPU.

**Port**: openMHA, libopenmha and 109 plugins build for QNX 8.0. **All 228 unit tests in openMHA's 14
test runners pass on QNX** ([output](docs/results/unit-tests-qnx.txt)). The build itself lists which
test directories it built and why any were skipped
([`unit-test-dirs.txt`](docs/results/unit-test-dirs.txt)).

**On the target**: [`test-hearing.sh`](target/test-hearing.sh) passes 52 of 52 checks on the
clean-built image ([output](docs/results/test-hearing-qnx.txt)). They cover:
- every rule;
- every known bypass;
- the control token, as a non-root user;
- recovery from each crash, with the wearer's settings kept;
- a tampered settings file;
- the `hearing` command.

**On any computer**: the `/dev/mha` rules are plain C ([`policy.c`](mha-resmgr/policy.c)), tested with
no QNX needed ([`mha-resmgr/tests`](mha-resmgr/tests)):
- a table of 61 cases;
- a property test that compares every accepted line against an independent model of openMHA's
  parser, over millions of random lines;
- a libFuzzer target.

All run in [CI](.github/workflows/ci.yml).

## Codelab: sound on QNX 8.0 in QEMU

[`codelab/qnx-audio-qemu.md`](codelab/qnx-audio-qemu.md) is a one-hour hands-on lab in the format of
[QNX's codelabs](https://qnx.github.io/codelabs/), and needs no openMHA build. It goes from a silent
VM to a supervised real-time audio app:
- give QEMU a virtio sound card and start io-snd;
- play a tone, then loop the microphone back, with QNX's libasound;
- keep audio running under CPU load with SCHED_FIFO;
- supervise it with SLM;
- guard one setting with a small resource manager.

Every step has been run on QNX 8.0, and the outputs shown are from that run. Under two CPU hogs, the
loopback processed 310 of 1875 blocks at default priority and 1870 of 1875 at SCHED_FIFO 50.

## What is in this repository

| Path | What it is |
|---|---|
| [`patches/openmha/`](patches/openmha) | 7 patches to openMHA: QNX build support, the ALSA plugin on QNX's libasound, a robust audio loop, the control token ([details](docs/porting.md)) |
| [`patches/qnx-virtio-snd/`](patches/qnx-virtio-snd) | 2 fixes to the virtio sound driver: QEMU 11 period completion, driver thread priorities |
| [`mha-resmgr/`](mha-resmgr) | `/dev/mha`: the resource manager, its rules ([`policy.c`](mha-resmgr/policy.c)) and their host tests |
| [`target/hearing`](target/hearing) | The wearer's command: status, volume, programs, live level meter, restart log |
| [`target/slm-hearing.xml`](target/slm-hearing.xml) | QNX SLM configuration: start order, dependencies, restart policy |
| [`target/hearing-live.cfg`](target/hearing-live.cfg) | The hearing-aid chain (openMHA configuration) |
| [`target/`](target) | Everything else that runs on QNX: start-up, tests, measurements |
| [`scripts/`](scripts) | Reproducible host build: fetch and patch, cross-compile, image |
| [`host/`](host) | Boot QEMU, run measurements, make the report |
| [`docs/`](docs) | [Porting notes](docs/porting.md), [architecture](docs/architecture.md), [engineering log](docs/engineering-log.md), [results](docs/results) |

## Evidence of QNX use

- **QNX toolchain and build files.** openMHA's `configure` gains a `QNX` platform that uses
  `x86_64-pc-nto-qnx8.0.0-g++` ([patch 0001](patches/openmha/0001-Add-QNX-Neutrino-8.0-cross-compile-support.patch)).
- **QNX sound architecture.** openMHA talks to `io-snd` through QNX's `libasound`
  ([patches 0002-0006](docs/porting.md)). The driver threads use `ado_thread_create()` at io-snd's
  configured priorities.
- **QNX resource manager.** [`mha-resmgr.c`](mha-resmgr/mha-resmgr.c) uses `resmgr_attach`, `iofunc_*`,
  a custom OCB and `resmgr_msgread`.
- **QNX System Launch and Monitor.** See [`slm-hearing.xml`](target/slm-hearing.xml). The wrappers
  handle io-snd, which daemonizes ([`io-snd-run.sh`](target/io-snd-run.sh)), and the shared rules file
  ([`mha-rules.args`](target/mha-rules.args)).
- **QNX system image.** [`scripts/50-image.sh`](scripts/50-image.sh) uses `mkqnximage` snippets to start
  the chain at boot.
- **QNX scheduling.** The audio thread runs at SCHED_FIFO. The load tests use `on -p`
  ([`hog.sh`](target/hog.sh)), and the token test uses `on -u qnxuser`.
- **On target.** Every test and measurement above ran on QNX 8.0.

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
scripts/build-all.sh ~/.ssh/id_ed25519.pub      # about 9 min with 4 jobs; output in ~/openmha-qnx-work
```

`build-all.sh` runs these steps, each of which can also run on its own:

1. `10-fetch.sh` clones openMHA and qnx-virtio-snd at pinned commits and applies `patches/`.
2. `20-deps.sh` cross-builds libsndfile 1.2.2 and googletest 1.14.0. Downloads are checked by SHA-256.
3. `30-openmha.sh` runs `./configure --platform=QNX` and `make`, then builds the unit-test runners.
4. `40-sound.sh` builds the virtio driver, `mha-resmgr` and the test tools, and stages io-snd and SLM
   from your SDP.
5. `50-image.sh` builds the QNX 8.0 QEMU image with the hearing-aid chain on `/data`.

`JOBS=8 scripts/build-all.sh …` builds faster. Each compiler job needs about 1 GB of memory.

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
/data/hearing                  # status
/data/hearing watch            # live input and output level meter
cat /dev/mha                   # the manager: rules, kept settings, counters
sh /data/test-hearing.sh       # 52 checks: rules, bypasses, token, recovery, kept settings, hearing command
sh /data/recovery-time.sh 3    # silence after killing each component, and where the time goes
sh /data/file-tests.sh         # compression, ceiling, delay and speed at four block sizes
sh /data/run-unit-tests.sh     # openMHA's unit tests on QNX
```

To hear it, boot with your own speakers and microphone: `host/run-qemu.sh pa`, or `-Audio dsound` on
Windows. Use headphones: laptop speakers next to the laptop microphone can howl.

## Limitations

- So far it has run only in QEMU; real hardware is next.
- With real host audio (Windows DirectSound), about 1-3% of blocks are lost to host timing, whatever
  the QEMU buffer setting. With QEMU's timed backend the same chain loses almost nothing.
- The live chain uses 16 ms blocks (see the delay results above).
- All services run as root in the demo image. Product images would run each one as its own user.
- The compression programs are demonstrations, not fittings.

## Credits

- openMHA: HörTech gGmbH and Hörzentrum Oldenburg gGmbH.
- qnx-virtio-snd: Adrian Ferguson (Midknight56).

See [NOTICE.md](NOTICE.md).
