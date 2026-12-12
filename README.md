# openmha-qnx: hearing-loss processing on QNX 8.0 that keeps the sound, and the car's warnings, playing when its software fails

A passenger with hearing loss follows the conversation in a car because a processing component boosts
and compresses the speech for their hearing. That component is someone else's software on the car's
computer. If it crashes, they hear nothing until it restarts: on this chain before the work below,
2.1 to 2.5 s of silence each time (5 of 5 kills, openMHA restarted by QNX's launcher), five or six words
of the conversation at the pace of our test speech. With it, the same kill, 8 times, left them hearing
no change 7 times and missing 0.11 s once.

The same speakers carry the car's warnings, and car audio software has lost them before: in 11 NHTSA
recalls covering 1.78 million vehicles, a required seat-belt or pedestrian warning was silenced, cut
short, buried under other sound or turned down by the car's own audio software
([the recalls](docs/impact.md)).

![The panel's Lab tab, live from the QNX target, as the chain is broken three times: the played openMHA killed, then hung, then both killed while the car sends a seat-belt chime. The strip shows which process made each 16 ms block.](docs/img/panel-faults.gif)

*The Lab tab, live from QNX 8.0 in QEMU, at twice the speed, while the played openMHA is killed, then hung, then both are
killed as a chime is sent. Each bar is who made the blocks the speaker played: A, B, or the guard's fallback; no block
was silent. The input is a speech recording fed in place of the microphone ([how this was filmed](docs/img/README.md)).*

This repository ports [openMHA](https://github.com/HoerTech-gGmbH/openMHA), the open-source hearing-aid
platform used in hearing research, to **QNX 8.0**, and puts it behind a small QNX process that owns the
speaker. openMHA plays the part of a third-party processing supplier on
[QNX Sound](#where-this-fits-hearing-loss-processing-in-the-car-on-qnx-sound) (this project does not use
QNX Sound itself); any other supplier's code gets the same protection through one small header
([`guard_client.h`](guard/guard_client.h), tried with a second processor in openMHA's place). Then it breaks it on purpose:

| when this happens | what is played | measured on QNX 8.0 |
|---|---|---|
| the processing is killed or hangs mid-sentence | the processed speech carries on: a hot standby has processed the same 16 ms block | In 16 such faults, 3 times one 16 ms block was played unprocessed; twice the speaker's own counter came up short by more than its noise: 0.11 s after a kill, while QEMU started the replacement, and 0.125 s after a hang |
| both copies are killed, or starved of CPU | the microphone, limited, at the listener's own loudness, until the processing is back; the guard asks the kernel whether a silent openMHA is hung or only starved, and stops only a hung one | 1.5-2.0 s unprocessed after a double kill; never silence |
| a warning chime is sent during any of that, or over loud sound | the chime, whole, at its own level | in 6 failure modes taken from the recalls, everything else at least 9.9 dB under the chime ([how](docs/impact.md#each-failure-in-those-recalls-tried-on-this-chain)) |
| anything asks for 40 dB of gain, or a -100 dB volume | nothing changes: the OS refuses the write | `/dev/mha`'s rules, for every client, the classifier included |
| the cabin gets noisy | a small neural network on the target picks a hearing program, and can only ask: its request passes the same limits as the listener's own | a minute through five places, live ([watch](docs/scene)) |
| the car starts | sound before the rest of the system is up | first sound 4.7-5.1 s after the kernel starts, processed 6.8-7.0 s |

[**Listen to it**](docs/listen): 32 s of speech through the chain on QNX while openMHA, both openMHAs and
the guard are killed. 30.1 s of it is openMHA's processed output, 1.3 s the guard's limited
fallback at the listener's loudness (both killed), and 0.33 s nothing (the guard killed); the standby took
over from the killed and the hung openMHA.
[**Watch the classifier**](docs/scene): a minute through five places on the live chain.

| what the passenger uses: a page on their phone, served by the car's QNX computer | what they heard while openMHA, both openMHAs and the guard were killed |
|---|---|
| <a href="#the-listeners-controls-and-what-they-cannot-do"><img src="docs/img/panel-phone.png" width="260" alt="the Listener tab at phone width: what is playing, in words, and the volume"></a> | [![what the guard played, with the four faults marked](docs/listen/heard.png)](docs/listen) |

[![ci](https://github.com/usv240/openmha-qnx/actions/workflows/ci.yml/badge.svg)](https://github.com/usv240/openmha-qnx/actions/workflows/ci.yml)
**The port.** openMHA on QNX 8.0, with 11 patches, built from a fresh clone with one command for x86_64 and
64-bit ARM: all 233 unit tests of the 14 openMHA test runners that build for QNX pass on both, as do 132
on-target checks, and 138 on the image with a QNX security policy enforced. Category: **Open-Source
Contribution & Ports**, plus a [codelab](https://usv240.github.io/openmha-qnx/qnx-audio-qemu/)
([source](codelab/qnx-audio-qemu.md)). It fills a gap: of the 153 ports in qnx-ports/build-files on
11 December 2026, the only audio ones are libsndfile (sound files) and webrtc (calls); none is hearing-aid or
hearing-research software. Upstream pull requests, all open: [openMHA #76](https://github.com/HoerTech-gGmbH/openMHA/pull/76)
and [#77](https://github.com/HoerTech-gGmbH/openMHA/pull/77),
[qnx-ports/build-files #367](https://github.com/qnx-ports/build-files/pull/367),
[qnx/codelabs #120](https://github.com/qnx/codelabs/pull/120), [qnx-virtio-snd #1](https://github.com/Midknight56/qnx-virtio-snd/pull/1),
[#2](https://github.com/Midknight56/qnx-virtio-snd/pull/2) and [#3](https://github.com/Midknight56/qnx-virtio-snd/pull/3); what each holds is in [docs/porting.md](docs/porting.md).


> A software port and a demonstration. Not a medical device, not fitted or validated for anyone's
> hearing, and not certified or assessed to any vehicle or safety standard.

**Read on:** [listen in the browser](https://usv240.github.io/openmha-qnx/listen/) · [review in five minutes](JUDGES.md) · [checked by other people's tools](#checked-by-other-peoples-tools) · [the recalls, and each of their failures tried here](docs/impact.md) ·
[what the listener hears after each fault](#what-the-listener-hears-when-something-breaks) ·
[how it is put together](#how-it-is-put-together) · [why QNX](#why-qnx) · [the listener's controls](#the-listeners-controls-and-what-they-cannot-do) ·
[architecture](docs/architecture.md) · [codelab](#codelab-sound-on-qnx-80-in-qemu) · [build](#build) and [run](#run)

## What the listener hears when something breaks

**What each layer is worth.** The same kill of openMHA mid-sentence, 5 times each, with less and less
protection ([before the guard](docs/results/recovery-time-before-guard.txt),
[with it](docs/results/recovery-time-qnx.txt), microphone rounds):

| what keeps the sound going | silence the listener hears | unprocessed sound (the guard's fallback) |
|---|---|---|
| only QNX's launcher restarting openMHA (no guard) | 2.1-2.5 s, every time | none: there is no sound to fall back on |
| the guard's fallback, with no standby left (both openMHAs killed) | none above the counter's noise, 5 of 5 | 1.6-2.0 s, until openMHA is back |
| the guard with the hot standby (the played openMHA killed) | none above the counter's noise, 5 of 5 | none, 5 of 5 |

On QNX 8.0 in QEMU ([`recovery-time.sh`](target/recovery-time.sh), [`load-test.sh`](target/load-test.sh),
[`chaos.sh`](target/chaos.sh); raw output in [`docs/results`](docs/results); 8 rounds of each fault, 5 with
the microphone and 3 with a test tone, and 3 of each load). "Missing audio" compares the bytes the sound
driver played (its own counter, so independent of the parts under test) with the wall clock. With no
fault it reads -0.03 to +0.02 s over 6 s. While an openMHA restarts it wanders more: killing the standby,
which does not interrupt what is played, reads -0.07 to +0.08 s, so the counter cannot show gaps much
shorter than 0.1 s. The finer check is the guard's own record of every block it played (the tone rounds,
3 of the 8 of each fault): after 11 of its 12 faults of openMHA it shows no gap. After one kill it shows
nothing played for 113 ms: the guard waited that long for its next input block from io-snd while SLM
loaded the new openMHA on both emulated CPUs. That is the +0.11 s in the first row. The hang row's
+0.12 s (125 ms) is a microphone round, which has no per-block record; it is above the counter's noise,
so it counts as a gap. Two openMHAs run side by side (a hot
standby, below), so "openMHA" in the table is the one being played and "the standby" is the other.

| fault | missing audio | unprocessed sound (the guard's fallback) | then |
|---|---|---|---|
| `kill -9` of the openMHA being played, mid-sentence | none in 7 of 8; one gap of 0.11 s (-0.02 to +0.11 s) | **0-16 ms**: the standby's block for the same 16 ms is played instead (one fallback block in 1 of 8 runs) | SLM restarts it; both serving again after 1.2-1.7 s |
| that openMHA hangs (`SIGSTOP`) | -0.01 to +0.12 s; the 3 rounds with a per-block record show no gap | **0-16 ms** (one block in 2 of 8 runs) | the guard's watchdog sees it stopped and kills it; SLM starts a new one |
| `kill -9` of the standby | none: the played openMHA is not interrupted (-0.07 to +0.08 s, the counter's noise during a restart) | 0 ms (while it is down, a late block of the played openMHA would have no cover) | restarted; both serving again after 1.5-1.8 s |
| `kill -9` of both openMHAs at once | none (-0.01 to +0.03 s) | 1.5-2.0 s | the first one back is played; both serving again after 1.7-2.8 s |
| a runaway task above openMHA's priority, 10 s | +0.03 to +0.06 s, a little more than with no fault (-0.03 to +0.02 s) | 10.0 s (neither openMHA can run) | the watchdog sees openMHA starved, not hung, and leaves it; its output is back when the load ends |
| the same runaway task, given a CPU budget (`SCHED_SPORADIC`: 4 ms in every 16 ms at priority 51, then priority 8) | +0.03 to +0.07 s, a little more than with no fault | 0-48 ms in 10 s (0, 2 and 3 blocks of 16 ms) | its budget runs out every period, it drops below openMHA, and openMHA keeps up; nothing else needed |
| `kill -9` of the guard | 0.15-0.27 s with nothing watching ([10 runs](docs/results/guard-gap-qnx.txt)); 0.30-0.49 s while a test polls every 100 ms beside it, and 431-507 ms in the per-block record of the tone rounds | 32 ms | SLM restarts it; the same openMHAs reconnect |
| io-snd (the QNX sound service) aborts | 1.6-2.3 s | 32 ms | io-snd and the guard restart; the same openMHAs reconnect |
| `kill -9` of `/dev/mha` | none | none | restarted; settings unchanged, still mirrored to both |

With a test tone in place of the microphone, the guard also records the level of every block it plays.
Across those 18 faults it played 13,745 blocks and none of them was silent; 317 came from the fallback,
and almost all of those are the three times both openMHAs were killed at once
([plot](docs/results/guard-levels.png), [per fault](docs/results/guard-levels-summary.txt)). That count
covers only what the guard played: while the guard itself or io-snd is down, nothing is played, and
those silences are the guard and io-snd rows of the table. **Chaos test**: 32 random faults in 120 s, one every 2-5 s: kills of either openMHA, of both at once
(once), of the guard (4 times) and `/dev/mha` (8 times), 7 hangs of either openMHA, and 6 starvations
of 2 s (io-snd is left to the table above). The guard played 8138 blocks, 819 of them from the
fallback (mostly the double kill and the starvations, when no openMHA can answer) and none
silent. There were 4 gaps with nothing played, 1.2 s in all, each of 0.29-0.35 s and each after one of the
four guard kills: no fault of anything else left a gap ([output](docs/results/chaos-qnx.txt),
[plot](docs/results/chaos-levels.png)).

Restart times (the "both serving again" and "kill both" columns) depend on how fast QEMU's emulated CPU
starts a process, which varies with what else the Windows host is doing; in an earlier run on the same
host a single openMHA came back in 0.9-1.7 s. With the standby, a single restart no longer reaches the
listener at all, whatever it takes.

**How this got here.** The first version gave openMHA the sound device, so an openMHA crash meant
silence: 2.2-4.2 s at first, and 2.1-2.5 s after profiling removed SLM's growing back-off, a fixed 3 s
wait, and a restart at default volume ([engineering log](docs/engineering-log.md#recovery-profiled-and-cut-2026-12-09)).
To get below that, openMHA had to stop owning the device. [`hearing-guard`](guard/hearing-guard.c),
about 1,100 lines of C, now does:
- every 16 ms it hands openMHA the input block by **QNX message passing** (`MsgReply`) and waits for the
  processed block, with a deadline (`TimerTimeout`, 14 ms);
- if the block is late or openMHA is gone (a `_PULSE_CODE_DISCONNECT` pulse), it plays the input itself
  in that block;
- it limits **every** sample to the ceiling itself, whatever openMHA sends (NaN becomes 0);
- its channel has a **fixed priority**, so openMHA's messages cannot pull it down to openMHA's priority;
- it serves only openMHA's user (`ConnectClientInfo`), and only one client.

openMHA reaches it through a new IO library, `MHAIOqnxmsg` ([patch 0008](docs/porting.md)), which
reconnects by itself when the guard or io-snd restarts. openMHA no longer restarts with them, so the
listener's settings never leave it.

## How it is put together

```
microphone ─► io-snd ─► hearing-guard ─────────────────────────────────────► io-snd ─► speaker
                          │ ▲    │ ▲   every 16 ms block: the active openMHA's output if it came in time,
   QNX message passing    ▼ │    ▼ │   else the standby's, else the microphone itself; then the chime,
                                       if one is sounding; always limited
                     openMHA A  openMHA B   (2-band compression, volume, output ceiling; B is a hot standby)
                          ▲        ▲
            /dev/mha ─────┴────────┘   QNX resource manager: the listener's controls and the limits on them,
               ▲                       applied to both
               ├── hearing-scene: hears the guard's input (read-only shared memory), asks for a program
               └── hearing-panel: the listener's and the lab's web page (port 8080), one more client

   car's alert service ── one message ──► hearing-guard: the chime is the guard's own, so it plays
                                          whatever openMHA does; only the alert service's user may ask

   QNX System Launch and Monitor starts them and restarts any that dies.
   Priorities: sound service 55-60 > guard 53 > openMHA 50 > everything else (the panel 10) > hearing-scene 8.
```

Each box is its own QNX process and its own user; the details are in [docs/architecture.md](docs/architecture.md).

## Why QNX

| What a hearing aid needs | The QNX part that provides it |
|---|---|
| No silence when the processing fails | **Message passing** between the two openMHAs and the guard: a send-receive-reply exchange per block, a receive deadline, and pulses when a client dies or is killed. The standby's answer to the same block is already in the guard when the active one's is not |
| No silence when other software runs | **Priority scheduling**: sound service 55-60, guard 53, openMHA 50, set in each component's configuration. Two CPU hogs at priority 51 starve openMHA, not the sound. Given a **`SCHED_SPORADIC`** budget (QNX 8.0's way to cap a task's CPU; adaptive partitioning is not in 8.0), the same hogs cost 0-48 ms of fallback per 10 s round instead of 10 s |
| A hung processing is stopped, a starved one is not | **`/proc` thread state** (`devctl(DCMD_PROC_TIDSTATUS)`): the guard's watchdog asks the kernel what openMHA's audio thread is doing: stopped, blocked or spinning gets SIGKILL, only starved of CPU gets waited for ([table](docs/architecture.md#hearing-guard)) |
| One part cannot be turned against another | **Users and `procmgr` abilities**: openMHA, the guard, `/dev/mha`, the scene classifier and the web panel run as five users. The guard keeps two locked abilities: reading openMHA's thread state, and sending it SIGKILL, no other signal (`PROCMGR_AID_SIGNAL` with a subrange). openMHA's user cannot signal the guard |
| openMHA cannot reach the sound card, even as root | A **security policy** (`secpol`, [`hearing.policy`](target/secpol/hearing.policy)) on the `SECPOL=secure` image: SLM starts each service under its own type, and openMHA's type has no connection to io-snd, no signals and no path to register, whatever its uid. Recorded with `secpolgenerate`, enforced by procnto, 138 of 138 checks pass under it ([details](docs/architecture.md#security-policy-secpolsecure)) |
| A failed part comes back on its own | **System Launch and Monitor**: start order, restart with no back-off, and only the one dependency that must restart together (io-snd and the guard), since SLM restarts dependents ([`slm-hearing.xml`](target/slm-hearing.xml)) |
| A learned component that cannot do harm | **Shared memory** (`shm_open`, read-only to others) gives the classifier the guard's input without the guard ever waiting for it; it runs as its own user at priority 8, and the **resource manager's** rules apply to its writes as to anyone's |
| Limits hold, whoever asks | A **resource manager** at `/dev/mha` that any user may open but whose rules decide every write, a control token only openMHA's user and root can read, and the guard's own ceiling that no control path reaches |
| A warning chime sounds whatever the processing does | **Message passing** again: the car's alert service sends the guard one message, checked by user (`ConnectClientInfo`), and the guard mixes the chime into whatever block it plays, before its ceiling. It played whole in six failure modes taken from NHTSA recalls, with everything else at least 9.9 dB under it, and across a guard restart it was late, not lost ([the modes](docs/impact.md), [how](docs/architecture.md#hearing-guard)) |
| Someone can find out what happened, and who changed what | The **system logger** (`slog2`): the guard's events at a severity, and `/dev/mha`'s audit trail of every change and refusal with the writer's process and user, read with `slog2info`; **process accounting** from `/proc` (`DCMD_PROC_INFO`) for each openMHA's CPU, shown per process on the panel ([what it reports](#what-the-chain-tells-about-itself)) |
| Sound soon after power-on, with no one at a keyboard | **Boot customization**: an `mkqnximage` image ([`50-image.sh`](scripts/50-image.sh)) whose IFS startup script starts the chain as soon as `/data` is mounted, in parallel with the network and sshd ([`early-hearing.sh`](target/early-hearing.sh)), and starts the sound path before openMHA. Over three reboots the first sound plays 4.7-5.1 s after the kernel starts, and the first processed block 6.8-7.0 s; before, in an earlier run recorded only in the engineering log, the first block took 10.3 s ([timeline](docs/results/boot-time-qnx.txt), [how](docs/engineering-log.md#early-audio-sound-5-s-sooner-after-power-on-2026-12-10)) |

In openMHA's usual set-up the processing owns the sound device, so its crash is silence. Here it is two
processes among several, separated by the microkernel and talking by messages with deadlines, so the
crash of one costs nothing audible, and the crash of both costs a few seconds of unprocessed, limited
sound, not silence.

## The listener's controls, and what they cannot do

The target serves its own control panel ([`panel/`](panel)): open http://127.0.0.1:8080 on the host
while the QEMU image runs. The page has no scripts or fonts from the network.

[![the listener's tab of the panel served by the QNX target while a warning chime from the car sounds: volume, four programs, automatic program](docs/img/panel-listener.png)](docs/img/panel-listener.png)

The **Listener** tab says what is playing in words and changes volume and program; above, a warning chime
from the car is sounding over speech, and the page says so. The **Lab** tab shows
which process made each 16 ms block over the last minute (openMHA A, openMHA B or the guard's
fallback), the levels, the guard's counters and log, the processes and their users, and a button that
sends a 40 dB gain table and prints `/dev/mha`'s refusal word for word.

[![the lab tab: blocks from openMHA A and B and the fallback while openMHA is killed, both are killed and one hangs, levels, and counters including a chime played over the fallback](docs/img/panel-lab.png)](docs/img/panel-lab.png)

The panel has no authority of its own: it is `hearing-panel`, its own user (1504) at priority 10, and
every change it makes is a line written to `/dev/mha`, the same as the command line below
([how](docs/architecture.md#the-panel-a-web-page-that-is-one-more-client)).

```sh
/data/hearing                    # program, volume, levels, ceiling, guard status, processes
/data/hearing volume up          # +3 dB
/data/hearing program noisy      # less low-frequency gain, where most background noise is
/data/hearing volume 5           # hearing: refused: ... = 5 is outside the allowed range [-40, 0]
/data/hearing log                # what SLM restarted and what the guard did
```

Every change goes through `/dev/mha`, a QNX resource manager ([`mha-resmgr`](mha-resmgr)):
- the listener's volume (up to 0 dB) and compression program (gains -10 … 30 dB) can change within limits;
- recording can be switched on and off;
- everything else is read-only: output ceiling, calibration, processing chain, audio IO and priority;
- a write is applied whole or not at all, even if openMHA rejects a later line of it.

openMHA's configuration language can name one setting in many ways (white space around dots, `$[..]`,
`${..}`, `?addsubst`), and two ways around a text filter were found and closed: the rules check each
line in the exact form openMHA's parser will see, and send that form
([architecture](docs/architecture.md#control-path-and-rules)). openMHA patch 0007 gives its control port
a token only openMHA's user and root can read, so another user's program cannot go around `/dev/mha`.

**Start from your own hearing test.** The Listener tab takes the thresholds of an audiogram (dB HL at
500, 1000, 2000 and 4000 Hz, each ear) and turns them into a starting gain table with the half-gain rule:
about half the loss as gain for speech, more for soft sounds, less for loud ones
([`panel/fit.h`](panel/fit.h)). Every gain is held to the 30 dB the chain allows anyone, and the table
goes through `/dev/mha` like any other change. On the target, a typical age-related loss (20-60 dB HL,
sloping) gave `[[15 11 5];[30 26 11];[18 14 6];[30 29 12]]` and openMHA played it; a severe loss was
capped, and malformed tests were refused before anything was sent
([results](docs/results/observe-qnx.txt)). It is a starting point to listen to and adjust, not a fitting:
clinics use rules such as NAL-NL2 with more frequencies, and an audiologist checks the result in the ear.

[![the hearing-test card on the Listener tab: a sloping loss entered for each ear, the answer that the starting table is playing with two gains held to 30 dB, and the change in the visit's history](docs/img/panel-fit.png)](docs/img/panel-fit.png)

## What the chain tells about itself

- **The QNX system log.** The guard writes every event to `slog2` at a severity (refusals, fallbacks and
  kills are warnings, sound-device failures errors), and `/dev/mha` keeps an audit trail there: every
  change and every refusal, with the writer's process and user. `slog2info -b mha_resmgr`:
  ```
  mha_resmgr.25423896  audit  0  pid 29851682 (uid 1504) refused: mha.mhachain.overlapadd.mhachain.dc.gtdata = 40 is outside the allowed range [-10, 30] (line: ...)
  mha_resmgr.25423896  audit  0  pid 29851682 (uid 1504) changed: mha.mhachain.volume.gains=[-11 -11]
  ```
  Under the security policy too: the guard's and the manager's types may connect to the system logger,
  and nothing else was added ([policy](target/secpol/hearing.policy)).
- **CPU, from the kernel.** Every 500 ms the guard reads its own CPU time and each openMHA's (user plus
  system time of the whole process, from the `/proc` entry its watchdog already holds), and the Lab tab
  shows it per process. Averaged over 20 s on QEMU's emulated x86_64 (2 CPUs, 16 ms blocks): each
  openMHA 20.9-21.7% of one CPU, the guard 8.3-8.4%. The hot standby is the price of no gap: it doubles
  the processing's CPU ([normal](docs/results/observe-qnx.txt), [secure](docs/results/observe-secure-qnx.txt)
  image). Emulation sets these numbers; they say what the chain costs here, not on hardware.
- **The guard's status** (every 500 ms: blocks, fallbacks, timing, delay, chime counters), its log, and
  `tracelogger` kernel traces of each block ([`host/trace-blocks.sh`](host/trace-blocks.sh)).

[`host/observe.sh`](host/observe.sh) checks all of this on the running target: 11 checks, 11 passed on
the normal image and 11 on the secure one.

## Where this fits: hearing-loss processing in the car, on QNX Sound

**The market is already on QNX, and already off the DSP.** QNX software runs in more than 275 million
vehicles ([2025](https://www.automotiveworld.com/topics/software-defined-vehicle/qnx-software-now-embedded-in-275-million-vehicles/)).
[QNX Sound](https://qnx.software/en/software/products-and-solutions/qnx-sound), QNX's audio platform,
manages "in-car communications, safety alerts" and offers "an extension mechanism for audio signal
processing suppliers" to bring their own processing. It runs that processing on the car's central
computer: a top Chinese automaker is deploying it across its luxury EV lineup in 2026, "eliminating
traditional DSPs" ([QNX, December 2025](https://finance.yahoo.com/news/leading-chinese-automaker-selects-qnxs-060000912.html)).
So a hearing-aid processing chain on QNX 8.0, on a general-purpose processor, is a form such a
supplier component could take. This project is not integrated with QNX Sound: it uses io-snd and its own
guard, and shows what such a component needs when it fails.

**Who it is for.** About 36 million licensed US drivers are 70 or older
([IIHS, 2024](https://www.iihs.org/research-areas/older-drivers)), and nearly two-thirds of US adults over
70 have hearing loss ([Goman & Lin, AJPH 2016](https://doi.org/10.2105/AJPH.2016.303299)); 430 million
people worldwide have disabling hearing loss ([WHO](https://www.who.int/news-room/fact-sheets/detail/deafness-and-hearing-loss)).
The industry is moving towards processing for one listener's hearing: Cerence was granted a patent in
2024 on in-car audio that applies a user's hearing-device settings to the car's playback
([US12063476B2](https://patents.google.com/patent/US12063476B2/en)), and Harman's Personi-Fi builds a
hearing profile in the car ([2019](https://news.harman.com/releases/media_kit_release-20190416)).
openMHA brings 110 research-grade plugins (compression, noise reduction, beamforming, feedback
control) from the hearing-aid lab to that component.

**Why failure handling is the product, not a feature.** Car audio software has failed silently before:
a software error kept the seat-belt chime from sounding in 817,143 Teslas
([NHTSA 22V-045](https://api.nhtsa.gov/recalls/campaignNumber?campaignNumber=22V045)), the Boombox could
drown out the pedestrian warning in 578,607 more (22V-063), and a factory reset muted it (24V-153); eleven
such recalls are in [docs/impact.md](docs/impact.md), each failure tried against this chain. A
hearing-loss component sits in the path of the car's speech and its warnings: if it crashes, hangs or is
starved, an occupant who depends on it must keep hearing, the warnings must still sound, and no setting
may push the sound past the configured output ceiling. That is what this project measures:

| the car's need | here | measured |
|---|---|---|
| speech never stops when the processing fails | the guard plays the standby's block, else the limited microphone | 16 kills and hangs of the played openMHA: 3 single 16 ms blocks unprocessed, and two gaps, 0.11 s and 0.125 s, in all |
| a third-party component cannot take over the audio | `secpol`: openMHA's type cannot open the sound card or signal the guard, even as root | 138 of 138 checks under the policy |
| no request pushes gain past the fitting | `/dev/mha` refuses out-of-range writes from any client, the classifier included | `EPERM`, the setting unchanged |
| a warning chime still sounds, and is heard | the guard plays it itself, mixed in after it has chosen the block and before its ceiling, ducking the rest as far as it must; only the alert service's user may ask | played whole with both openMHAs killed, one hung, the sound path stalled, the volume at its lowest and the guard restarted; the rest of the sound at least 9.9 dB under it ([six modes](docs/impact.md#each-failure-in-those-recalls-tried-on-this-chain)) |
| sound soon after the car starts | the chain starts from the IFS as soon as `/data` is mounted, sound path first | the first sound plays 4.7-5.1 s after the kernel starts, and the first processed block 6.8-7.0 s |
| it comes back by itself | SLM restarts each part, with the occupant's settings | 1.2-2.8 s to full redundancy |
| any supplier's processing gets the same, not only openMHA | [`guard/guard_client.h`](guard/guard_client.h): connect once, then one call per 16 ms block; [`speech-lift`](guard/speech-lift.c), a second processor that shares no code with openMHA, is built only on it | two copies in openMHA's place, each killed in turn: 25 of 25 checks in 5 runs, the standby copy took over with no block of fallback, then the microphone with no silent block; speech-lift used 1.5-1.8% of one CPU ([results](docs/results/any-processor-qnx.txt)) |

**What is not there yet: delay.** Speech reinforcement in a car has to stay within about 30 ms of the
direct voice, and QNX's own in-car communication was designed for 5 ms of algorithmic latency
([QNX, 2016](http://qnxauto.blogspot.com/2016/08/in-car-communications-icc-solution_8.html)). Here
openMHA's own delay is 2.7 ms at 1 ms blocks, but the live chain in QEMU measures 82 ms after a block is captured, most of it the
emulated sound card's 16 ms blocks and queue (see [Measured results](#measured-results)). Real hardware
with 1-2 ms blocks is the next step.

**Also useful to hearing research.** openMHA's portable hearing lab is a BeagleBone on a neckband
([openMHA hardware](http://www.openmha.org/hardware/)); a QNX target gives such a lab supervised
processes and failures that do not end a listening session. Nothing here is a medical device, and
nothing here is certified or assessed to any safety standard.

## Checked by other people's tools

Three open-source tools by other entrants of this hackathon were run against the chain on QNX 8.0 in QEMU
([how, and the raw output](docs/independent-checks.md)):

| tool | what it found | what changed |
|---|---|---|
| [resfuzz](https://github.com/itulo/resfuzz), a fuzzer for resource managers | in 149,918 test cases sent to `/dev/mha`: no crash, no hang, no setting past the rules; one query (`?`) held `/dev/mha` for 0.36-0.49 s, every time, while openMHA wrote out its whole configuration | `/dev/mha` refuses queries that list a whole subtree; 86,172 more test cases: slowest reply 49 ms |
| [Sentinel](https://github.com/dropjoin/sentinel-qnx), an image configuration auditor | a root shell on the serial console of the secure image (mkqnximage's template) | removed, and the build fails if it comes back; 138 of 138 on-target checks pass |
| [TraceLens](https://github.com/sheikh2583/QNX-Global-Hackathon), a kernel trace analyzer | during a takeover: no priority inversion, deadlock or lock contention in the chain (its two findings are in QNX's network stack); at rest, some contention inside io-snd, QNX's sound server | a lead for the virtio sound driver, not yet followed |

## Measured results

Every image here was built from a fresh clone with one command, and every number was
measured on the image that build produced, except where marked as an earlier run. The warning-chime figures
come from the current image; the others from the build before the chime changes, openMHA patches 0010 and 0011 and driver
patch 0003, none of which touch what they measure (the chime, an ARM test tolerance, the ALSA plugin the live
chain does not use, the ARM device search); the
kernel traces are from the evening before. The latest change, `/dev/mha` refusing queries that list a whole
subtree ([independent checks](docs/independent-checks.md)), and the secure image without a console shell, were checked on
images rebuilt with them: 132 of 132 on-target checks on x86_64 and on ARM, 138 of 138 with the security policy,
and 11 of 11 observability checks on each.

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
Processing speed under emulation is in [`file-timing-qnx.txt`](docs/results/file-timing-qnx.txt): 4.0
times real time at 16 ms blocks and 1.0 times at 1 ms blocks in the latest run, which ran beside the
live chain's two openMHAs on QEMU's two emulated CPUs (it varies by up to about 1x between runs; see the
engineering log).

**Delay through the live chain** ([`delay-test.sh`](target/delay-test.sh): the guard puts clicks into the
blocks it has captured, in place of the microphone, and finds them in openMHA's output): **82 ms**, the sum
of three parts ([output](docs/results/delay-qnx.txt)): openMHA's processing delay, 21.3 ms (from the clicks);
the time from the guard reading a block to handing the answer to io-snd, 12.4 ms (openMHA's answer plus the
write; averaged per block); and io-snd's playback queue, 47.9 ms (three 16 ms periods). It starts once a
block has been captured, so it leaves out the 16 ms capture period and QEMU's host audio buffers: the delay
from microphone to speaker is longer still. That is far from a hearing aid's 10 ms. Most of it is block size
and buffering that QEMU's emulated sound card needs, and it is what real hardware with 1-2 ms blocks would cut.
The queue is the card's, not the guard's: queuing one period of silence before playback instead of two
left it at 47.0-47.1 ms (against 47.7-47.8 ms) and made the sound device restart more often (9 and 15 times
in 60 s, against 2 and 4), so the guard keeps two ([engineering log](docs/engineering-log.md#the-playback-queue-is-the-cards-2026-12-10)).

Where the 82 ms goes, and what each part would be at 1 ms blocks. The left column is measured here; the
right one is a projection from the measured parts, not a measurement:

| part | measured, 16 ms blocks (QEMU) | at 1 ms blocks (projected) | why it scales |
|---|---|---|---|
| capturing a block (not in the 82 ms) | 16 ms | 1 ms | a block is read only when it is full |
| openMHA's processing delay | 21.3 ms | 2.7 ms (measured, file run) | its overlap-add window follows the block |
| from reading a block to handing its answer to io-snd | 12.4 ms | under 1 ms | openMHA must answer inside one block, or the guard plays the fallback |
| io-snd's playback queue | 47.9 ms (three periods) | 2-3 ms (two or three 1 ms periods) | the queue is counted in periods |
| **total** | **82 ms, plus the 16 ms capture** | **about 7-8 ms**, plus the converters' own delay on real hardware | under the 30 ms a car's speech reinforcement needs |

The guard adds no buffering of its own: it plays a block as soon as the active openMHA's answer is in. The
standby runs in parallel but shares QEMU's two CPUs with the active one, so it can make the active one's
answer later; in the kernel traces 103 and 146 of about 620 blocks were answered after the 14 ms deadline,
and the standby's answer covered every one (0 fallback blocks; [traces](docs/results/trace-blocks-qnx.txt),
recorded the evening before the other results).

**Steady state, no faults, 60 s**: 3757 blocks, **0** played from the fallback, 0 silent
([output](docs/results/steady-state-qnx.txt)). Before the hot standby, the same 60 s played 33 of 3779
blocks (0.9%) from the fallback ([that run](https://github.com/usv240/openmha-qnx/blob/ded304d/docs/results/steady-state-qnx.txt)), 24 of them because openMHA's answer came after the guard's 14 ms
deadline: a late block from one openMHA is now covered by the other's.

**openMHA's own scheduling**, without the guard: under two CPU hogs at priority 20 for 20 s, its audio
thread at SCHED_FIFO 50 processed 1546 of 1546 expected blocks, against 298 of 1548 at default priority
([measurements](docs/results/measurements.jsonl), with the earlier runs).

**How long openMHA takes per block, as the kernel saw it**: QNX ships only instrumented kernels, so
[`trace-blocks.sh`](host/trace-blocks.sh) records the running chain with `tracelogger` and
[`trace_blocks.py`](tools/trace_blocks.py) times each block from the kernel's thread-state events: from
openMHA receiving the guard's reply (the input) to its next `MsgSend` (the output). Over three 10 s
traces of the played openMHA, with the standby sharing QEMU's two CPUs: median 4.1-9.8 ms, 99th
percentile 7.8-23.9 ms, against the guard's 14 ms deadline. In two of the traces the host was busy and
146 and 103 of about 620 blocks came after the deadline; in the third, none. **The guard played its
fallback for 0 blocks in all three**: every late block was covered by the standby's answer for the same
block ([output](docs/results/trace-blocks-qnx.txt)). With one openMHA, an earlier run measured median
4.6-5.3 ms and 1-2 late blocks in 624, and the guard played its fallback for 17 blocks in one trace
([that run](https://github.com/usv240/openmha-qnx/blob/ded304d/docs/results/trace-blocks-qnx.txt)).

**Port**: openMHA, libopenmha and 110 plugins build for QNX 8.0, and **all 233 unit tests in openMHA's
14 test runners pass on QNX**, including 5 for the new `MHAIOqnxmsg` ([output](docs/results/unit-tests-qnx.txt)).
The same build as a [qnx-ports](qnx-ports) port (`make -C ports/openMHA install check`) ran `00-gain` and
passed 113 of 113 libopenmha tests on the target (the same runner as `mha_libmha` in the output above; that run's console output was not kept).

**On the target**: [`test-hearing.sh`](target/test-hearing.sh) passes 132 of 132 checks
([output](docs/results/test-hearing-qnx.txt)). They cover every rule and known bypass, the control token,
a flood of refused messages at the guard, the five services as five users (openMHA 1500, the guard
1501, `/dev/mha` 1502, the classifier 1503, the panel 1504), the web panel's API and its refusals and the guard's locked abilities (`priv-probe`), every fault above with the
listener's settings kept, the compressed fallback, a tampered settings file, a rolled-back write, the
`hearing` command, and that no file the chain believes is writable by another user. On the `SECPOL=secure` image it passes 138 of 138
([output](docs/results/test-hearing-secure-qnx.txt)).

**On any computer**, in [CI](.github/workflows/ci.yml) under AddressSanitizer and UBSan:
- the `/dev/mha` rules ([`policy.c`](mha-resmgr/policy.c)): a table of 64 cases, a property test that
  compares every accepted line with an independent model of openMHA's parser over millions of random
  lines, and a libFuzzer target;
- the guard's output stage ([`guard_dsp.h`](guard/guard_dsp.h)): for millions of samples of any bit
  pattern (NaN, infinities included), every output sample is finite and within the ceiling;
- this README's headline numbers ([`check-numbers.py`](tools/check-numbers.py)): each is matched against
  the raw output in `docs/results` it came from, so a number that goes stale after a new run fails CI.

## Codelab: sound on QNX 8.0 in QEMU

[**Open the codelab**](https://usv240.github.io/openmha-qnx/qnx-audio-qemu/) (rendered with Google's `claat` from
[`codelab/qnx-audio-qemu.md`](codelab/qnx-audio-qemu.md) on every push). It is a 90-minute hands-on lab in the format of
[QNX's codelabs](https://qnx.github.io/codelabs/), and needs no openMHA build. It goes from a silent
VM to a supervised real-time audio app:
- give QEMU a virtio sound card and start io-snd;
- play a tone, then loop the microphone back, with QNX's libasound;
- keep audio running under CPU load with SCHED_FIFO;
- supervise it with SLM;
- guard one setting with a small resource manager;
- keep sound playing while the processing crashes, with a small guard process over message passing:
  `MsgSend`/`MsgReply` per block and a deadline on `MsgReceive` (the design of `hearing-guard`, in
  under 190 lines);
- confine the processing with a security policy: record what the guard and the processing do with
  `secpolgenerate`, read the two types it wrote, and enforce them, so the processing cannot open the
  sound card or kill the guard, even as root.

Every step has been run on QNX 8.0, and the outputs shown are from that run. Under two CPU hogs, the
loopback processed 310 of 1875 blocks at default priority and 1870 of 1875 at SCHED_FIFO 50.

## What is in this repository

| Path | What it is |
|---|---|
| [`guard/`](guard) | `hearing-guard`: owns the sound device, fallback, ceiling, watchdog, safety chime; its message protocol; `hearing-alert`; host tests |
| [`panel/`](panel) | `hearing-panel`: the listener's and the lab's web page, served by the target on port 8080 |
| [`patches/openmha/`](patches/openmha) | 11 patches to openMHA: QNX build support, the ALSA plugin on QNX's libasound, a robust audio loop (with fixes after GitHub's automated review of the upstream PR), the control token, sound IO by message passing, a unit-test tolerance for ARM ([details](docs/porting.md)) |
| [`patches/qnx-virtio-snd/`](patches/qnx-virtio-snd) | 3 fixes to the virtio sound driver: QEMU 11 period completion, driver thread priorities, finding the device without PCI (ARM `virt` board) |
| [`mha-resmgr/`](mha-resmgr) | `/dev/mha`: the resource manager, its rules ([`policy.c`](mha-resmgr/policy.c)) and their host tests |
| [`target/hearing`](target/hearing) | The listener's command: status, volume, programs, live level meter, restart log |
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
  `name_open`/`MsgSendv` in `MHAIOqnxmsg` ([patch 0008](docs/porting.md)). The safety chime is one more
  message type (`GUARD_MSG_ALERT`, [`hearing-alert.c`](guard/hearing-alert.c)).
- **QNX resource manager.** [`mha-resmgr.c`](mha-resmgr/mha-resmgr.c): `resmgr_attach`, `iofunc_*`, a
  custom OCB, `resmgr_msgread`.
- **QNX System Launch and Monitor.** [`slm-hearing.xml`](target/slm-hearing.xml), with wrappers for
  io-snd, which daemonizes ([`io-snd-run.sh`](target/io-snd-run.sh)).
- **QNX sound architecture.** io-snd through QNX's `libasound`; driver threads created with
  `ado_thread_create()` at io-snd's configured priorities, which the image raises to 60 and 56.
- **QNX toolchain and build files.** openMHA's `configure` gains a `QNX` platform using
  `x86_64-pc-nto-qnx8.0.0-g++` ([patch 0001](patches/openmha/0001-Add-QNX-Neutrino-8.0-cross-compile-support.patch)).
- **QNX system image and boot.** [`scripts/50-image.sh`](scripts/50-image.sh) uses `mkqnximage` snippets
  (`ifs_files.custom`, `ifs_start.custom`) to put [`early-hearing.sh`](target/early-hearing.sh) in the
  IFS and start the chain from the IFS startup script as soon as `/data` is mounted; each boot step is
  timed with `CLOCK_MONOTONIC` from kernel start ([`boot-time.sh`](host/boot-time.sh)).
- **QNX security policies.** [`target/secpol/hearing.policy`](target/secpol/hearing.policy), recorded with
  `secpolgenerate` on a `--secpol=develop` image and enforced with `mkqnximage --secpol=secure
  --policy=`; `<SLM:type>` per service; checked with `secpol -f capability` and `on -T`
  ([results](docs/results/secpol-qnx.txt)).
- **QNX users and abilities.** [`guard_priv.h`](guard/guard_priv.h): `procmgr_ability()` with
  `PROCMGR_AID_XPROCESS_QUERY`, a SIGKILL-only `PROCMGR_AID_SIGNAL` subrange and `PROCMGR_AID_SETUID`
  denied, all locked before `setuid`; [`priv-probe.c`](guard/priv-probe.c) shows the result.
- **QNX scheduling.** SCHED_FIFO audio threads; `SCHED_SPORADIC` budgets for a runaway task
  ([`hog.c`](target/src/hog.c), `on -p` for the rest); permission tests with `on -u`.
- **QNX instrumented kernel and tracing.** `tracelogger` on the target and `traceprinter` on the host
  ([`trace-blocks.sh`](host/trace-blocks.sh)) time openMHA's answer to every block from the kernel's own
  thread-state events.
- **QNX system logger.** `slog2_register`/`slog2c`/`slog2f` in the guard (events at a severity) and in
  `/dev/mha` (an audit trail naming each writer's process and user, from `ConnectClientInfo`), read with
  `slog2info`; `channel_connect:slogger_t` in the policy ([results](docs/results/observe-qnx.txt)).
- **QNX process accounting.** `devctl(DCMD_PROC_INFO)` on openMHA's `/proc` entry for its user and
  system time, and `CLOCK_PROCESS_CPUTIME_ID` for the guard's own, every 500 ms.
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

**64-bit ARM** (`aarch64le`, the Raspberry Pi 5's architecture): `ARCH=aarch64le` runs the same steps
beside the x86_64 build, into `~/openmha-qnx-work/out-aarch64le`. It builds openMHA with 109 plugins,
its 14 unit-test runners, the chain's own programs and the virtio sound driver, all as aarch64 ELF
([record](docs/results/build-aarch64le.txt)). The image is for QEMU's `virt` board with a Cortex-A76, the
Pi 5's core; it needs the SDP package `com.qnx.qnx800.target.qemuvirt` (the board's startup program).
`run-qemu.ps1 -Arch aarch64le` boots it. There the whole chain runs as on x86_64: all 233 unit tests
([record](docs/results/unit-tests-aarch64le.txt)) and all 132 on-target checks pass
([record](docs/results/test-hearing-aarch64le.txt), [boot](docs/results/boot-aarch64le.txt)), and so do
the system-log, accounting and hearing-test checks (11 of 11, [record](docs/results/observe-aarch64le.txt)) and
the second supplier's processing in openMHA's place (25 of 25 in 5 runs, [record](docs/results/any-processor-aarch64le.txt)). Two fixes
were needed, both found by that first run: the driver now finds the sound card in virtio-mmio slots, since
QNX has no PCI for `virt` (driver patch 0003), and one openMHA test allowed too little for ARM's fused
multiply-add (openMHA patch 0010). ARM ran under emulation (QEMU TCG on a PC), so the timings in this
README are from x86_64 only.

## Run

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

**The whole story in about 90 seconds:** `host/demo.sh` breaks the running chain six ways (kill and hang
openMHA, kill both while the car sounds a chime, a runaway task with and without a `SCHED_SPORADIC`
budget, a 40 dB gain request, kill the guard) and says after each what the listener heard, from the
guard's own counters. Open the panel's Lab tab beside it to watch the blocks change hands.

The chain is already running: it started at boot. On the target:

```sh
/data/hearing                  # status, including what the guard is playing
/data/hearing watch            # live input and output level meter
sh /data/test-hearing.sh       # 132 checks: rules, bypasses, token, guard, every fault, kept settings, panel, file modes
sh /data/recovery-time.sh 3    # what the listener hears after each fault
sh /data/load-test.sh          # CPU hogs below and above openMHA's priority
sh /data/file-tests.sh         # compression, ceiling, delay and speed at four block sizes
sh /data/run-unit-tests.sh     # openMHA's unit tests on QNX
```

From the host, `host/collect-results.sh` runs all of these and rewrites `docs/results`;
`host/trace-blocks.sh` adds the kernel trace (it needs `traceprinter` from the SDP).

To hear it, boot with your own speakers and microphone: `host/run-qemu.sh pa`, or `-Audio dsound` on
Windows. Use headphones: laptop speakers next to the laptop microphone can howl.

To hear a fault happen to your own voice, run `sh /data/live-demo.sh guard` and talk. Enter kills the
openMHA you are hearing, `b` kills both, `s` hangs it, and `q` ends. After each fault it prints how much
audio the sound card did not play (the driver's own byte counter) and what the guard played instead. It
also records every block the guard sent to the speaker, for `host/listen.py`. `sh /data/live-demo.sh noguard`
runs the same openMHA settings straight on the sound card, with QNX's launcher as the only repair, the way
it was before the guard. Its first test kill on QEMU left 2.2 s unplayed. `sh /data/live-demo.sh back`
brings back the normal chain.

## Limitations

- So far it has run only in QEMU; real hardware is next.
- With real host audio (Windows DirectSound), about 1-3% of blocks are lost to host timing, whatever
  the QEMU buffer setting. With QEMU's timed backend the same chain loses almost nothing.
- The live chain uses 16 ms blocks, and its delay is 82 ms after a block is captured, more from microphone to speaker (see above).
- The fallback is the microphone signal through a simple broadband compressor (3:1 above
  -20 dBFS), then limited, at the broadband gain the listener was getting just before (within 2 dB of the
  fitted output in the listening test, where a fixed gain had been 5 dB louder), but not the listener's
  own 2-band fitting. With one openMHA, about 1 block in 100 missed
  its deadline under QEMU and was played that way; with the standby, none did in 60 s.
- The two openMHAs run the same code, settings and input, so a fault that is in the input or a setting
  (a common-mode fault) can stop both at once. Settings, the likeliest shared path, reach both only
  through `/dev/mha`'s range checks; the standby does not cover the rest, and the guard's fallback
  does, as in the "both killed" row: 1.5-2.0 s of unprocessed but limited sound. A block that comes
  back broken (NaN, infinity, beyond full scale) from both at once is not played either: the test
  that feeds NaN from both openMHAs for 3 s hears the fallback, not silence.
- The guard itself is the one part whose crash costs sound: 0.15-0.27 s of silence while SLM restarts
  it (on QEMU, and longer while anything else competes for the CPU: 0.30-0.49 s with a test polling
  beside it). That is why it is kept small, runs at a fixed priority and has no dependency besides io-snd.
- The default image runs SLM and io-snd as root. The `SECPOL=secure` image confines them by type, but
  its policy was recorded from what the tests do, for this QEMU image; anything else it refuses until
  added.
- The compression programs are demonstrations, not fittings.
- The warning chime is a cabin chime on the one output this demo has; a pedestrian warning plays outside
  the car through its own speaker. The tests show the failure modes from the recalls tried against this
  design, not that it meets FMVSS 141, FMVSS 208 or UN R138.
- The web panel has no login: anyone who can reach port 8080 can change the volume and the program,
  within the fitted limits and no further. The QEMU launchers forward it to 127.0.0.1 only.

## Credits

- openMHA: HörTech gGmbH and Hörzentrum Oldenburg gGmbH.
- qnx-virtio-snd: Adrian Ferguson (Midknight56).
- The independent checks ([docs/independent-checks.md](docs/independent-checks.md)) ran three tools by other QNX Global
  Hackathon entrants: [resfuzz](https://github.com/itulo/resfuzz) (itulo), [Sentinel](https://github.com/dropjoin/sentinel-qnx)
  (dropjoin) and [TraceLens](https://github.com/sheikh2583/QNX-Global-Hackathon) (sheikh2583).

See [NOTICE.md](NOTICE.md).
