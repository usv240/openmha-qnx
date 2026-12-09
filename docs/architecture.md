# Architecture

## Processes

| Process | Started by | Priority | Role |
|---|---|---|---|
| `slm` | `post_startup.sh` → `/data/hearing-up.sh` | 30 (SLM default) | Starts the three components below in dependency order, restarts any that dies |
| `io-snd` + virtio driver | SLM (via `io-snd-run.sh`) | data threads 25, interrupt thread 50 | QNX sound service; virtio-sound device |
| `mha` (openMHA) | SLM (via `openmha-run.sh`) | audio thread SCHED_FIFO 50, control 10 | Signal processing; control port on 127.0.0.1:33337, token required |
| `mha-resmgr` | SLM | 10 | Registers `/dev/mha`; checks every line against the rules, forwards allowed lines to openMHA; keeps the wearer's settings |

SLM dependencies ([`target/slm-hearing.xml`](../target/slm-hearing.xml)):

```
io-snd ──(session)──► openmha ──(session)──► mha-resmgr
```

`session` means: when the component depended on is restarted, the dependent one is stopped and restarted
with it.
- io-snd → openMHA: openMHA's PCM handles died with the old io-snd.
- openMHA → mha-resmgr: a new openMHA starts from `hearing-live.cfg`; the manager restarts with it and
  replays the wearer's kept settings (below) before `/dev/mha` reappears.

## Audio path

```
virtio-snd capture ─► io-snd (no software mixer) ─► libasound ─► MHAIOalsa audio thread (FIFO 50)
   transducers: calib_in ─► mhachain:
       rmslevel:in ─► wavrec:rec_in ─► overlapadd [fftfilterbank (2 bands, 2 kHz) ─► dc ─► combinechannels]
       ─► gain:volume ─► rmslevel:out ─► wavrec:rec_out
   transducers: calib_out (soft clip from 0.1, hard limit 0.2)
─► libasound ─► io-snd ─► virtio-snd playback
```

48 kHz, 2 channels, 768-frame (16 ms) blocks, S16_LE at the device. `dc` is openMHA's multiband dynamic
compressor: the gain table gives more gain to soft sounds than to loud ones.

**Delay.** The processing itself (overlap-add with a 1536-sample window in a 2048-point FFT) delays the
sound by 21.3 ms at 16 ms blocks. The same chain at 1 ms blocks (96-sample window, 256-point FFT) delays
it by 2.7 ms ([measured](results/file-tests.md) with an impulse through the chain on QNX). The device path
adds at least one block on capture and one on playback. Hearing aids aim for under about 10 ms in total;
under QEMU the block size cannot go below 16 ms without dropouts, so the live chain here is a demonstration
of the processing and supervision, not of hearing-aid latency. On hardware, 1-2 ms blocks are the target.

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
3. Otherwise send the **canonical** lines, so what was checked is exactly what openMHA receives. Keep
   openMHA's replies for the next `read()` on that open.

The rules used by the image ([`slm-hearing.xml`](../target/slm-hearing.xml)):

| Rule | Effect |
|---|---|
| `-l mha.mhachain.volume.gains:-40:0` | Volume at most 0 dB |
| `-l mha.mhachain.overlapadd.mhachain.dc.gtdata:-10:30` | Compression gains within -10 … 30 dB (the `hearing` programs) |
| `-a mha.mhachain.rec_in.record`, `-a mha.mhachain.rec_out.record` | Recording can be switched on and off (not where it writes) |
| everything else | Read-only: output ceiling, calibration, processing chain, audio device and priority, record paths |
| `-x cmd=` | Cannot stop or quit openMHA |

### The control token

`/dev/mha` only helps if it is the only way in. openMHA patch 0007 adds `--token-file`. With it, openMHA
answers only connections whose first line is the token; any other connection gets
`control token required` and is closed. `hearing-up.sh` writes a new random token at every start to
`/data/var/run/hearing/control.token` (directory 0700, file 0600, owner root). `mha-resmgr -t` reads it.
A process running as any other user cannot read it, so it reaches openMHA only through `/dev/mha`, where
the rules apply. `test-hearing.sh` checks this as `qnxuser`:
- a direct TCP connection is refused;
- `/dev/mha` works within the rules.

### What it does not protect against

Root can do anything: read the token, kill processes, write to the sound device. In this demo image all
services run as root, so the boundary is between root and every other user. In a product each service
would run as its own user, with QNX `procmgr` abilities limited to what it needs. The rules guard the
settings; they do not make the output safe on their own. The output ceiling (`calib_out`) is what limits
the level, and the rules keep anyone without root from changing it.

### Tests

- **Host:** [`mha-resmgr/tests`](../mha-resmgr/tests).
  - A table of 60+ lines, including every bypass above.
  - A differential property test over millions of random lines. For every line the policy accepts, an
    independent model of openMHA's parser must resolve the original and the canonical line to the same
    variable. That variable must be allowed, and its numbers in range.
  - A libFuzzer target.

  All run in CI (`.github/workflows/ci.yml`) under AddressSanitizer and UBSan.
- **Target:** [`target/test-hearing.sh`](../target/test-hearing.sh) runs the same attacks against the live
  chain on QNX.

### Kept settings

`mha-resmgr -s /data/hearing-user.state` saves the last accepted value of every limit-rule variable (the
wearer's volume and program). It writes a temporary file, calls `fsync`, then renames it over the state
file. When the manager starts, it replays each saved line through the same rules before registering
`/dev/mha`. So:
- after any crash, the wearer gets their own settings back, not the defaults;
- an edited state file cannot carry an out-of-range value (`test-hearing.sh` checks both).

## Failure handling

| Fault | Detected by | Recovery |
|---|---|---|
| openMHA crashes | SLM (child exit) | Restart (back-off 1 s) from `hearing-live.cfg`; mha-resmgr restarts with it and replays the kept settings |
| io-snd crashes | `io-snd-run.sh` sees `/dev/snd/pcmC0D1c` disappear and exits | SLM restarts io-snd, then openMHA, then mha-resmgr (session dependencies) |
| mha-resmgr crashes | SLM | Restart; audio is unaffected |
| Device stops answering | MHAIOalsa `wait_ready` (1 s bound) | Devices restarted inside openMHA; `device_errors` and `alsa_start_counter` count it |
| Underrun or overrun | `-EPIPE` | Devices restarted; `out_xruns` and `in_xruns` count it |
| A component keeps crashing | SLM | Restarted up to 10 times a minute (`slm -R 10/min`), then left stopped |
