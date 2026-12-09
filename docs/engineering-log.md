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

## Startup and recovery under QNX SLM (2026-12-09)

`hearing-up.sh` starts `slm -R 10/min slm-hearing.xml`: io-snd -> openMHA (session dependency) ->
mha-resmgr. io-snd always daemonizes, so `io-snd-run.sh` keeps a foreground process for SLM and exits
when /dev/snd/pcmC0D1c disappears. openMHA's control port listens on 127.0.0.1, so settings arrive only
through /dev/mha. SLM's default restart limit (2/min) gave up during repeated kill tests; 10/min used.

`test-hearing.sh`: 27/27 pass. It checks the rules (volume cap, compression-gain range, locked ceiling,
mixed write refused as a whole, ?read and ?save refused, structure locked, quit refused) and recovery.

`recovery-time.sh`. Audio flow is read from the virtio driver's playback byte counter, not via /dev/mha.
1 s resolution; 5 rounds over two runs:
- kill -9 mha-resmgr: audio does not stop
- kill -9 openMHA: audio back after 4-5 s
- SIGABRT io-snd: audio back after 7-10 s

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
  9 minutes.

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
that window openMHA played at the configuration's default volume (-10 dB) rather than the wearer's
setting, until the manager replayed it.

Changes:
- `backoff="0"`, with `-R 10/min` still in place for crash loops;
- no fixed delay: mha-resmgr waits for openMHA's port in 0.1 s steps;
- `openmha-run.sh` loads the kept settings before `cmd=start`. They pass the same rules first:
  `mha-resmgr -C`, with the rules in one file, `mha-rules.args`;
- `io-snd-run.sh` polls every 0.2 s instead of every 1 s.

After:

```
kill -9 openMHA:  audio 2.1 / 2.1 / 2.2      /dev/mha 2.1 / 2.1 / 2.2
SIGABRT io-snd:   audio 3.8 / 2.9 / 3.2      /dev/mha 3.8 / 2.9 / 3.2
```

A new check in `test-hearing.sh` asks the restarted openMHA directly, as soon as it answers, and
requires the wearer's volume.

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
