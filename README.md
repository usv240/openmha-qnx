# openmha-qnx: the open Master Hearing Aid on QNX 8.0

A port of [openMHA](https://github.com/HoerTech-gGmbH/openMHA), the open-source hearing-aid signal
processing platform, to **QNX 8.0**. On top of the port it adds a complete, self-recovering
hearing-aid audio chain built from QNX parts:

```
microphone ─► virtio-snd ─► io-snd ─► openMHA ─► io-snd ─► virtio-snd ─► speaker
                                        ▲          (2-band compression, volume,
                       /dev/mha ────────┘           hard output ceiling)
           (QNX resource manager: rules on what may be changed)

     QNX System Launch and Monitor starts all three in order and restarts any that dies.
```

Runs today in QEMU (x86_64) on QNX 8.0. Category: **Open-Source Contribution & Ports**.

> This is a software port and a demonstration. It is not a medical device and has not been fitted
> or validated for anyone's hearing.

## Why a hearing aid, and why QNX

A hearing aid is a small real-time system: sound must leave the device within milliseconds of arriving,
it must never stop, and it must never get loud enough to harm the wearer. On a general-purpose system
those three properties depend on nothing else on the device misbehaving. This project uses QNX to make
each one a property of the system instead:

| Hearing-aid requirement | What enforces it here | Measured (see [Results](#results)) |
|---|---|---|
| Audio keeps flowing while other software runs | openMHA's audio thread at SCHED_FIFO 50; driver threads at io-snd's priorities | Under two CPU hogs: 4006 of 4015 blocks processed at FIFO 50, 274 of 4018 at default priority |
| Nothing may change the output limit | `/dev/mha`, a QNX resource manager, is the only way in; openMHA's control port is bound to 127.0.0.1 | 27/27 checks: volume cap, ceiling locked, `?read` bypass refused |
| A crash must not end the sound | QNX SLM restarts io-snd, openMHA and `/dev/mha` in dependency order | Audio back 4-5 s after killing openMHA, 7-10 s after an io-snd crash |
| Output never exceeds a set level | openMHA's output soft clip + hard limit, locked by `/dev/mha` | Peak never above 0.2 full scale for inputs up to 0.99 |

openMHA is used in hearing research labs and on portable research hearing aids. QNX already runs where
sound processing must be dependable (vehicles, medical and industrial devices). This port puts a
research-grade hearing-aid algorithm library on that foundation.

## What is in this repository

| Path | What it is |
|---|---|
| [`patches/openmha/`](patches/openmha) | 5 patches to openMHA: QNX build support, ALSA I/O plugin on QNX's libasound, a robust audio loop ([details](docs/porting.md)) |
| [`patches/qnx-virtio-snd/`](patches/qnx-virtio-snd) | 2 fixes to the virtio sound driver: QEMU 11 period completion, driver thread priorities |
| [`mha-resmgr/mha-resmgr.c`](mha-resmgr/mha-resmgr.c) | `/dev/mha`: QNX resource manager that checks every setting change against limit and deny rules |
| [`target/slm-hearing.xml`](target/slm-hearing.xml) | QNX SLM configuration: start order, dependencies, restart policy |
| [`target/hearing-live.cfg`](target/hearing-live.cfg) | The hearing-aid chain (openMHA configuration) |
| [`target/`](target) | Everything else that runs on QNX: start-up, tests, measurements |
| [`scripts/`](scripts) | Reproducible host build: fetch + patch, cross-compile, image |
| [`host/`](host) | Boot QEMU, talk to the VM, run measurements |
| [`docs/`](docs) | [Porting notes](docs/porting.md), [architecture](docs/architecture.md), [engineering log](docs/engineering-log.md), raw results |

## Evidence of QNX use

- **QNX toolchain and build files**: openMHA's `configure` gains a `QNX` platform using
  `x86_64-pc-nto-qnx8.0.0-g++` ([patch 0001](patches/openmha/0001-Add-QNX-Neutrino-8.0-cross-compile-support.patch)).
  The plugin build adds `-D_QNX_SOURCE` for QNX's ALSA-compatible `libasound` ([patch 0002](patches/openmha/0002-Build-the-ALSA-io-plugin-on-QNX.patch)).
- **QNX sound architecture**: openMHA talks to `io-snd` through QNX's `libasound` (`MHAIOalsa`).
  The driver threads use io-snd's `ado_thread_create()` and the configured `data_thread_prio` and
  `intr_thread_prio` ([patch](patches/qnx-virtio-snd/0002-Run-driver-threads-at-io-snd-s-configured-priorities.patch)).
- **QNX resource manager**: `mha-resmgr.c` uses `resmgr_attach`, `iofunc_*`, a custom OCB and `resmgr_msgread`.
- **QNX System Launch and Monitor**: [`slm-hearing.xml`](target/slm-hearing.xml) and the io-snd wrapper [`io-snd-run.sh`](target/io-snd-run.sh).
- **QNX system image**: [`scripts/50-image.sh`](scripts/50-image.sh) builds a QNX 8.0 image with `mkqnximage` that starts the chain at boot.
- **QNX scheduling**: SCHED_FIFO for the audio thread; load tests with `on -p` ([`target/hog.sh`](target/hog.sh)).
- **On target**: all openMHA unit tests ([output](docs/results/unit-tests-qnx.txt)) and all measurements ran on QNX 8.0.

## Results

All numbers come from this project's own software on QNX 8.0 in QEMU 11.1 (TCG, Windows 11 host). The
host sets the timing under emulation, so these describe this setup, not QNX on hardware.

**Port**: openMHA builds for QNX 8.0 (mha, libopenmha, 109 plugins). **228 unit tests in 14 runners
pass** on QNX ([output](docs/results/unit-tests-qnx.txt)); one runner (compiler_id) is skipped because
it needs Boost.Predef. The `00-gain` example measured -10.000 / +10.000 dB exactly.

**Compression on live microphone input** (recorded on QNX; output before the ceiling):

| input dBFS | -80.5 | -75.5 | -55.0 | -42.0 | -30.9 |
|---|---|---|---|---|---|
| gain dB | +11.3 | +9.8 | +4.2 | -0.7 | -1.9 |

Soft sounds get more gain than loud ones, which is what a hearing aid's compressor is for.

**Output ceiling** (level-step file through the same chain, [`hearing-file.cfg`](target/hearing-file.cfg)):

| input dB RMS | -60 | -40 | -20 | -6 | 0 (peak 0.99) |
|---|---|---|---|---|---|
| output peak | 0.0023 | 0.0132 | 0.0744 | 0.2000 | 0.2000 |

**Priority isolation** (60 s windows, two CPU hogs at priority 20, 16 ms blocks):

| openMHA audio thread | blocks processed / expected | audio lost |
|---|---|---|
| SCHED_FIFO 50, idle system | 3756 / 3759 | ~60 ms |
| SCHED_FIFO 50, under load | 4006 / 4015 | ~150 ms |
| default priority, under load | 274 / 4018 | ~60 s |

**Recovery under SLM** ([`recovery-time.sh`](target/recovery-time.sh); audio measured at the driver):

| fault | effect |
|---|---|
| `kill -9` of `/dev/mha` | audio does not stop; manager back with the same rules |
| `kill -9` of openMHA | audio back after 4-5 s |
| SIGABRT of io-snd | audio back after 7-10 s (openMHA restarted with it) |

**Rules** ([`test-hearing.sh`](target/test-hearing.sh)): 27/27 pass on a freshly built image.

## Build

Host: Linux x86_64 or WSL2 (Ubuntu 22.04 tested), with:
- **QNX SDP 8.0** (tested with the October 2026 updates; gcc 12.2.0 `x86_64-pc-nto-qnx8.0.0`) and these packages:
  io-snd, libasound, the sound utilities, and mkqnximage
- git, curl, make, python3, and QEMU 11.1 (`qemu-system-x86_64`) to run the image

```sh
source ~/qnx800/qnxsdp-env.sh
git clone https://github.com/usv240/openmha-qnx && cd openmha-qnx
scripts/build-all.sh ~/.ssh/id_ed25519.pub      # ~20-40 min; output in ~/openmha-qnx-work
```

`build-all.sh` runs these steps (each can be run on its own):

1. `10-fetch.sh`: clones openMHA and qnx-virtio-snd at pinned commits and applies `patches/`.
2. `20-deps.sh`: cross-builds libsndfile 1.2.2 and googletest 1.14.0 (downloads checked by SHA-256).
3. `30-openmha.sh`: `./configure --platform=QNX`, `make`; builds the unit-test runners.
4. `40-sound.sh`: builds the virtio driver and `mha-resmgr`, and stages io-snd and SLM from your SDP.
5. `50-image.sh`: builds the QNX 8.0 QEMU image with the hearing-aid chain on `/data`.

## Run

```sh
host/run-qemu.sh none        # Linux; Windows: host\run-qemu.ps1 -Audio silent
ssh -p 2222 root@127.0.0.1   # the chain is already running: SLM started it at boot
```

On the target:

```sh
cat /dev/mha                                           # status and rules
echo "mha.mhachain.volume.gains=[-15 -15]" > /dev/mha  # allowed
echo "mha.mhachain.volume.gains=[6 6]" > /dev/mha      # refused: volume is capped at 0 dB
echo "mha.mhachain.in.level_db?" > /dev/mha; cat /dev/mha   # input level
sh /data/test-hearing.sh       # 27 checks: rules and SLM recovery
sh /data/recovery-time.sh 3    # time to audio after killing each component
sh /data/run-unit-tests.sh     # openMHA unit tests on QNX
```

To hear it, boot with your speakers and microphone: `host/run-qemu.sh pa` (or `-Audio dsound` on
Windows). Use headphones: laptop speakers next to the laptop microphone can howl.

## Limitations

- QEMU only so far; the chain should be checked on hardware next.
- With real host audio (Windows DirectSound) about 1-3% of blocks are lost to host timing, with any
  QEMU buffer setting. With QEMU's timed `none` backend the same chain loses almost nothing.
- 16 ms blocks. Shorter blocks were not reliable under emulation ([engineering log](docs/engineering-log.md)).
- The compression settings are a demonstration, not a fitting.

## Credits

openMHA by HörTech gGmbH and Hörzentrum Oldenburg gGmbH; qnx-virtio-snd by Adrian Ferguson
(Midknight56). See [NOTICE.md](NOTICE.md).
