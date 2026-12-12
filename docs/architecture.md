# Architecture

## Processes

| Process | Started by | User | Priority | Role |
|---|---|---|---|---|
| `slm` | the IFS startup script → `/proc/boot/early-hearing.sh` → `/data/hearing-up.sh`, as soon as `/data` is mounted | root | 30 (SLM default) | Starts the components below in order, restarts any that dies |
| `io-snd` + virtio driver | SLM (via `io-snd-run.sh`) | root | interrupt thread 60, data threads 56 and 55 | QNX sound service; virtio-sound device |
| `hearing-guard` | SLM (via `guard-run.sh`) | 1501, two locked abilities | SCHED_FIFO 53, writer thread 10 | Owns the sound device. Plays openMHA's output, or its own fallback; limits every block; watchdog |
| `mha` (openMHA A) | SLM (via `openmha-run.sh`) | 1500 | audio thread SCHED_FIFO 50, control 10 | Signal processing; gets its audio from the guard by message passing; control port on 127.0.0.1:33337, token required |
| `mha-b` (openMHA B) | SLM (via `openmha-run.sh b`) | 1500 | as A | The hot standby: the same binary (a hard link) and chain, control port 33338. Processes every block too; the guard plays whichever one it is following and switches in the same block |
| `mha-resmgr` | SLM | 1502 once `/dev/mha` is registered | 10 | Registers `/dev/mha`; checks every line against the rules, forwards allowed lines to both openMHAs; keeps the listener's settings |
| `hearing-scene` | SLM (via `hearing-scene-run.sh`) | 1503 | 8 | Classifies the acoustic scene from the guard's input (read-only shared memory) and asks `/dev/mha` for the program that suits it |
| `hearing-panel` | SLM (via `hearing-panel-run.sh`) | 1504 | 10 | The listener's and the lab's web page on port 8080: reads the status files, writes to `/dev/mha` like any client |
| `hearing-alert` | the car's alert service, when a chime is due (here: the tests) | 1505 | the caller's | Asks the guard for a safety chime by message passing; the guard plays it whatever openMHA is doing |

The sound path runs above everything else: io-snd and the driver (55-60), then the guard (53), then
openMHA's audio thread (50), then all other work. `hearing-up.sh` sets io-snd's priorities in its
configuration (`intr_thread_prio=60`, `data_thread_prio=56`; driver patch 0002 makes the virtio driver
honour them). A task that runs away above openMHA's priority therefore starves openMHA, but not the sound.

**Early audio.** The chain starts from the IFS startup script, not at the end of the image's startup:
[`early-hearing.sh`](../target/early-hearing.sh) waits only for `/data` (it waits for `/dev/random`,
which the startup starts right after mounting it) and runs `hearing-up.sh` beside the rest of the
startup. io-snd and the guard need nothing else; openMHA, `mha-resmgr` and the panel wait for the
socket stack (their control ports are TCP on 127.0.0.1), and openMHA also waits for the guard's name, so
at boot the sound path is up first and plays the limited microphone until openMHA's first block. Each
step is stamped in seconds since the kernel started (`since-boot`) in `/tmp/hearing-boot.log`;
[`boot-time.sh`](../host/boot-time.sh) reboots three times and records them
([results](results/boot-time-qnx.txt)).

SLM dependencies ([`target/slm-hearing.xml`](../target/slm-hearing.xml)): one.

```
io-snd ──(session)──► hearing-guard
```

`session` means: when the component depended on is restarted, the dependent one is stopped and restarted
with it. The guard's PCM handles die with the old io-snd, so it restarts with it.

Nothing else depends on anything, on purpose: SLM restarts a component's dependents whenever it restarts
(with or without `state="session"`), and each restart would cost something.
- openMHA finds the guard by name and reconnects when the guard restarts, so a crash of the sound
  service or of the guard does not restart openMHA, and the listener's settings never leave it.
- `mha-resmgr` reconnects to a restarted openMHA by itself and replays the listener's kept settings
  (below) to it before anything else, so `/dev/mha` stays up while an openMHA restarts (and a new
  openMHA also loads them itself, `openmha-run.sh`, before its first block).
- `hearing-scene` waits for the guard's shared memory and for `/dev/mha` itself, and nothing waits for
  it. Neither does anything wait for `hearing-panel`.

## Audio path

```
virtio-snd capture ─► io-snd (no software mixer) ─► libasound ─► hearing-guard (FIFO 53) ─► /dev/shmem/hearing-input
        │  input block n (MsgReply), to both openMHAs   ▲  output block n (MsgSendv), due by the deadline      (read-only, for hearing-scene)
        ▼                                               │
   openMHA A and openMHA B, each with an MHAIOqnxmsg audio thread (FIFO 50):
   transducers: calib_in ─► mhachain:
       rmslevel:in ─► wavrec:rec_in ─► overlapadd [fftfilterbank (2 bands, 2 kHz) ─► dc ─► combinechannels]
       ─► gain:volume ─► rmslevel:out ─► wavrec:rec_out
   transducers: calib_out (soft clip from 0.1, hard limit 0.2)

hearing-guard: the active openMHA's block n if it arrived in time, else the standby's block n (which
               becomes the active one), else the input itself (fallback);
               always limited to 0.2 ─► libasound ─► io-snd ─► virtio-snd playback
```

48 kHz, 2 channels, 768-frame (16 ms) blocks, S16_LE at the device. `dc` is openMHA's multiband dynamic
compressor: the gain table gives more gain to soft sounds than to loud ones.

**Delay.** The processing itself (overlap-add with a 1536-sample window in a 2048-point FFT) delays the
sound by 21.3 ms at 16 ms blocks. The same chain at 1 ms blocks (96-sample window, 256-point FFT) delays
it by 2.7 ms ([measured](results/file-tests.md) with an impulse through the chain on QNX). The device path
adds at least one block on capture and one on playback; the guard adds none (openMHA's block n goes out
in period n). Hearing aids aim for under about 10 ms in total; under QEMU the block size cannot go below
16 ms without dropouts, so the live chain here demonstrates the processing and the supervision, not
hearing-aid latency. On hardware, 1-2 ms blocks are the target.

## hearing-guard

[`guard/hearing-guard.c`](../guard/hearing-guard.c) is about 1250 lines of C, plus the pure functions in
[`guard_dsp.h`](../guard/guard_dsp.h) and [`guard_watch.h`](../guard/guard_watch.h) that the host tests cover. It is the only process that
opens the sound device. openMHA's IO library [`MHAIOqnxmsg`](../patches/openmha) (openMHA patch 0008)
opens no device; it exchanges one block per period with the guard over QNX message passing
([`guard_msg.h`](../guard/guard_msg.h)):

```
openMHA  MsgSendv(hello)                  → guard replies with input block 0
openMHA  MsgSendv(output of block n)      → guard replies with input block n+1
```

Nothing in this is about openMHA. Another supplier's processing speaks the same two messages through
[`guard_client.h`](../guard/guard_client.h) (`guard_client_open`, then `guard_client_block` once per block);
[`speech-lift`](../guard/speech-lift.c) is such a client, and [`target/any-processor.sh`](../target/any-processor.sh)
runs two copies of it in openMHA's place and kills them
([results](results/any-processor-qnx.txt)). The guard tells clients apart only by user (`-u`) and serves two at a
time, so the active one and its standby can be any processing, as long as both run as that user.

For every block the guard:
1. reads the input block from io-snd, and copies it (mono) into the shared memory hearing-scene reads;
2. replies to each connected openMHA (reply-blocked since its last send) with that block, the active one
   first;
3. waits for their output for it, with `TimerTimeout` on `MsgReceive`, until the deadline: 14 ms after
   the input arrived, of the 16 ms period;
4. plays the active openMHA's block if it came in time; else the standby's, if that came in time (the
   standby becomes the active one); or else the input itself, at the gain the listener was getting just before, through a broadband
   compressor (`-k`, 3:1 above -20 dBFS; the **fallback**);
5. limits every sample to the ceiling (0.2 full scale; NaN becomes 0) and writes the block to io-snd.

So a late, missing or broken block from one openMHA costs nothing while the other answers, and costs a
block its processing, never its sound, when neither does. A late answer is not played; the openMHA that
sent it gets the next input block.

**Hot standby.** Two openMHAs, the same binary and chain under one user, both connect and both process
every block, so the standby is never cold: its filterbank, compressor state and settings are those of the
active one. `mha-resmgr` applies every accepted write to both, and replays the kept settings to one that
restarts. When both answered, the guard compares the two outputs sample by sample (they "match" when no
sample differs by more than 1e-4, -80 dB re full scale); it also compares a standby's late answer with the
block that was played. Its status reports how many blocks were compared and matched, mismatch episodes,
and how long a restarted openMHA took to match the running one. On QEMU the two match in nearly every block
compared: over the 25 minutes of the results run they parted 3 times, for 35-113 ms each, which is
most likely a setting reaching one openMHA a block before the other (`/dev/mha` writes them one after
the other), and matched again by themselves (a new one matches 32-160 ms after it connects, median 96 ms over 83 restarts in [the guard log](results/guard-log-qnx.txt)); a restart of either then costs the listener nothing that can
be heard ([listening test](listen)).

Why not a cold spare, started when the first dies? Starting openMHA takes 1.6-4 s under QEMU (the
fallback times in the README), and a cold spare's compressor would start from rest. Two copies cost twice
the processing, which is the price of a zero-gap switch; on hardware with a spare core it is cheap.

A new client's first two blocks are played from the fallback even when they come in time: openMHA's
filterbank starts with silence (its delay is 21 ms at 16 ms blocks), and a block of it would be the one
silent block of a restart.

**The watchdog.** If openMHA has held an input block for 500 ms without answering, the guard asks the
kernel what openMHA's audio thread is doing (`devctl(DCMD_PROC_TIDSTATUS)` on `/proc/<pid>/ctl`: thread
state and CPU time) and decides ([`guard_watch.h`](../guard/guard_watch.h)):

| openMHA's audio thread | Verdict | Action |
|---|---|---|
| stopped (`SIGSTOP`, a debugger) or blocked (on a mutex, a device, another process) | hung | `SIGKILL`; SLM starts a new one |
| blocked on the guard itself (its block not yet received, or waiting for the guard's reply) | the guard's wait, not openMHA's | wait |
| blocked while another thread of the same openMHA is ready and gets no CPU | starved: it waits for a starved thread | wait |
| ready or running, used at most half of the next 500 ms | starved by higher-priority work | wait: a new openMHA would starve too |
| running, used more than half of the next 500 ms without answering | livelock | `SIGKILL` |
| gone | | wait for the disconnect pulse |

A starved openMHA is left alone, and the guard keeps playing the fallback (the load test: two CPU hogs at
priority 51 for 10 s, and openMHA is still the same process afterwards). The two "wait" rows for a
blocked thread came from the secure image's test runs, where the watchdog occasionally stopped a healthy
openMHA: once while io-snd was restarting (openMHA's block was waiting for the guard, which was waiting
for the sound device), and once under the CPU hogs (openMHA's audio thread was waiting for one of its
own threads, which was starved). `ts.blocked.connect.pid` names the process a send- or reply-blocked
thread waits on; the other threads are found by asking `DCMD_PROC_TIDSTATUS` for each thread id in turn.
After the change, three runs in a row passed every check. The new openMHA after a kill
loads the listener's kept settings before it processes its first block.

**No file I/O on the audio thread.** The SCHED_FIFO 53 thread hands log lines, the per-block level
record and a seqlock snapshot of its counters to a second thread at priority 10, through lock-free
rings; that thread writes the files (the status every 500 ms, at once on a change of mode). A full ring
drops lines and counts them (`log_lines_lost`), so a slow disk never delays a block.

**QNX mechanisms it uses:**
- Its own channel, `ChannelCreate(_NTO_CHF_FIXED_PRIORITY | _NTO_CHF_UNBLOCK | _NTO_CHF_DISCONNECT)`,
  published under a name with `dispatch_create_channel` and `name_attach`
  (`/dev/name/local/hearing-guard`). `_NTO_CHF_FIXED_PRIORITY` keeps a message from openMHA from lowering
  the guard's thread to openMHA's priority (QNX's default priority inheritance).
- `_PULSE_CODE_DISCONNECT` tells the guard at once that openMHA is gone; `_PULSE_CODE_UNBLOCK` lets a
  reply-blocked openMHA that is being killed go.
- `ConnectClientInfo` gives the client's credentials: only a client with the configured user ID (`-u`,
  1500, openMHA's user) may feed the speaker; root is refused too. A third client is refused while the
  two openMHAs are connected ([`guard-probe`](../guard/guard-probe.c) checks both on the target).
- POSIX shared memory (`shm_open`, `mmap`) for the input copy: created after the guard drops root, so it
  belongs to the guard's user, mode 0644. The guard refuses an object that another user created first
  (it could write what hearing-scene reads), and `hearing-up.sh` removes any at boot.
- `devctl(DCMD_PROC_TIDSTATUS)` on `/proc/<pid>/ctl` gives the watchdog openMHA's audio thread state and
  CPU time (see "The watchdog" above).
- `procmgr_ability()`: started as root, the guard becomes uid 1501 before anything else and keeps
  only two abilities, locked: `PROCMGR_AID_XPROCESS_QUERY` (the `/proc` query above, for another user's
  process) and `PROCMGR_AID_SIGNAL` with the subrange SIGKILL..SIGKILL, so the one signal it can send
  another user is the watchdog's. Measured on the target as uid 1501: SIGTERM and SIGSTOP to openMHA
  are refused, SIGKILL is sent, `setuid(0)` is refused; without the two abilities the `/proc` open and
  the kill are refused. Its priority (below 64), channel, name and the sound device need no ability.

**Why a separate process.** openMHA is large (a framework, 110 plugins, a configuration language) and
can be reconfigured over its control port. The guard is small, has no configuration interface after it
starts, and runs above openMHA. Whatever openMHA does, the guard decides what reaches the speaker: the
level never passes the ceiling, and the sound never stops while io-snd runs. Its sample processing is
plain C ([`guard_dsp.h`](../guard/guard_dsp.h)), tested on the host with a property test over arbitrary
float bit patterns (NaN, infinities, huge values) in CI.

**What the listener hears during a fallback** is the microphone signal itself, limited, without the
compression and volume of their program. That is chosen over silence: silence is the failure the listener
cannot work around. Its gain is the average of (output - input) over openMHA's last ~2 s of blocks with
sound in them, frozen when the fallback starts, never above `-g` (0 dB here) and never below -40 dB, so
the fallback is about as loud as the program it stands in for (within 2 dB in the
[listening test](listen)) and never louder than the configured maximum.

**Alerts: a chime that keeps playing through processing faults.** In a car, the hearing-loss component sits in the
path of the speech, but a seat-belt or door chime must sound whatever that component is doing. So the
guard plays it itself. A car's alert service (here uid 1505, `hearing-guard -a 1505`) sends
`GUARD_MSG_ALERT` with a repeat count ([`hearing-alert`](../guard/hearing-alert.c)); the guard replies at
once and from the next block mixes in a two-tone chime (880 then 660 Hz, 160 ms each, every 500 ms),
after it has chosen the block's source and before the output ceiling
([`guard_chime_mix`](../guard/guard_dsp.h)). The chime is therefore in openMHA's output, the standby's
or the fallback alike, and still under the ceiling. openMHA's user may connect to send blocks but is
refused an alert (`EPERM`), and so is root; a repeat count outside 1-8 is refused (`EINVAL`). While the
guard itself is being restarted there is nobody to play it: `hearing-alert` retries every 10 ms and the
chime is late by the restart, never dropped.

Two things keep it heard, both added after trying the failures from NHTSA's recalls against it
([impact](impact.md)):
- **The rest is ducked as far as it must be.** At least 12 dB, and more for a loud block: the guard
  measures each block's level before mixing and ducks it until it is 10 dB under the notes' level (at
  most to -40 dB), with every change of the duck ramped over 5 ms. The notes start 5 ms into each repeat,
  once the duck has settled. After the ceiling, it measures how far the rest of the block was under the
  notes and publishes the worst figure for the latest alert (`last_alert_clear_db`).
- **A block the device rejects does not take the chime with it.** The guard keeps the chime's state
  from before each block; if the write to io-snd fails (an underrun), it puts that state back, so the
  same part of the chime goes into the next block (`alert_blocks_replayed`). The alert counters count
  only blocks the device took.

The host tests check its length, level, that it has no clicks, the duck and its release, the deeper duck
under a loud block, a replayed block identical to the lost one, and that any block with a chime in it
stays within the ceiling. On the target, [`recall-modes.sh`](../target/recall-modes.sh) tries six failure
modes and [`chime_check.py`](../tools/chime_check.py) checks each chime again from the guard's record of
what it played.

## Scene classifier: the model proposes, `/dev/mha` decides

Hearing aids switch programs by the place their listener is in: more lift for soft speech in a quiet room,
less low-frequency gain in noise. [`hearing-scene`](../scene/hearing-scene.c) does that here, and is built
so that being wrong is harmless:

```
hearing-guard ──► /dev/shmem/hearing-input (mode 0644, the guard's user) ──► hearing-scene (uid 1503, priority 8)
                                                                               │ every 0.5 s: 12 features over the
                                                                               │ last 1 s ─► 12-16-4 network
                                                                               │ after 3 s of agreement:
                                                                               ▼
                                                  /dev/mha: write  mha...dc.gtdata=<the program's table>
                                                  the rules check it like anyone's (-10 ... 30 dB) ─► both openMHAs
```

- **Input.** The guard copies every input block into a 2 s shared-memory ring ([`scene_ring.h`](../scene/scene_ring.h))
  with one counter; hearing-scene maps it read-only, copies the blocks it has not seen and throws away
  any the guard overwrote meanwhile. The guard never waits for it; the cost to the audio thread is one
  3 KB copy per block. hearing-scene uses the ring only if the guard's user owns it and no one else may
  write it.
- **Features** ([`scene_features.h`](../scene/scene_features.h), plain C): per block, the level in three
  bands (one-pole splits at 500 Hz and 2 kHz) and the zero-crossing rate; per 1 s window, 12 numbers: the
  level and how much and how fast it moves (speech comes and goes about four times a second), the spectral
  tilt and how it moves, the crossing rate and its spread, the share of pauses, the level's smoothness and
  its peaks. The same header is compiled into [`scene-feat`](../scene/scene-feat.c) on the host for
  training, so the model is trained on exactly the numbers it sees on QNX.
- **Model.** 12 inputs, 16 tanh units, 4 outputs (quiet, everyday, noisy, music: the four programs of
  `hearing`), trained in numpy by [`train.py`](../scene/train.py) and written out as a C header
  ([`scene_model.h`](../scene/scene_model.h): 276 weights and biases). Inference is a few hundred multiply-adds every
  0.5 s.
- **Decision.** The probabilities are averaged over 3 s; the program changes when one scene has led for
  3 s with at least 0.6 of the averaged probability. A program the listener sets by hand (the table in
  openMHA is not the last one hearing-scene set) is left alone for 5 minutes; `hearing auto off` stops it.
- **Authority.** None of its own. It runs as its own user at priority 8, below everything in the audio
  path, has no openMHA token and changes a program only by writing to `/dev/mha`, where the manager's
  rules apply as to any writer. A 40 dB table it proposes (`-P noisy=...`, as a corrupted model or table
  would) is refused with `EPERM` and never reaches openMHA. If it crashes, SLM restarts it and the sound
  does not notice ([checks](../target/test-hearing.sh), part 4).

**Training data, and what the accuracy means.** Generated, so every clip's label is known: speech from Windows text-to-speech voices
([`make-voices.ps1`](../scene/make-voices.ps1), three voices at three rates), room noise with hum, babble
from several talkers, traffic rumble, cafeteria clatter, wideband noise, and generated music (chords,
melody, bass, sometimes drums), at a range of levels and signal-to-noise ratios, sometimes through a
duller microphone. One voice is held out completely, even from the babble. On clips built from it:
93.7% of 1 s decisions and 99.5% of 6 s clips are right ([report](../scene/report.txt), with the
confusion matrix; everyday and noisy are confused most, at the signal-to-noise ratios where they meet).
On the target, [`scene-demo.sh`](../target/scene-demo.sh) plays a minute through five places from the
held-out voice through the live chain: every place got its program, 4.3-8.5 s after it began, with no
wrong change ([picture and sound](scene)). It has never heard a real room: this shows the architecture
(a learned component with no authority of its own), not a validated classifier.

## The panel: a web page that is one more client

[`hearing-panel`](../panel/hearing-panel.c) is a small HTTP server on the target (port 8080; the QEMU
launchers forward `127.0.0.1:8080` to it) that serves [one page](../panel/index.html), with no scripts
or fonts from the network, and a JSON API. The page polls `GET /api/state` four times a second.

- **Listener tab**: what is playing now in words (processing, the guard's unprocessed fallback, or the
  sound restarting), the level around the listener and at the ear, volume, the four programs, the
  automatic program switch with what the classifier hears, and each change with `/dev/mha`'s answer,
  refusals included.
- **Start from your hearing test** (Listener tab): eight audiogram thresholds go to `POST /api/fit`; the
  panel computes a starting table with the half-gain rule ([`fit.h`](../panel/fit.h): soft 0.65, speech
  0.5 and loud 0.2 of each band's mean loss, every gain held to [-10, 30] dB) and writes it to
  `/dev/mha`, whose rules check it again. Malformed tests get HTTP 400 and nothing is sent. The rule is
  tested on the host and in CI ([`panel/tests`](../panel/tests)), the endpoint on the target by
  [`host/observe.sh`](../host/observe.sh).
- **Lab tab**: which process made each block over the last 60 s (openMHA A, openMHA B or the fallback,
  from the guard's counters every half second), input and output level, the guard's counters, the gain
  table in use, the chain's processes with their users and the CPU the guard reads for itself and each
  openMHA, the guard's log, and a button that sends a 40 dB gain table and shows the refusal word for
  word, then reads the table back.

It has no authority of its own. Every change is one line written to `/dev/mha` on one open (the reply
belongs to that open), so the manager's rules apply exactly as for the `hearing` command or the
classifier. It runs as uid 1504 at priority 10, cannot read openMHA's control token, and, as that user,
cannot read another user's `/proc/<pid>/exefile`: it names the chain's processes by their owners (each
component has its own user) and reads which openMHA is played from the guard's status. On the
`SECPOL=secure` image its type, `panel_t`, may connect only to the TCP stack (to serve the page) and to
`/dev/mha`'s manager. One connection at a time with 2 s socket timeouts, so a slow or hostile browser
holds only the panel. `test-hearing.sh` checks its user and priority, the API, a refused 40 dB table, an
applied and a refused volume, the token, the direct port, and that killing it costs the sound nothing.

## What the chain reports, and where

| what | written by | read with |
|---|---|---|
| events, each at a slog2 severity: refusals, fallbacks, kills and mismatches are warnings, sound-device failures errors | the guard's writer thread (never the audio thread), buffer set `hearing-guard` | `slog2info -b hearing_guard`; also `/tmp/hearing-guard.log` |
| every change and refusal at `/dev/mha`, with the writer's pid and user (`ConnectClientInfo`); read-only queries are not logged | `mha-resmgr`, buffer set `mha-resmgr` | `slog2info -b mha_resmgr` |
| counters, timing, delay, chime figures, and CPU: the guard's own (`CLOCK_PROCESS_CPUTIME_ID`) and each openMHA's (`DCMD_PROC_INFO` user + system time), % of one CPU over the last 500 ms | the guard, every 500 ms (audio thread: two `devctl()` calls per half second) | `/tmp/hearing-guard.status`, the panel, `hearing` |
| every block's timing from the kernel's own events | `tracelogger` | `host/trace-blocks.sh` |

The guard and `/dev/mha` carry on if `slogger2` is not running (their buffers are then simply not
registered). On the secure image their types gain `channel_connect:slogger_t` and nothing else; the
policy check in `test-hearing.sh` pins the guard's connections to io-snd and the logger.
`host/observe.sh` checks the CPU figures, the logs and the hearing-test endpoint on the running target
([normal](results/observe-qnx.txt), [secure](results/observe-secure-qnx.txt)).

## Control path and rules

openMHA accepts any configuration command on its TCP port. That includes:
- `?read:file`, which loads a configuration into any node;
- `?save`, which writes files;
- `?addsubst`, which defines text substitutions;
- `cmd=quit`.

openMHA's parser also expands `$[name]` and `${VAR}` and trims white space around every `.`. A filter that
compares text can therefore be bypassed by spelling the same variable differently. This was found and
fixed while building this project (see the [engineering log](engineering-log.md)).

### `/dev/mha`

```
echo "mha.mhachain.volume.gains=[-15 -15]" > /dev/mha   # write(): checked, then forwarded
cat /dev/mha                                            # read(): openMHA's reply, or manager status
```

[`mha-resmgr.c`](../mha-resmgr/mha-resmgr.c) is a QNX resource manager: `resmgr_attach`, the `iofunc`
defaults, a custom OCB per open, and `resmgr_msgread` for writes. The rules are in
[`policy.c`](../mha-resmgr/policy.c), which is plain C and tested on the host (below). For every write:

1. Split the text into lines. Put each line into the canonical form openMHA's parser will see:
   - white space around `.`, `=` and `?` is removed;
   - a name may contain only letters, digits, `_` and `.`;
   - white space inside a name is refused.

   Refuse `$` (openMHA would expand it after the check), control characters, and any query command that
   is not on a read-only list. Check assignments against:
   - limit rules (`-l var:min:max` caps every number in a scalar, vector or matrix value, and only plain
     decimal numbers are accepted);
   - deny prefixes (`-x`);
   - allow prefixes (`-a`). Once one is given, every setting without a limit rule or allow prefix is
     read-only.
2. If any line is refused, send nothing and fail the write with `EPERM`; `cat /dev/mha` says why.
3. Otherwise send the **canonical** lines, so what was checked is exactly what openMHA receives. Before
   each assignment, read openMHA's current value. If openMHA itself rejects a later line (for example a
   gain table of the wrong size), put the earlier lines back and fail the write with `EINVAL`. A write
   is applied whole or not at all, and the kept settings change only when it was applied.
4. Keep openMHA's replies for the next `read()` on that open.

The rules used by the image ([`mha-rules.args`](../target/mha-rules.args)):

| Rule | Effect |
|---|---|
| `-l mha.mhachain.volume.gains:-40:0` | Volume at most 0 dB |
| `-l mha.mhachain.overlapadd.mhachain.dc.gtdata:-10:30` | Compression gains within -10 … 30 dB (the `hearing` programs) |
| `-a mha.mhachain.rec_in.record`, `-a mha.mhachain.rec_out.record` | Recording can be switched on and off (not where it writes) |
| everything else | Read-only: output ceiling, calibration, processing chain, audio IO and priority, record paths |
| `-x cmd=` | Cannot stop or quit openMHA |

### The control token

`/dev/mha` only helps if it is the only way in. openMHA patch 0007 adds `--token-file`. With it, openMHA
answers only connections whose first line is the token; any other connection gets
`control token required` and is closed. `hearing-up.sh` writes a new random token at every start to
`/data/var/run/hearing/control.token` (directory 0700, file 0400, owner 1500, openMHA's user).
`mha-resmgr -t` reads it as root, before it drops to its own user. A process running as any other user
cannot read it, so it reaches openMHA only through `/dev/mha`, where the rules apply. `test-hearing.sh` checks this as `qnxuser`:
- a direct TCP connection is refused;
- `/dev/mha` works within the rules;
- a connection to the guard is refused.

### What it does not protect against

On the default image, root can do anything: read the token, kill processes, write to the sound device,
and SLM and io-snd run as root. The five hearing-aid services run as five users: openMHA as 1500, the
guard as 1501 (with the two abilities above), `mha-resmgr` as 1502 once `/dev/mha` is registered, hearing-scene as 1503
and hearing-panel as 1504,
with setuid locked off. So openMHA, which parses configuration text, cannot signal the guard or the
manager, and a bug in the manager cannot do more than an ordinary user can (`test-hearing.sh` checks the
users and that openMHA's user cannot stop the guard). The level is limited twice: by openMHA's `calib_out`
stage, which the rules keep anyone without root from changing, and by the guard, which no control path
reaches.

The image built with `SECPOL=secure` closes the rest with a QNX security policy (next section): there,
even uid 0 is limited to what its type allows.

### Security policy (`SECPOL=secure`)

[`target/secpol/hearing.policy`](../target/secpol/hearing.policy) is a QNX security policy for the whole
image. `scripts/50-image.sh` builds it in with `mkqnximage --secpol=secure --policy=...`. procnto then
refuses any ability, path attach or channel connection that the process's type is not given, whatever
its uid. Root's SSH shell is a type too (`user_root_t`), and it cannot load another policy (`secpolpush`
is refused).

SLM starts each service under its own type (`<SLM:type>` in
[`slm-hearing.xml`](../target/slm-hearing.xml); without a policy SLM ignores it):

| type | runs | may | may not |
|---|---|---|---|
| `slm_t` | SLM (uid 0) | start processes as the six types below, send SIGTERM | anything else: no other type, no other signal |
| `io_snd_t` | io-snd (uid 0) | map DMA memory, use its interrupt, register `/dev/snd` | send signals, start other types |
| `hearing_guard_t` | the guard (1501) | connect to io-snd, register `/dev/name/local/hearing-guard`, read thread state of uid 1500, send SIGKILL | send any other signal, setuid to anything but 1501, connect to anything else |
| `mha_t` | openMHA (1500) | connect to the guard, pipes and the TCP stack | **open the sound card** (no connection to `io_snd_t`), send any signal, register any path |
| `mha_resmgr_t` | `mha-resmgr` (1502) | register `/dev/mha`, connect to the TCP stack (both openMHAs' control ports, also after it has become 1502, to reconnect) | register anything else, send signals |
| `scene_t` | `hearing-scene` (1503) | connect to `mha-resmgr` (that is, write to `/dev/mha`) | **open the sound card, reach openMHA's control port** (no TCP), connect to the guard, send any signal, register any path, raise its priority |
| `panel_t` | `hearing-panel` (1504) | connect to the TCP stack (serve port 8080) and to `mha-resmgr` | **open the sound card**, connect to the guard, send any signal, register any path. It can reach openMHA's TCP port, which turns it away without the token |

With this policy, openMHA cannot reach the sound card itself, even as uid 0: only the guard can. So the
guard's limit on every sample cannot be bypassed from openMHA.

How it was made. An image built with `SECPOL=develop` runs `secpolgenerate`, which records every ability
each type uses. With `option unrestricted` in `/data/var/secpol/config` (one `sed` and a reboot), nothing
is refused while it records. The chain was then run through every test: `test-hearing.sh`,
`recovery-time.sh`, `chaos.sh`, `load-test.sh`, `delay-test.sh` and `run-gain.sh`. The recorded policy
(`/dev/secpolgenerate/policy`) is the file, with two changes, both marked in it:
- io-snd's physical-memory ranges are widened. secpolgenerate recorded the addresses of one run and
  warned about them: io-snd's DMA pool is in system RAM, at a different address on every boot, so the
  first secure boot failed with "Failed to map shared dma memory pool".
- One rule lets root's shell switch to `mha_t`, so the tests can act as openMHA. `secpolcompile` accepts
  a type switch only if it gives up abilities. It refused the same rule for `hearing_guard_t`, which can
  do things `user_root_t` cannot.

Re-recorded for the hot standby and the scene classifier (every test and both demos under
`secpolgenerate`). Two changes were taken, by hand, each explained in the file:
- `scene_t`, as recorded, except its priority rule. Recorded as `priority:0-253`, narrowed to `8`, the
  type would not start at all: SLM and `on -T scene_t` both got `EPERM`, because the new process starts
  at its parent's priority (10) before `on -p 8` lowers it. Priority 8 is below the unprivileged maximum,
  so the type needs no priority ability.
- `mha_resmgr_t` may now connect to the TCP stack as non-root. With the standby it is no longer
  restarted with openMHA but reconnects as uid 1502; without the rule every reconnect was refused, which
  `test-hearing.sh` caught as "openMHA not reachable" after the first openMHA crash.

- `panel_t`, written by hand on the pattern of `scene_t` after the web panel was added, with the TCP
  stack it needs to serve the page (and `network/jailroot`, as openMHA's type has it). Under it, the
  panel's checks and every other check pass (120 of 120, three runs in a row).

The rest of the new recording was left out: it came from the tests' own attempts, which unrestricted
recording lets through (`mha_t` connecting to `io_snd_t` is the check that openMHA's type cannot open
the sound card).

Under a policy, a process's abilities come from its type, not from its uid or its `procmgr_ability()`
calls. On the secure image, `test-hearing.sh` therefore runs its "as openMHA" checks with `on -T mha_t`.
It reads the guard's limits from the loaded policy (`secpol -t hearing_guard_t -f capability`) instead
of running `priv-probe`. It adds checks for each service's type, `mha_t` refused the sound card and
any signal to the guard even as uid 0, the guard untouched afterwards, and `scene_t` allowed a connection
to `/dev/mha`'s manager only and refused the sound card. Result: 138 of 138
([`test-hearing-secure-qnx.txt`](results/test-hearing-secure-qnx.txt), with the evidence in
[`secpol-qnx.txt`](results/secpol-qnx.txt)).

Not covered: the policy is specific to this QEMU image (its drivers and services), and it was generated
from the behaviour the tests exercise. Something the tests never do is refused in secure mode until it
is added.

### Tests

- **Host**, all in CI (`.github/workflows/ci.yml`) under AddressSanitizer and UBSan:
  - [`mha-resmgr/tests`](../mha-resmgr/tests): a table of 64 cases, including every bypass above; a
    differential property test over millions of random lines, in which, for every line the policy
    accepts, an independent model of openMHA's parser must resolve the original and the canonical line
    to the same variable, which must be allowed and in range; a libFuzzer target.
  - [`guard/tests`](../guard/tests): the guard's output stage. For millions of samples of any bit
    pattern and random ceilings, every output sample is finite and within the ceiling, in float and in
    S16.
- **Target:** [`target/test-hearing.sh`](../target/test-hearing.sh) runs the same attacks against the live
  chain on QNX, and every fault below.

### Kept settings

`mha-resmgr -s /data/var/hearing/user.state` saves the last accepted value of every limit-rule variable (the
listener's volume and program). It writes a temporary file, calls `fsync`, then renames it over the state
file. When the manager starts, it replays each saved line through the same rules before registering
`/dev/mha`, and `openmha-run.sh` loads the same lines (checked by `mha-resmgr -C`) before openMHA
starts. So:
- after any crash, the listener gets their own settings back, not the defaults;
- an edited state file cannot carry an out-of-range value (`test-hearing.sh` checks both).

The checked lines go to `/data/var/run/hearing-kept/a.cfg` (and `b.cfg`), in a directory only root may
write, not to `/tmp`: the other openMHA runs as the same user, and must not be able to change the
settings between the check and the read. The chain runs with umask 022, so no file it makes is writable
by another user; `test-hearing.sh` checks seven of them.

## Failure handling

| Fault | Detected by | What the listener hears | Recovery |
|---|---|---|---|
| the openMHA being played crashes | the guard (disconnect pulse, or the deadline) | the standby's output for that same block; 0-16 ms of fallback measured | SLM restarts it (back-off 0) with the kept settings; `/dev/mha` mirrors to it again when it is back |
| the openMHA being played hangs | the guard (deadline, then 500 ms watchdog, which asks the kernel for its thread state) | the standby's output; 0-16 ms of fallback measured | the guard kills it, SLM restarts it |
| the standby crashes or hangs | the guard (same) | the played openMHA carries on; while the standby is down its late blocks have no cover (0 ms of fallback in the last 8 runs) | the same as above |
| both openMHAs crash (or a common-mode fault: the same bad input or setting stops both) | the guard | the fallback in that same block, limited; no gap (1.5-2.0 s measured) | SLM restarts both; the first one back is played |
| both openMHAs are starved of CPU | the guard (deadline; the watchdog sees a ready thread that gets no CPU) | the fallback; no gap | nothing: openMHA answers again when the load ends |
| openMHA sends a late or broken block | the guard (deadline; NaN, size) | that block from the fallback; every sample limited | none needed |
| the guard crashes | SLM | a gap (0.15-0.27 s measured, 0.30-0.49 s with a test polling beside it): the one part whose crash costs sound | SLM restarts the guard; both openMHAs reconnect by themselves |
| io-snd crashes | `io-snd-run.sh` sees `/dev/snd/pcmC0D1c` disappear and exits | a gap until io-snd is back (see the [results](results/)) | SLM restarts io-snd, then the guard (session); both openMHAs reconnect by themselves |
| mha-resmgr crashes | SLM | nothing | restart; it replays the kept settings to both openMHAs; audio is unaffected |
| hearing-scene crashes | SLM | nothing (it only reads the input and asks `/dev/mha`) | restart |
| A component keeps crashing | SLM | — | restarted up to 10 times a minute (`slm -R 10/min`), then left stopped |

The measured figures are in [`results/recovery-time-qnx.txt`](results/recovery-time-qnx.txt) and
[`results/load-test-qnx.txt`](results/load-test-qnx.txt).
