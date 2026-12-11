# Audio path findings (QEMU 11.1 TCG on Windows, QNX 8.0, virtio-snd, io-snd)

Chronological engineering notes from bringing the hearing-aid chain up on QNX 8.0. All numbers are from
this project's own measurements ([results/measurements.jsonl](results/measurements.jsonl)). Under QEMU TCG the host sets the timing, so the numbers
describe this setup only, not QNX on hardware.

## Working configuration

- io-snd with the virtio driver, **software mixer off** (`snd-start.sh`, default
  `nomix`; `disable_sw_mixer=1`).
- openMHA `fragsize = 768` (16 ms at 48 kHz). That matches the io-snd period.
- MHAIOalsa audio thread at SCHED_FIFO 50 (`io.priority = 50`); driver threads
  at the io-snd data and IRQ priorities (25 and 50, qnx-virtio-snd 27e181a).

(That was the configuration of the first measurements below. The chain now runs io-snd's threads at 60
and 56, `hearing-guard` at 53 with the device, and openMHA at 50 as uid 1500 with `MHAIOqnxmsg`; see
the last sections and the [architecture](architecture.md).)

60 s windows, 2026-12-08, mixer off:

| case | blocks processed / expected | lost | restarts |
|---|---|---|---|
| idle, FIFO 50 | 3756 / 3759 | ~60 ms | 1 |
| 2 CPU hogs at prio 20, FIFO 50 | 4006 / 4015 | ~150 ms | 2 |
| 2 CPU hogs at prio 20, default prio | 274 / 4018 | ~60 s | 1 |

"lost" = (window x 48000 / 768 - processed) x 16 ms. The window includes the
time spent reading counters over TCP, so a few blocks of the loss are
measurement error.

## Block size

20 s windows. Expected 2000 blocks at 480 frames, 1250 blocks at 768:

| io-snd | openMHA | blocks | restarts |
|---|---|---|---|
| mixer 16 ms | 480, 2 periods | 1422 | 142 |
| mixer 16 ms | 480, 3 periods | 1485 | 129 |
| mixer 16 ms | 480, 4 periods | 1437 | 114 (32 capture EIO) |
| mixer 16 ms | 768 | 1250 | 7 |
| mixer 10 ms | 480 | 964 | 270 |
| no mixer | 480 | 1388 | 109 |
| no mixer | 768 | 1269 | 0 |

Deeper prefill does not fix 480. Ten-millisecond periods are too tight for
emulated audio under TCG; 16 ms works.

## Hung audio thread, fixed in MHAIOalsa (openMHA 8e18827)

Before: after repeated playback underruns, openMHA's audio thread stayed
REPLY-blocked on io-snd for good (processed_blocks stuck at 18, then at 84).

After: PCMs are non-blocking and every wait for the device is bounded to 1 s
per fragment (`wait_ready`). Capture is started explicitly after each restart.
The same setup now keeps processing (3434 blocks in 40 s instead of hanging).

## io-snd abort with the software mixer (seen once, not reproduced)

Core dump written by QNX `dumper` to `/data/var/dumper/`. Backtrace with `ntox86_64-gdb`:

- One thread is in the swmix mixer path. It handles a client xrun
  (pcm.c:1115 -> 1004/1012), triggers `ADO_PCM_TRIGGER_STOP_DRAIN` on that
  client subchannel, and waits on a condvar in swmix.c:5715.
- A resource-manager thread serves the client's request (pcm_core.c:6279 ->
  6172 -> swmix.c:2861). It aborts in io-snd's mutex check
  (ado_thread.h:125, called from pcm.c:978) on the same subchannel. io-snd
  exits with SIGABRT.

This happened with the old blocking MHAIOalsa, frequent underruns (mixer
16 ms, fragsize 480), and openMHA being killed. A 3-minute retry with the new
plugin did not reproduce it: 1281 restarts, mha killed, io-snd survived.
Running without the mixer avoids that path anyway.

## Live hearing-aid chain (hearing-live.cfg), 2026-12-08

Laptop microphone -> QEMU dsound -> virtio-snd capture -> io-snd -> openMHA -> io-snd -> virtio-snd
playback -> laptop speakers.

Chain: `transducers` (input/output calibration; output soft clip from 0.1, hard ceiling 0.2 full
scale = -14 dBFS) around `mhachain` [rmslevel:in, wavrec:rec_in, overlapadd(fftfilterbank 2 bands
split at 2 kHz, dc, combinechannels), gain:volume, rmslevel:out, wavrec:rec_out]. The dc gain table
comes from openMHA example 01 with milder values: [[15 10 0];[25 15 5]] dB at 0/40/80 dB input.

Recorded on QNX with real room sound (8 s, 1 s windows; rec_out is taken before the ceiling):

| input dBFS | output dBFS | gain dB |
|---|---|---|
| -30.9 | -32.9 | -1.9 |
| -42.0 | -42.7 | -0.7 |
| -55.0 | -50.8 | +4.2 |
| -75.5 | -65.7 | +9.8 |
| -80.5 | -69.2 | +11.3 |

Soft sounds get about 11-13 dB more gain than loud ones: compression working on live input.
Gain values were changed live over the control port while audio ran.

With dsound (real Windows audio), restarts depend on host audio timing. A run with
`timer-period=5000` had 0 restarts in one 60 s window, then 20 restarts in the next 120 s
(7450 of ~7500 blocks, ~0.7% lost).

dsound settings compared, 120 s each, same chain: default 7424 blocks / 21 restarts; timer-period=5000
7450 / 20; timer-period=5000 plus 80 ms in/out buffers 7340 / 24 (~7500 expected). No setting helps:
host audio timing. Default kept.

## Output ceiling, measured after the clipping stage (2026-12-09)

hearing-file.cfg = the same chain with MHAIOFile. Input `levels-in.wav`: 2 s steps at -60, -40, -20, -6
and 0 dB RMS (peak 0.99). Last 1.5 s of each step:

| input dBFS | output dBFS | gain dB | output peak |
|---|---|---|---|
| -60.0 | -58.5 | +1.5 | 0.0023 |
| -40.0 | -43.5 | -3.5 | 0.0132 |
| -20.0 | -28.5 | -8.5 | 0.0744 |
| -6.0 | -18.7 | -12.7 | 0.2000 |
| -1.9 | -17.6 | -15.7 | 0.2000 |

Output never exceeds 0.2 (the hard limit), and the same result was reproduced on the rebuilt image.
(These peaks are from the configuration of that day. The current chain's figures, 0.0176 and 0.0992 at
-40 and -20 dB, are in [results/file-tests.md](results/file-tests.md).)

## Startup and recovery under QNX SLM (2026-12-09)

`hearing-up.sh` starts `slm -R 10/min slm-hearing.xml`: io-snd -> openMHA (session dependency) ->
mha-resmgr. io-snd always daemonizes, so `io-snd-run.sh` keeps a foreground process for SLM and exits
when /dev/snd/pcmC0D1c disappears. openMHA's control port listens on 127.0.0.1, so settings arrive only
through /dev/mha. SLM's default restart limit (2/min) gave up during repeated kill tests; 10/min used.

`test-hearing.sh` (first version): 27/27 pass. It checks the rules (volume cap, compression-gain range,
locked ceiling, mixed write refused as a whole, ?read and ?save refused, structure locked, quit refused)
and recovery. It had 70 checks when this was written, and has 132 now (138 under the security policy); see "Rule bypasses found and closed" below.

`recovery-time.sh` (first version). Audio flow is read from the virtio driver's playback byte counter,
not via /dev/mha. 1 s resolution; 5 rounds over two runs:
- kill -9 mha-resmgr: audio does not stop
- kill -9 openMHA: audio back after 4-5 s
- SIGABRT io-snd: audio back after 7-10 s

These were the figures before tuning. "Recovery profiled and cut" below brings them to 2.1-2.5 s and
2.8-3.7 s.

## Image with the chain built in

[`scripts/50-image.sh`](../scripts/50-image.sh) builds the QEMU image with mkqnximage snippets. `data_files.custom` puts
the tars and scripts in /data, and `post_start.custom` runs /data/hearing-up.sh at boot. After a fresh
build and boot, /dev/mha is up with no manual step, and 27/27 tests pass.

Notes: copy disk-qemu only after mkqnximage exits. An early copy gave a 622 MB disk and "Can't mount
/data". QEMU 11.1 crashed once on Windows during boot (APPCRASH, KERNELBASE c0000005) and the next boot
was fine.

## From-scratch build (2026-12-09)

`scripts/build-all.sh` was run in an empty work directory until it passed end to end. Five attempts
failed first, and each failure was fixed in the scripts or as an openMHA patch:
- `objdump | grep -m1` died of SIGPIPE under `pipefail`;
- googletest's release-asset URL returned 404, so the tag archive is used, with a new SHA-256;
- `testalsadevice.c` needed `-D_QNX_SOURCE` (openMHA patch 0006; an incremental build had hidden it);
- the error grep matched `-Werror` on every command line and hid the real error;
- `make -j22` ran the 4 GB WSL VM out of memory. It now uses `JOBS=4`, and a full build takes about
  9 minutes (6.5 minutes in the latest clean build).

The unit-test directories are now found by searching for `*_unit_tests.cpp` instead of being listed
by hand. The two directories skipped are recorded with the reason: `lsl2ac` is disabled upstream and
`rohBeam` is not built for QNX.

## Rule bypasses found and closed (2026-12-09)

The first `/dev/mha` compared text prefixes. Reading openMHA's parser (`mha_parser.cpp`) showed it
rewrites a line before acting on it:
- it applies `$[name]` substitutions (defined with `?addsubst`) and `${VAR}` environment expansion;
- it trims white space around `.`, `=` and `?`.

On the running chain:

```
echo "mha?addsubst:C calib_out" > /dev/mha                  # accepted (a query)
echo 'mha.$[C].softclip.hardlimit=0.9' > /dev/mha            # accepted: no denied prefix matches
echo "mha.calib_out.softclip.hardlimit?val" > /dev/mha      # 0.899999976: the ceiling moved
```

The output ceiling was set back to 0.2 at once. Separately, openMHA's TCP port answered any local
process, so `/dev/mha` could be skipped altogether.

Fixes:
- `policy.c` puts each line into the canonical form openMHA will parse and checks that form;
- the manager sends the canonical form, not the text it was given;
- `$`, control characters and every query that is not read-only are refused;
- anything without a limit rule or allow prefix is read-only by default (`-a`);
- openMHA patch 0007 adds a control token, and `hearing-up.sh` makes a root-only token at each start.

A property test checks the policy against a separate model of openMHA's parser. Its first run found
another gap: `cmd= quit` passed the deny rule `cmd=quit`, because openMHA trims the value too. The
value is now trimmed in the canonical form. `test-hearing.sh` runs each of these attacks against the
live chain, including a direct TCP connection made as `qnxuser`.

## Recovery profiled and cut (2026-12-09)

`recovery-time.sh` now records when each stage happens after a kill: the process is back, openMHA is
back, audio is flowing (from the driver's byte counter), and `/dev/mha` is back. One poll takes about
0.3 s under QEMU.

Before (3 rounds; seconds until audio, then until `/dev/mha`):

```
kill -9 openMHA:  audio 2.2 / 3.4 / 4.2      /dev/mha 5.1 / 6.1 / 7.3
SIGABRT io-snd:   audio 5.1 / 7.0 / 9.1      /dev/mha 8.2 / 9.5 / 11.5
```

Every restart in a round took about 1 s longer than the one before: SLM's `backoff` grows with each
restart. The 3 s gap before `/dev/mha` came back was the fixed `waitfor delay` on openMHA. Worse, in
that window openMHA played at the configuration's default volume (-10 dB) rather than the listener's
setting, until the manager replayed it.

Changes:
- `backoff="0"`, with `-R 10/min` still in place for crash loops;
- no fixed delay: mha-resmgr waits for openMHA's port in 0.1 s steps;
- `openmha-run.sh` loads the kept settings before `cmd=start`. They pass the same rules first:
  `mha-resmgr -C`, with the rules in one file, `mha-rules.args`;
- `io-snd-run.sh` polls every 0.2 s instead of every 1 s.

After (first run; the 5-round run on the clean image gave 2.1-2.5 s and 2.8-3.7 s):

```
kill -9 openMHA:  audio 2.1 / 2.1 / 2.2      /dev/mha 2.1 / 2.1 / 2.2
SIGABRT io-snd:   audio 3.8 / 2.9 / 3.2      /dev/mha 3.8 / 2.9 / 3.2
```

These were still seconds of silence. "No silence at all" below replaces them.

A new check in `test-hearing.sh` asks the restarted openMHA directly, as soon as it answers, and
requires the listener's volume.

## Delay and speed at four block sizes (2026-12-09)

`file-tests.sh` runs the hearing chain with file I/O at fragsize 768, 256, 96 and 48. For each size it
uses a level-step input and an impulse probe, and times the run. `levels_report.py` turns the
recordings into tables.

Processing delay, from the impulse peak, was 21.3, 10.7, 5.3 and 2.7 ms, identical in every run.

Speed on the VM (with the live chain running alongside) varied between runs:

| run | 768 | 256 | 96 | 48 |
|---|---|---|---|---|
| first | 3.0x | 1.8x | 1.1x | 0.6x |
| on the first clean image | 3.3x | 2.9x | 1.6x | 1.1x |
| final | 2.6x | 1.4x | 1.5x | 0.9x |

Under TCG, 1 ms blocks sit at the edge of real time. The output peak stays at or below 0.2 at every
block size.

## No silence at all: hearing-guard (2026-12-09)

The recovery work above shortened the silence after a crash to 2-4 s, but a crash of openMHA still
meant silence, because openMHA held the sound device. A judge's review asked what it would take for a
crash to cost the listener milliseconds instead. The answer was to take the device away from openMHA.

`hearing-guard` now owns the device. openMHA's new IO library, `MHAIOqnxmsg` (openMHA patch 0008),
exchanges one block per period with it over QNX message passing. The guard plays openMHA's block if it
arrives within 14 ms of the input, otherwise the input itself, and it limits every block to 0.2. A
watchdog kills an openMHA that holds a block for 500 ms. Design notes are in the
[architecture](architecture.md#hearing-guard).

Found along the way:
- **QNX message passing raises or lowers the server's priority to the client's** unless the channel
  has `_NTO_CHF_FIXED_PRIORITY`. `name_attach()` creates its own channel and has no flag for that, so
  the guard creates the channel itself and hands it to `dispatch_create_channel()` before
  `name_attach()`.
- **A plain SLM `<SLM:depend>` restarts the dependent component too**, not only `state="session"`.
  With openMHA depending on the guard, a guard restart restarted openMHA (and its settings). openMHA
  now has no dependency: its IO library reconnects by name.
- **The first load test failed for a reason outside openMHA.** Two CPU hogs at priority 51, above
  openMHA (50) but below the guard (52), stopped all sound for 10 s: io-snd's driver threads ran at
  25 and 50, so the hogs starved them, and the guard's device read timed out. The sound path now runs
  above everything: io-snd interrupt 60, data 56 (`[global]` in its configuration; driver patch 0002
  honours these), guard 53. io-snd refuses a data priority one or two below the interrupt priority
  (55/54 fails; 55/51, 60/54 and 60/56 work).
- **Missed deadlines in steady state.** At a 12 ms deadline, about 1 block in 2000-4000 came late under
  QEMU and was played from the fallback; most were in the first seconds after openMHA connected. 14 ms
  leaves 2 ms for the write, with two periods already queued in the device. On the clean-build image at the
  time, about 1 block in 1000-4000 was late at 14 ms. (Superseded: the latest 60 s steady-state run
  had 24 late answers in 3779 blocks; see the README.)
- **How much of the deadline openMHA uses.** A kernel trace (`tracelogger`, then `traceprinter` on the
  host; `host/trace-blocks.sh`) times each block from openMHA's thread-state events: from leaving the
  REPLY-blocked state (the guard's reply is the input) to entering it again (its `MsgSend` of the
  output). Three 10 s traces: median 4.1-4.3 ms, 99th percentile 7.4-8.6 ms, of the 14 ms deadline. (Superseded:
  the latest traces, in `docs/results/trace-blocks-qnx.txt`, give median 4.6-5.3 ms and 99th percentile
  9.6-10.4 ms.)
  One block of 1858 took 98 ms, and the guard played one block of fallback for it. The trace also
  showed that tracing itself costs the device a few restarts while `tracelogger` writes its buffers, so
  these traces are kept short and away from the other measurements.

Measured on the image of a clean build from a fresh clone, 5 rounds of each fault and 3 of each load
(raw output in `results/`; the method: the driver's byte counter against 48 kHz x 2 ch x 16 bit of wall
time, over a window around the fault; with no fault it reads 33-93 ms over 6 s):

```
fault                         missing audio    unprocessed (fallback)   openMHA output back
kill -9 openMHA               0-90 ms          0.9-1.3 s                0.6-1.5 s
SIGSTOP openMHA (hang)        -7-143 ms        1.3-1.7 s (500 ms watchdog included)
kill -9 hearing-guard         174-264 ms       0                        0.1-0.2 s (same openMHA)
SIGABRT io-snd                silent 1.1-1.4 s 0                        0.7-0.9 s (same openMHA)
2 hogs at priority 20, 10 s   76-149 ms        0-32 ms
2 hogs at priority 51, 10 s   53-224 ms        10.7-11.1 s (openMHA cannot run)
```

The one SIGSTOP round at 143 ms is above the no-fault readings; the other four are within them. A
first, smaller run on an incrementally built image gave the same picture (kill -9 openMHA 28-29 ms,
the guard 0.35-0.39 s).

Before the guard, the first two rows were 2.1-2.5 s of silence, and the io-snd row 2.8-3.7 s.

Also new: a `/dev/mha` write that openMHA rejects part-way is now rolled back (the manager reads each
value before setting it), so a write is applied whole or not at all.

## Missed deadlines follow the host, not the guest (2026-12-09)

After the guard gained its watchdog, writer thread and test signals, its steady-state fallback rate on
the same VM went from about 1 block in 1000 to 2-4 in 100. Every one of them was played (the
silent-block count stayed 0), but the cause had to be found:

| test | blocks played from the fallback |
|---|---|
| new guard, status and log in `/tmp` (on the emulated disk) | 2.0 % |
| new guard, status and log in `/dev/shmem` | 1.6 % |
| previous guard against new guard, alternating 30 s each, twice | 3.4 and 1.9 % against 3.8 and 7.7 % |
| fresh boot, QEMU at Normal priority on Windows | 3.9 % |
| same boot, QEMU at High priority | 2.5 % |
| same boot, QEMU limited to the performance cores | 8.6 % |

The spread between runs of the same binary was larger than any difference between binaries. A kernel
trace (`tracelogger`) over 5 s answered it: the guest was about half idle (openMHA's audio thread 29 %
of one CPU, io-snd's threads about 20 %, the guard 9 %), and in the blocks the guard missed, openMHA's
thread had run for 14 ms on one CPU without a single context switch, three times its median. In those
blocks the guest's virtual CPU itself was slow. Under TCG each virtual CPU is a host thread. While
other desktop programs took 1.5-2 host cores, Windows ran those threads late. `run-qemu.ps1` now raises
QEMU to High priority. The guard still asks io-snd for the queue lengths only every 8th block, and
after the input has gone to openMHA, so the question is never between the microphone and openMHA.

On real hardware there is no virtual CPU to lose; under QEMU, the measurements that depend on timing
(steady state, load and recovery) are taken with as little other work on the host as possible.


## Three services, three users (2026-12-09)

The guard, openMHA and `mha-resmgr` ran as root. A probe on the target (start as root, keep chosen
`procmgr_ability()` abilities, become uid 1501, try each thing the guard does) gave the list of what the
guard needs from root:

| as uid 1501 | with no abilities | with XPROCESS_QUERY and SIGNAL |
|---|---|---|
| SCHED_FIFO 53, `ChannelCreate`, `name_attach`, open the PCM devices | allowed | allowed |
| open `/proc/<openMHA>/ctl` (the watchdog's thread state) | refused | allowed |
| `kill()` openMHA (uid 1500) | refused | allowed |

`PROCMGR_AID_SIGNAL` takes a subrange of signal numbers. With SIGKILL..SIGKILL, SIGTERM and SIGSTOP to
openMHA are refused and SIGKILL is sent; with `PROCMGR_AID_SETUID` denied and locked, `setuid(0)` is
refused. The guard now keeps exactly those, locked, and runs as 1501 (`-U`). `mha-resmgr` needs root only
to register `/dev/mha`; it then runs as 1502 with nothing kept, and its kept-settings file moved to a
directory that user owns (a non-root process cannot rename files in `/data`). `test-hearing.sh` checks
the three users and that openMHA's user cannot stop the guard.

## A security policy for the whole image (2026-12-09)

Users left SLM and io-snd as root, and root can do anything. QNX security policies (`secpol`) give
every process a type and refuse whatever its type is not given, even to uid 0. The steps, and what each
one turned up:

1. **Record.** `mkqnximage --secpol=develop` starts `secpolgenerate`. On the first boot SLM could not
   register `/dev/slm` ("no rule"): in develop mode a path attach still needs a rule unless the config
   says `option unrestricted`. With that set, SLM then refused every component: "No secpol type
   specified". With a policy present, SLM requires a type per component. `<SLM:type>` gives one, and
   SLM ignores it on an image without a policy, so the same XML serves both.
2. **Exercise.** Every test was run under the recorder. The policy it wrote (`/dev/secpolgenerate/policy`)
   already said what was wanted:
   - `mha_t` connects to the guard, pipes and the TCP stack, and never to `io_snd_t`;
   - the guard sends only signal 9 and connects only to io-snd;
   - SLM sets only the four service types.
   Running recovery, chaos, delay and load tests as well added nothing to it.
3. **Enforce.** The first `--secpol=secure` boot brought openMHA and `mha-resmgr` up, but not io-snd:
   "Failed to map shared dma memory pool". secpolgenerate had recorded the physical addresses of io-snd's
   DMA pool from one run, with a warning that this is "hard to secure". The pool is in system RAM, at a
   different address on each boot. io-snd's `mem_phys` is now unbounded; it is a driver. A new policy
   could not be tried at run time, because `secpolpush` is refused even to root once a policy is
   loaded, which is the point.
4. **Test.** Under the policy, `procmgr_ability()` locks and uids no longer decide: types do. Two checks
   that stood in for openMHA and the guard from root's shell failed, because `user_root_t` may send
   SIGSTOP and `setuid(0)`. The stand-in for openMHA now runs as `mha_t`. The same switch to
   `hearing_guard_t` was refused by `secpolcompile`, since a type switch may only give up abilities, so
   the guard's limits are read from the loaded policy instead. New checks: each service's type, and
   `mha_t` refused the sound card and any signal to the guard even as uid 0. Result: 81 of 81.

## Hot standby: a crash of openMHA costs nothing (2026-12-09)

The guard made an openMHA crash cost 1.6-4 s of unprocessed sound instead of silence. That time is
openMHA's start-up under QEMU, and no tuning of the restart removes it. So a second openMHA runs all
the time and processes every block too; the guard plays one and has the other's output for the same
block when the first is late or gone.

- **Two clients.** The guard serves up to two connections of openMHA's user (a third is refused). It
  hands each the input block, the active one first, and plays the active one's output, else the
  standby's (which becomes the active one), else the fallback. A per-slot watchdog applies to both.
- **Same settings in both.** `mha-resmgr` takes two `-P` ports: a write is checked once, applied with
  undo to the first openMHA that answers, then sent to the other; a restarted one gets the kept settings
  first. SLM restarts a component's dependents even without `state="session"`, so `mha-resmgr` had
  to lose its dependency on openMHA, or every openMHA crash would also have restarted `/dev/mha`. It
  reconnects by itself now.
- **Proof that they agree.** The guard compares the two outputs sample by sample (tolerance 1e-4).
  At first only 42% of blocks could be compared, because the standby's answer often came after the
  played block had gone; comparing a late answer with a saved copy of the played block brought it to
  about 100%. A restarted openMHA matches the running one 64-96 ms after it connects.
- **What it cost.** Tone runs, three rounds each: `kill -9` of the played openMHA 0 ms of fallback, its
  hang 0-80 ms, `kill -9` of the standby 16-80 ms (while only one runs, its late blocks have no cover),
  both 1.8-2.6 s. A 60 s steady-state check showed 3 of 3783 blocks from the fallback, against 33 of 3779
  with one openMHA: the standby also covers ordinary late blocks.
- **A listening test.** The guard can now play a file in place of the microphone (`-t file:`) and record
  every block it sends to io-snd (`-o`). [`listen-demo.sh`](../target/listen-demo.sh) plays speech while
  killing parts of the chain; [`listen.py`](../host/listen.py) turns the record into a WAV, a spectrogram
  and an MP4 with a moving play head ([docs/listen](listen)). Getting the play head to move took an
  ffmpeg `overlay` with `eval=frame` (`drawbox` does not animate `t`), and its offset was wrong until the
  figure's 100 dpi window coordinates were scaled to the 110 dpi PNG.

## A scene classifier with no authority (2026-12-09)

`hearing-scene` picks the program from what the microphone hears (details in the
[architecture](architecture.md#scene-classifier-the-model-proposes-devmha-decides)). Design rule: it may
only ask, through `/dev/mha`, like the listener.

- **Same features on both sides.** The features are one C header. The training script does not
  reimplement them in numpy; it pipes its clips through the header compiled for the host
  (`scene-feat`), so a train/target mismatch cannot creep in. The host has 32-bit MinGW and 64-bit
  Python, so a pipe, not a DLL.
- **Silence.** The first model on the target called the VM's silent input "music" with probability
  1.00: digital silence was in no training class. Quiet now includes a muted microphone and the
  converter's noise floor. A learned component meets inputs its data never had; here that is harmless,
  because the worst it can do is choose another permitted program.
- **A race it exposed.** With a second client on `/dev/mha`, `hearing` printed a compression table as the
  output ceiling: it wrote its query on one open and read the reply with `cat` on another, and a new
  open shows the manager's last reply to anyone, which was hearing-scene's. Query and reply now share
  one open (`3<>/dev/mha`) in `hearing` and the tests.
- **On the target**: a minute through five places, every place got its program 4.2-7.9 s after it
  began, no wrong change; a 40 dB table proposed by the classifier was refused with `EPERM`
  ([docs/scene](scene)).

## Root, /tmp and symbolic links (2026-12-09)

Reading the start-up scripts again for the shared-memory work turned up three ways a local user could
reach root's hands:
- `guard-run.sh` (run as root by SLM) sourced `/tmp/guard-test.env` if it existed. `/tmp` is writable by
  every user, so any process, openMHA's included, could have put shell commands there for root to run at
  the next guard restart. Now the file is read only if it is a regular file owned by root that no one
  else may write.
- The same script chowned its files in `/tmp` to the guard's user; a symbolic link left in their place
  would have given that user any file. Now `chown -h`.
- `hearing-up.sh` wrote the control token into a directory that openMHA's user owns after boot (a link
  there would have sent root's write anywhere), and chowned `/data/var/hearing` recursively. The token
  directory is now removed and made afresh, and links in the settings directory are removed before
  `chown -Rh`.
- The guard refuses a `/hearing-input` shared-memory object that another user created first, and
  hearing-scene uses one only if the guard's user owns it.

## A chime that keeps playing through processing faults (2026-12-10)

In a car, a hearing-loss component sits in the path of the speech, and a seat-belt or door chime must
still sound whatever that component does: the README cites two recalls where car audio software lost
such chimes. So the guard plays alerts itself. A car's alert service (user 1505) sends one message,
`GUARD_MSG_ALERT` with a repeat count; the guard answers at once and mixes a two-tone chime into the
next blocks after it has chosen what to play (openMHA's block, the standby's or its fallback) and before
the output ceiling. On the target the chime played whole over openMHA's output, with both openMHAs
killed (63 of its 63 blocks over the fallback) and with the played openMHA hung. Sent the moment the guard
was killed, it reached the restarted guard 0.3 s later and played whole: late, not lost. openMHA's user
and root are refused. Host tests check its length, level, clicks, the duck and that every sample stays
within the ceiling.

## Early audio: sound 5 s sooner after power-on (2026-12-10)

The image started the chain at the very end of its startup, after the network, sshd and qconn. A
timeline in seconds since the kernel started (`since-boot`, CLOCK_MONOTONIC) showed where a reboot's
10.3 s to the first block went:

| step | before | what it was |
|---|---|---|
| startup reaches `hearing-up.sh` | 4.7 s | the whole image startup, network included |
| `hearing-up.sh` set-up | 3.0 s | unpacking the sound stack and SLM again on every boot, a 1 s wait for a chain that was not running, `openssl` for the token |
| SLM to the guard's first block | 2.6 s | two openMHAs loading plugins on both CPUs at the same priority as the guard's start script held it up by 1.5 s |

Four changes:
- `early-hearing.sh`, in the IFS, is started by the IFS startup script and runs `hearing-up.sh` as soon
  as `/data` is mounted (it waits for `/dev/random`, started right after the mount), in parallel with
  the rest of the startup. The services that use TCP wait for the socket stack themselves; io-snd and
  the guard need none.
- A tar is unpacked only when it changed; the restart wait only when something is running; the token
  comes from `/dev/urandom` directly.
- openMHA waits for the guard's name before it loads, so at boot the sound path comes first. After a
  crash the guard is already there, so recovery does not change.

The security policy caught one of these. The first version made the panel's start script wait for the
socket stack with `waitfor`; on the `SECPOL=secure` image the panel's type may not do that, its shell
died, and nine panel checks failed while the normal image passed all of them. The panel now retries its
socket itself, which needs nothing its type does not already have.

In the results run's three reboots ([`boot-time-qnx.txt`](results/boot-time-qnx.txt)) the guard's first
block (its limited fallback) plays 4.7-5.1 s after the kernel starts, and the first processed block
6.8-7.0 s (5.2-6.1 s and 7.4-7.9 s in the run before); on a first boot (openMHA unpacked) it was 7.7 s and 8.9 s, against 13.3 s. The time before the kernel (QEMU's BIOS, loading the IFS) is not counted.

## Measuring on a busy host (2026-12-10)

A results run made while a review agent and a compiler were busy on the same Windows host showed 3
fallback blocks in the 60 s steady state (0 in quiet runs), two short gaps in the listening test away
from any fault, and load-test rounds 0.55 s off in either direction. Under TCG the guest's CPUs are host
threads, so the numbers in `docs/results` come from runs with nothing else running on the host. A bash
script is also read as it runs: editing `collect-results.sh` during a run broke it at the line the edit
shifted, so a run now uses a copy.

## The measurement was slowing the recovery it timed (2026-12-10)

The narrated demo (`target/demo.sh`) measures a guard kill the simplest way: read the sound driver's
byte counter, kill the guard, sleep 3 s, read it again. It reported about 0.22 s of lost sound, where the
fault table said 0.53-0.84 s. The table's figure comes from `recovery-time.sh`, which watches every
recovery with a loop that runs `pidin`, `sed` and `awk` every 100 ms. On QEMU the guest's two CPUs are
emulated, a process spawn costs tens of milliseconds, and the loop competes with SLM restarting the guard.
`target/guard-gap.sh` now measures the guard kill with nothing watching: 0.18-0.34 s over 10 runs on
that image. The table shows both figures, each labelled.

A timeline of one restart in CLOCK_MONOTONIC (the kill, the start script's stamp, the guard's first
block) showed 150-220 ms from the kill to the end of `guard-run.sh` and 130-210 ms from there to the
first block. The script started up to six processes before the guard (one `chown` per file, then the
boot-log stamp); it now starts one `chown` for all of them and stamps in the background. A quick rerun
on the old image showed no clear change, but the next full results run, on an image with the change
(and the umask fix below), measured 0.15-0.27 s unwatched and 0.30-0.49 s polled, against 0.18-0.34 s
and 0.53-0.84 s before ([`guard-gap-qnx.txt`](results/guard-gap-qnx.txt)). The same run's io-snd
restart (which restarts the guard too) fell from 2.1-3.4 s to 1.6-2.3 s, and the first sound after
boot from 5.2-6.1 s to 4.7-5.1 s. One run each, on QEMU: a direction, not a measured cause.

## Files any user could rewrite (2026-12-10)

Looking at `/tmp` while checking the guard's restart showed `-rw-rw-rw-` on most of the chain's files.
The IFS startup runs with umask 0, and early audio now starts the chain from there, so SLM and every
component inherited it. The two that mattered:
- `/tmp/hearing-kept.cfg`: the listener's settings that `openmha-run.sh` (root) checks against
  `/dev/mha`'s rules and a restarting openMHA then loads, about a second later. The other openMHA runs as
  the same user and could have rewritten the file in that second, handing its peer gains the rules
  refuse; and root's write into `/tmp` could have followed a link left in its place. The checked settings
  now go to `/data/var/run/hearing-kept/`, made afresh by `hearing-up.sh`, root's, mode 755.
- The guard's and the classifier's status files, which the panel and the tests believe.

`early-hearing.sh` and `hearing-up.sh` set umask 022, and the guard, hearing-scene and mha-resmgr set it
themselves as well; the guard opens its status file with `O_NOFOLLOW`. `test-hearing.sh` checks the mode
of seven files and that openMHA's user can read its kept settings but can neither change them nor add a
file beside them.

## 64-bit ARM: built, then run (2026-12-10)

`ARCH=aarch64le` was always meant to work (env.sh picks the triple and the build directory), but had
never been tried. The first build failed at the link of `libopenmha.so`: "file in wrong format". FFTW 2,
bundled in openMHA's `external_libs`, builds inside its own source directory, so the x86_64 objects left
there were archived into the ARM library. `30-openmha.sh` now cleans that directory before building
FFTW for an architecture that does not have it yet. After that, openMHA (109 plugins), its 14 unit-test
runners, the chain's programs and the virtio sound driver all built as aarch64 ELF
([record](results/build-aarch64le.txt)), with no source change.

Running them needed an aarch64 image. `mkqnximage --arch=aarch64le` stopped at `startup-qemu-virt`, the
startup program of QEMU's `virt` board, a separate SDP package (`com.qnx.qnx800.target.qemuvirt`). With
it installed, the image booted on `virt` with a Cortex-A76 (the Raspberry Pi 5's core): openMHA A and B,
mha-resmgr, hearing-scene and the panel all came up under their own users. The sound card did not.
io-snd logged "Failed to mount sndrv DLLs" and SLM restarted it every 10 s. QNX has no PCI support for
`virt` (no `pci_hw` module for it in the SDP), and the driver only looked for its device on PCI. QEMU's
`virt` board puts virtio devices in memory-mapped slots instead, and QNX's own block driver was already
using one (`devb-virtio ... smem=0xa003e00,irq=79`). libvirtio has `viod_find_mmio` beside
`viod_find_pci`, so driver patch 0003 searches the slots named by `VSND_MMIO` when PCI has no sound
device, and the image sets `0x0a000000:48:32` on aarch64. QEMU needs `virtio-sound-device` and modern
virtio-mmio (`force-legacy=false`; the driver asks for virtio 1.0, and the disk, network and random
drivers work with it too). After that, the guard started, both openMHAs connected, and they matched
sample for sample.

On ARM, all 132 on-target checks passed at once. openMHA's unit tests did not: 232 of 233, with
`overlapadd_testing.scaling_noise_signal` 0.0010376 and 0.0010986 away from 600 for seeds 17 and 78,
against a tolerance of 0.001. The test sums 600 float squares, and GCC fuses multiply and add by default
on aarch64. A copy of the test's arithmetic, built both ways and run on the ARM target, gave the same
seeds and values with fused multiply-add, and at most 0.0006 with `-ffp-contract=off`. openMHA patch 0010
widens that tolerance to 0.002; with it, all 233 pass on ARM. The test had only ever run on x86. It is
offered upstream as [openMHA #77](https://github.com/HoerTech-gGmbH/openMHA/pull/77), and the driver change as
[qnx-virtio-snd #3](https://github.com/Midknight56/qnx-virtio-snd/pull/3). Writing that PR's host test
found that `VSND_MMIO=0x0a000000:` (no interrupt) was taken as interrupt 0; each number now needs digits.

ARM here is emulated (QEMU TCG on a PC), so its timings say nothing about ARM hardware; the measurements
in the README are all from x86_64.

## A security-policy step for the codelab (2026-12-10)

The codelab now ends with recording, reading and enforcing a policy for its own `guard` and `proc`, run
end to end on a fresh codelab image before it was written down. The first enforced run showed what the
step must teach: `proc`'s type was refused the sound card, but `kill -9` of the guard from `lab_proc_t`
succeeded. Both ran as root, and a signal between two processes of the same user needs no ability, so a
type alone does not stop it. Recorded again with `proc` as uid 1000, the enforced policy refused all four
attempts (the sound card, signalling the guard, the guard signalling `proc`, and root pushing a new
policy) while the two kept running. The hearing chain had this right from the start, with a user per
service; the codelab now says why.

## The recalls, tried against the chime (2026-12-10)

NHTSA's recall records show required warning sounds (seat-belt chimes, pedestrian warnings) lost in car
audio software in a handful of ways: the sound's software stopped, another sound played over it, a reset
muted it, it was too quiet, the amplifier's software was missing. `recall-modes.sh` tries each of those
against the guard's chime on the target, and `chime_check.py` checks every chime again from the record of
what the guard played, by rebuilding the chime sample for sample and fitting it.

That found two flaws in the guard. First, the duck under the chime was a fixed 12 dB. On this chain it
happened to leave the rest under the chime, but by as little as 0.4 dB right after a guard restart, and
a block near full scale (openMHA may send one) would have buried it: on the host, 7.1 dB over. The duck
now goes as deep as each block needs for the rest to be 10 dB under the notes. Second, in one hang round
the device rejected a block with the chime in it, and 16 ms of the chime never played. The audio check
showed it (the fit fell to -26.8 dB); the guard's counters, which counted blocks mixed rather than
played, did not. The guard now puts the chime back when a write fails, and counts only blocks played.

The first version of `chime_check.py` fitted whole-block sines and reported blocks where a note starts
or stops part-way through as clearances of -5 dB; those were the fit, not the sound, and rebuilding the
chime exactly removed them. An attempt to force the underrun with two hogs above the guard did not
always force one: once io-snd took a 0.31 s stall without rejecting anything (the chime paused and went
on), once it rejected one block and the guard replayed it. Both runs are in
[`recall-modes-qnx.txt`](results/recall-modes-qnx.txt).

## The system log, process accounting and a hearing-test starting point (2026-12-10)

The guard and `/dev/mha` now write to the QNX system log (`slog2`), each line at a severity: the guard's
refusals, fallbacks and device restarts, and every change `/dev/mha` applies or refuses with the pid and
user that asked. The secure policy had to allow both types to connect to the logger (`slogger_t`), and
`test-hearing.sh` now checks that the
guard connects to io-snd and the logger and to nothing else. Two small mistakes came out of reading the
log: a refusal printed "refused: refused:", and the guard's log writer read a line's text after giving its
slot back, so a fast writer could have overwritten it; it now copies the text first.

The guard also reports CPU use per process from `DCMD_PROC_INFO`. On QEMU each openMHA took about a
quarter of one CPU, so the standby doubles the cost of the processing; that is the price of a fallback
that is already running.

The Listener tab takes an audiogram and turns it into a starting table with the half-gain rule
(`panel/fit.h`, with host tests in CI). `host/observe.sh` checks the log, the accounting and the starting
table on a running target, on both images. It writes through the panel's own API, because under the
secure policy a root shell running as the panel's user is refused `/dev/mha`, as it should be. Those
checks call the API and never load the page, so they missed an extra `)` that stopped the page's whole
script; a browser found it, and CI now parses the page's script.

## Any supplier's processing behind the guard (2026-12-10)

QNX Sound's pitch is that processing suppliers bring their own C code, so the guard is only worth much if
it protects code other than openMHA. `guard/guard_client.h` puts the two messages in two calls, and
`speech-lift` (a consonant-range lift, nothing from openMHA) is built on it alone. `target/any-processor.sh`
pauses SLM, takes both openMHAs away and runs two copies of it as openMHA's user; the guard served them as
active and standby without any change, covered a kill of the active copy with the standby (no fallback
block), then the second kill with the microphone, and took openMHA back when SLM resumed. The first version
of the test asked for 100 fallback blocks in 2 s and one run in three gave 99 under QEMU's timing; the
check now asks for at least 1 s of fallback and, the real point, no silent block. 25 of 25 checks in 5 runs.

The panel's hearing-test grid wrapped "Right ear" on a phone; the label column now sizes to its text.

## The playback queue is the card's (2026-12-10)

Of the 82 ms, 47.9 ms is io-snd's playback queue: three 16 ms periods in front of each block the guard
writes. The guard queues two periods of silence when it starts playback, so one period less looked like
16 ms saved. Measured with `delay-test.sh 60` (which now takes extra guard flags and reports device
restarts, fallback, late and silent blocks), alternating, two rounds each, with a temporary `-q` option:

| guard prefill | playback queue | end to end | device restarts in 60 s | silent blocks |
|---|---|---|---|---|
| 2 periods (as shipped) | 47.7, 47.8 ms | 85.8, 90.1 ms | 2, 4 | 0, 0 |
| 1 period | 47.0, 47.1 ms | 81.7, 89.9 ms | 9, 15 | 0, 0 |

The queue did not shrink: io-snd and the virtio driver keep their own three periods whatever the guard
primes, and io-snd's software mixer is already off (`disable_sw_mixer=1`). With less in front, the card ran
dry more often. The option was removed. Under QEMU the delay is set by the emulated card's 16 ms periods and
its queue; the parts that would shrink on hardware are the ones the README's projection already counts.

## A newcomer's run of the codelab (2026-12-10)

An agent with no knowledge of the project followed the codelab from a fresh clone, in new directories, as
written: about 45 minutes. Every on-target result matched the text (187 of 187 tone blocks, 623 loopback
blocks, 308 against 1870 under load, SLM's restarts, the guard's fallback with no silent block, and all
four refusals under the enforced policy). What stopped it was all on the Windows path, the one the codelab
was tested on: Windows' OpenSSH 9.5 fails against QEMU's user networking ("Corrupted MAC on input"), scp
from Windows over `\\wsl$` drops the execute bit, WSL cannot reach Windows' 127.0.0.1, and `run-qemu.ps1`
gave QEMU a `Microsoft.PowerShell.Core\FileSystem::\\wsl$\...` path with `-InPlace`, so QEMU exited at once
while the script printed a pid, and an old `console.log` looked like a boot. The launcher now passes the
plain path, clears the old log, checks that QEMU is still running and gives the caller its directory back;
`snd-start.sh` restores the execute bits; the codelab sends every ssh and scp through Git Bash, says how
`run-qemu.ps1` differs from `run-qemu.sh` (`-Audio none` is no sound card at all), that `shutdown` reboots
rather than stops the VM, and adds four troubleshooting rows.
