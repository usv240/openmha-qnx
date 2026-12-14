# openmha-qnx: hearing-loss processing on QNX 8.0 that keeps playing when its software fails

openMHA, the open-source hearing-aid platform, ported to QNX 8.0, with a small QNX process in front of
the speaker so that a crash of the processing costs no silence, and the car's warning chime still plays.

- **Demo video:** https://youtu.be/h18PWlxY2ko
- **Listen in the browser:** https://usv240.github.io/openmha-qnx/listen/ (32 s of speech through the
  chain on QNX while its parts are killed)
- **Review in five minutes:** [JUDGES.md](JUDGES.md)

Category: Open-Source Contribution & Ports.

[![ci](https://github.com/usv240/openmha-qnx/actions/workflows/ci.yml/badge.svg)](https://github.com/usv240/openmha-qnx/actions/workflows/ci.yml)

![The panel's Lab tab, live from the QNX target, while the played openMHA is killed, then hung, then both are killed as the car sends a seat-belt chime. Each bar shows which process made the 16 ms block the speaker played.](docs/img/panel-faults.gif)

*The panel's Lab tab, live from QNX 8.0, while the played openMHA is killed, then hung, then both are
killed as a chime is sent. Each bar shows who made the block the speaker played: openMHA A, openMHA B, or
the guard's fallback. No block was silent.*

## The problem

A passenger with hearing loss follows the conversation in a car because software boosts and compresses
the speech for their hearing. That software runs on the car's computer, and it can crash.

- **A crash costs words.** On this chain before the guard, killing openMHA mid-sentence left 2.1 to
  2.5 s of silence each time (5 of 5 kills, openMHA restarted by QNX's launcher). That is five or six
  words of the conversation at the pace of our test speech
  ([results](docs/results/recovery-time-before-guard.txt)).
- **The same speakers carry the warnings.** In 11 NHTSA recalls covering 1.78 million vehicles, a
  required seat-belt or pedestrian warning was silenced, cut short, buried under other sound or turned
  down by the car's own audio software ([the recalls](docs/impact.md)).
- **Who it is for.** About 36 million licensed US drivers are 70 or older, and nearly two-thirds
  of US adults over 70 have hearing loss ([sources](#research-and-sources)).

With this project, the same kill, 8 times, went unheard 7 times, and the eighth was back in 0.11 s.

## What it does

| feature | in plain words | measured on QNX 8.0 |
|---|---|---|
| **Hot standby** | Two copies of openMHA process every 16 ms block. If the one being played is killed or hangs, the guard plays the other copy's block for the same 16 ms. | In all 16 such faults the speech carried on ([fault table](docs/details.md#what-the-listener-hears-when-something-breaks)) |
| **Never silence** | If both copies are down, the guard plays the microphone itself, limited, at the listener's own loudness, until openMHA is back. | 1.5-2.0 s of unprocessed sound after a double kill; no silent block |
| **Hung or starved?** | The guard asks the kernel what a silent openMHA is doing. It stops a hung one and leaves one that is only short of CPU. | [watchdog rules](docs/architecture.md#hearing-guard) |
| **A warning chime that cannot be lost** | The car's alert service sends the guard one message. The guard mixes the chime into whatever it plays. | Six failure modes taken from the recalls: the chime played whole, everything else at least 9.9 dB under it ([how](docs/impact.md#each-failure-in-those-recalls-tried-on-this-chain)) |
| **Limits that hold** | Every setting goes through `/dev/mha`, a QNX resource manager with rules. A 40 dB gain or a -100 dB volume is refused, whoever asks. The guard also caps every sample at the output ceiling. | The write is refused with `EPERM` and the setting is unchanged |
| **AI room classifier that only suggests** | A small neural network on the target listens to the cabin and picks a hearing program (quiet, everyday, noisy, music). It has no authority: its request goes through `/dev/mha` like anyone's. | A minute through five places, live: every place got its program 4.3-8.5 s after it began ([watch](docs/scene)) |
| **A panel on the listener's phone** | The car's QNX computer serves a web page: volume, programs, and a starting gain table from a hearing test (audiogram). A lab tab shows which process made each block. | [panel](docs/details.md#the-listeners-controls-and-what-they-cannot-do) |
| **Any supplier's processing** | One small C header, [`guard_client.h`](guard/guard_client.h), gives any processing the same protection. | A second processor, [`speech-lift`](guard/speech-lift.c), in openMHA's place: 25 of 25 checks in 5 runs ([results](docs/results/any-processor-qnx.txt)) |
| **Security policy** | A QNX `secpol` policy gives each service its own type. openMHA's type cannot open the sound card or signal the guard, even as root. | 138 of 138 on-target checks pass under the policy |
| **Restarts by itself** | QNX's System Launch and Monitor (SLM) restarts any part that dies, with the listener's settings kept. | Both copies serving again 1.2-2.8 s after a fault |
| **Early boot audio** | The chain starts from the boot image as soon as storage is mounted, sound path first. | First sound 4.7-5.1 s after the kernel starts, first processed block 6.8-7.0 s |

**The port.** openMHA builds for QNX 8.0 with 11 patches, from a fresh clone with one command, for x86_64
and 64-bit ARM. All 233 unit tests in its 14 test runners pass on both, and on real ARM hardware (QNX OS
8.0.5 on AWS Graviton3, where the chain runs 115 times faster than real time at 16 ms blocks and 43
times at 1 ms blocks; [record](docs/results/graviton)). 132 on-target checks pass on x86_64 and on ARM.

## How it works

Each box is its own QNX process. The guard, openMHA, `/dev/mha`, the classifier and the panel run as five
separate users. All boxes except the alert service are started and restarted by SLM
([`slm-hearing.xml`](target/slm-hearing.xml)).

```mermaid
flowchart LR
    mic([Microphone]) --> capture

    subgraph slm ["Started and restarted by SLM (System Launch and Monitor)"]
        capture["io-snd<br/>capture"]
        guard["hearing-guard<br/>owns the speaker<br/>picks each block, mixes the chime,<br/>caps every sample"]
        mhaA["openMHA A<br/>(played)"]
        mhaB["openMHA B<br/>(hot standby)"]
        playback["io-snd<br/>playback"]
        resmgr["Resource manager<br/>/dev/mha<br/>rules on every write"]
        scene["hearing-scene<br/>AI room classifier"]
        panel["hearing-panel<br/>web page, port 8080"]
    end

    capture --> guard
    guard -->|"input block<br/>(message passing)"| mhaA
    guard -->|"input block<br/>(message passing)"| mhaB
    mhaA -->|"processed block"| guard
    mhaB -->|"processed block"| guard
    guard --> playback
    playback --> spk([Speaker])

    alert["Car alert service<br/>(hearing-alert)"] -->|"chime request<br/>(one message)"| guard

    guard -.->|"input copy<br/>(read-only shared memory)"| scene
    scene -->|"asks for a program"| resmgr
    panel -->|"listener's changes"| resmgr
    resmgr -->|"allowed settings<br/>(control port + token)"| mhaA
    resmgr -->|"allowed settings<br/>(control port + token)"| mhaB
```

Every 16 ms the guard:

1. reads a block from the microphone and hands it to both openMHAs by QNX message passing;
2. waits for their answers, with a 14 ms deadline;
3. plays the played openMHA's block if it came in time, else the standby's, else the microphone itself;
4. mixes in the warning chime if one is sounding;
5. caps every sample at the output ceiling and writes the block to the speaker.

Priorities keep the sound on top: io-snd 55-60, the guard 53, openMHA 50, the panel 10, the classifier 8.
Full detail: [docs/architecture.md](docs/architecture.md).

## Why QNX

Take away QNX's message passing, and the guard can no longer hold two openMHAs to the same 16 ms block,
with a deadline and a notice when either dies. A crash then costs what it cost before: 2.1 to 2.5 s of
silence.

| what the hearing chain needs | the QNX feature that provides it |
|---|---|
| No silence when the processing fails | **Message passing**: one send-receive-reply per block, a receive deadline (`TimerTimeout`), and a pulse when a client dies |
| Sound keeps playing when other software runs | **Priority scheduling** and **`SCHED_SPORADIC`** CPU budgets |
| A hung process is stopped, a starved one is not | **`/proc` thread state** (`DCMD_PROC_TIDSTATUS`) read by the guard's watchdog |
| Limits hold, whoever asks | A **resource manager** at `/dev/mha` whose rules decide every write |
| One part cannot be turned against another | **Separate users**, locked **`procmgr` abilities**, and a **security policy** (`secpol`) |
| A failed part comes back on its own | **System Launch and Monitor** (SLM), with no restart back-off |
| The classifier cannot slow the sound | **Read-only shared memory**, and the classifier at priority 8 |
| Sound soon after power-on | **Boot image customization** (`mkqnximage`, IFS startup script) |
| Who changed what is on record | The **system logger** (`slog2`): an audit line for every change and refusal |

The full table, with figures for each row, is in [docs/details.md](docs/details.md#why-qnx).

## Research and sources

- **Software failures already silence car warnings.** 11 NHTSA recalls in which a car's own audio
  software lost a required warning add up to 1.78 million vehicles. One example: a software error kept
  the seat-belt chime from sounding in 817,143 Teslas
  ([NHTSA 22V-045](https://api.nhtsa.gov/recalls/campaignNumber?campaignNumber=22V045)). The full table,
  fetched from NHTSA's recall API, and each failure tried against this chain:
  [docs/impact.md](docs/impact.md).
- **Who it is for.** About 36 million licensed US drivers are 70 or older
  ([IIHS, 2024](https://www.iihs.org/research-areas/older-drivers)). Nearly two-thirds of US adults over 70
  have hearing loss ([Goman & Lin, AJPH 2016](https://doi.org/10.2105/AJPH.2016.303299)). 430 million
  people worldwide have disabling hearing loss
  ([WHO](https://www.who.int/news-room/fact-sheets/detail/deafness-and-hearing-loss)).
- **The cars are already on QNX.** QNX software runs in more than 275 million vehicles
  ([2025](https://www.automotiveworld.com/topics/software-defined-vehicle/qnx-software-now-embedded-in-275-million-vehicles/)).
- **Third-party processing is coming to the car's computer.**
  [QNX Sound](https://qnx.software/en/software/products-and-solutions/qnx-sound) manages "in-car
  communications, safety alerts" and offers "an extension mechanism for audio signal processing
  suppliers". Its launch said it "allows 3rd party signal processing suppliers to compile and deploy their
  own c-code algorithms"
  ([BlackBerry, 2024](https://www.prnewswire.com/news-releases/blackberry-launches-qnx-sound-the-complete-audio-and-acoustics-innovation-platform-for-software-defined-vehicles-302028287.html)).
  openMHA plays the role of such a supplier here.
- **In-car processing for one listener's hearing is being built.** Cerence was granted a patent in 2024
  on in-car audio that applies a user's hearing-device settings to the car's playback
  ([US12063476B2](https://patents.google.com/patent/US12063476B2/en)). Harman's Personi-Fi builds a
  hearing profile in the car ([2019](https://news.harman.com/releases/media_kit_release-20190416)).
- **Hearing research needs it too.** An openMHA user reported live processing breaking off with ALSA read
  and write errors ([openMHA #29](https://github.com/HoerTech-gGmbH/openMHA/issues/29), 2019). The port's
  ALSA changes recover from such errors, and are offered upstream.

## Build, run and test

### Build

Host: Linux x86_64, or WSL2 (Ubuntu 22.04), with QNX SDP 8.0 (io-snd, libasound, sound utilities and
mkqnximage packages), git, curl, make and python3. To run the image: QEMU 8.2 or later.

```sh
source ~/qnx800/qnxsdp-env.sh
git clone https://github.com/usv240/openmha-qnx && cd openmha-qnx
scripts/build-all.sh ~/.ssh/id_ed25519.pub      # 6-8 min with 4 jobs; output in ~/openmha-qnx-work
```

- 64-bit ARM: `ARCH=aarch64le scripts/build-all.sh ~/.ssh/id_ed25519.pub`
- Image with the security policy enforced, after a build:
  `SECPOL=secure scripts/50-image.sh ~/.ssh/id_ed25519.pub`

What each build step does: [docs/details.md](docs/details.md#build-full-notes).

### Run

Linux:

```sh
host/run-qemu.sh none                       # image from ~/openmha-qnx-work/image/output
ssh -p 2222 root@127.0.0.1                  # with the key you gave build-all.sh
# the panel: http://127.0.0.1:8080
```

Windows (image built in WSL):

```powershell
.\host\run-qemu.ps1 -Image \\wsl$\Ubuntu-22.04\home\<you>\openmha-qnx-work\image\output -Audio silent
ssh -i ~\.ssh\<key> -p 2222 root@127.0.0.1
# the panel: http://127.0.0.1:8080
```

The chain starts at boot. To hear it with your own speakers and microphone, boot with
`host/run-qemu.sh pa` (or `-Audio dsound` on Windows) and use headphones.

### See the whole story in about 90 seconds

```sh
host/demo.sh
```

It breaks the running chain six ways (kill and hang openMHA, kill both while the car sounds a chime, a
runaway task with and without a CPU budget, a 40 dB gain request, kill the guard) and says after each
what the listener heard. Open the panel's Lab tab beside it to watch the blocks change hands.

### Test on the target

```sh
/data/hearing                  # status, including what the guard is playing
sh /data/test-hearing.sh       # 132 checks: rules, bypasses, token, guard, every fault, kept settings, panel
sh /data/recovery-time.sh 3    # what the listener hears after each fault
sh /data/load-test.sh          # CPU hogs below and above openMHA's priority
sh /data/file-tests.sh         # compression, ceiling, delay and speed at four block sizes
sh /data/run-unit-tests.sh     # openMHA's unit tests on QNX
sh /data/live-demo.sh guard    # talk, and press Enter to kill the openMHA you are hearing
```

From the host, `host/collect-results.sh` runs all of these and rewrites [`docs/results`](docs/results),
and `host/observe.sh` checks the system log, CPU accounting and the hearing-test endpoint.

### Test without QNX

```sh
make -C guard/tests          # fallback, ceiling, watchdog decision, chime mixing
make -C mha-resmgr/tests     # /dev/mha rules, property-tested against a model of openMHA's parser
make -C panel/tests          # starting gain tables from audiograms
python3 tools/check-numbers.py   # every figure in this README against the raw results
```

CI runs these on every push. Three tools by other hackathon entrants were also run against the chain on
QNX (a resource-manager fuzzer, an image auditor and a kernel-trace analyzer); what they found and what
changed: [docs/independent-checks.md](docs/independent-checks.md).

## Upstream contributions

| pull request | what it does |
|---|---|
| [HoerTech-gGmbH/openMHA #76](https://github.com/HoerTech-gGmbH/openMHA/pull/76) | QNX build support; the ALSA plugin survives stalled and failing devices |
| [HoerTech-gGmbH/openMHA #77](https://github.com/HoerTech-gGmbH/openMHA/pull/77) | a unit-test tolerance for ARM's fused multiply-add |
| [qnx-ports/build-files #367](https://github.com/qnx-ports/build-files/pull/367) | openMHA as a qnx-ports port, x86_64 and aarch64le |
| [qnx/codelabs #120](https://github.com/qnx/codelabs/pull/120) | the codelab below |
| [Midknight56/qnx-virtio-snd #1](https://github.com/Midknight56/qnx-virtio-snd/pull/1), [#2](https://github.com/Midknight56/qnx-virtio-snd/pull/2), [#3](https://github.com/Midknight56/qnx-virtio-snd/pull/3) | virtio sound driver: playback period accounting, thread priorities, finding the card without PCI on ARM |

What each patch holds: [docs/porting.md](docs/porting.md).

**Codelab:** [Sound on QNX 8.0 in QEMU](https://usv240.github.io/openmha-qnx/qnx-audio-qemu/)
([source](codelab/qnx-audio-qemu.md)). A 90-minute hands-on lab in the format of QNX's codelabs. It goes
from a silent VM to a supervised real-time audio app: a tone, a microphone loopback, SCHED_FIFO under
load, SLM, a small resource manager, a guard that keeps sound playing through a crash (the design of
`hearing-guard` in under 190 lines), and a security policy. It needs no openMHA build.

## Next steps

- Live sound on a Raspberry Pi 5 on QNX 8.0 with 1-2 ms blocks, building on the Graviton3 run, where the
  chain already runs 43 times faster than real time at 1 ms blocks.
- The upstream pull requests merged, so openMHA builds from QNX's own ports.
- The room classifier trained on recorded rooms.

## Repository map

| folder | what it holds |
|---|---|
| [`guard/`](guard) | `hearing-guard` (owns the speaker), its message protocol, `guard_client.h`, `hearing-alert`, `speech-lift`, host tests |
| [`mha-resmgr/`](mha-resmgr) | `/dev/mha`: the resource manager, its rules and their tests |
| [`scene/`](scene) | `hearing-scene`, the room classifier, and its training scripts |
| [`panel/`](panel) | `hearing-panel`, the web page served by the target |
| [`patches/`](patches) | 11 patches to openMHA and 3 to the virtio sound driver |
| [`qnx-ports/`](qnx-ports) | openMHA as a qnx-ports/build-files port |
| [`scripts/`](scripts) | the reproducible build: fetch and patch, cross-compile, image |
| [`target/`](target) | everything that runs on QNX: SLM config, security policy, start-up, tests |
| [`host/`](host) | boot QEMU, run the demo and every measurement |
| [`tools/`](tools) | result checkers, plots and the README numbers check |
| [`docs/`](docs) | [details](docs/details.md), [architecture](docs/architecture.md), [impact](docs/impact.md), [porting](docs/porting.md), [engineering log](docs/engineering-log.md), [raw results](docs/results) |
| [`codelab/`](codelab) | the QNX codelab and its sample code |
| [`site/`](site) | the listening page on GitHub Pages |
| [`.github/`](.github) | CI and the Pages workflow |

## Credits and license

- openMHA: HörTech gGmbH and Hörzentrum Oldenburg gGmbH.
- qnx-virtio-snd: Adrian Ferguson (Midknight56).
- Independent checks with [resfuzz](https://github.com/itulo/resfuzz) (itulo),
  [Sentinel](https://github.com/dropjoin/sentinel-qnx) (dropjoin) and
  [TraceLens](https://github.com/sheikh2583/QNX-Global-Hackathon) (sheikh2583).

License: [AGPL-3.0](LICENSE), as openMHA. Third-party notices: [NOTICE.md](NOTICE.md).
