# Architecture

## Processes

| Process | Started by | User | Priority | Role |
|---|---|---|---|---|
| `slm` | `post_startup.sh` → `/data/hearing-up.sh` | root | 30 (SLM default) | Starts the four components below in order, restarts any that dies |
| `io-snd` + virtio driver | SLM (via `io-snd-run.sh`) | root | interrupt thread 60, data threads 56 and 55 | QNX sound service; virtio-sound device |
| `hearing-guard` | SLM (via `guard-run.sh`) | 1501, two locked abilities | SCHED_FIFO 53, writer thread 10 | Owns the sound device. Plays openMHA's output, or its own fallback; limits every block; watchdog |
| `mha` (openMHA) | SLM (via `openmha-run.sh`) | 1500 | audio thread SCHED_FIFO 50, control 10 | Signal processing; gets its audio from the guard by message passing; control port on 127.0.0.1:33337, token required |
| `mha-resmgr` | SLM | 1502 once `/dev/mha` is registered | 10 | Registers `/dev/mha`; checks every line against the rules, forwards allowed lines to openMHA; keeps the wearer's settings |

The sound path runs above everything else: io-snd and the driver (55-60), then the guard (53), then
openMHA's audio thread (50), then all other work. `hearing-up.sh` sets io-snd's priorities in its
configuration (`intr_thread_prio=60`, `data_thread_prio=56`; driver patch 0002 makes the virtio driver
honour them). A task that runs away above openMHA's priority therefore starves openMHA, but not the sound.

SLM dependencies ([`target/slm-hearing.xml`](../target/slm-hearing.xml)):

```
io-snd ──(session)──► hearing-guard          openmha ──(session)──► mha-resmgr
```

`session` means: when the component depended on is restarted, the dependent one is stopped and restarted
with it.
- io-snd → hearing-guard: the guard's PCM handles died with the old io-snd.
- openMHA → mha-resmgr: a new openMHA starts from `hearing-live.cfg`; the manager restarts with it and
  replays the wearer's kept settings (below) before `/dev/mha` reappears.

openMHA has no dependency on the guard or on io-snd. It finds the guard by name and reconnects when the
guard restarts, so a crash of the sound service or of the guard does not restart openMHA, and the
wearer's settings never leave it. (A plain SLM dependency would also restart openMHA with the guard, so
there is none.)

## Audio path

```
virtio-snd capture ─► io-snd (no software mixer) ─► libasound ─► hearing-guard (FIFO 53)
        │  input block n (MsgReply)                     ▲  output block n (MsgSendv), due by the deadline
        ▼                                               │
   openMHA, MHAIOqnxmsg audio thread (FIFO 50):
   transducers: calib_in ─► mhachain:
       rmslevel:in ─► wavrec:rec_in ─► overlapadd [fftfilterbank (2 bands, 2 kHz) ─► dc ─► combinechannels]
       ─► gain:volume ─► rmslevel:out ─► wavrec:rec_out
   transducers: calib_out (soft clip from 0.1, hard limit 0.2)

hearing-guard: openMHA's block n if it arrived in time, else the input itself (fallback);
               either way limited to 0.2 ─► libasound ─► io-snd ─► virtio-snd playback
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

[`guard/hearing-guard.c`](../guard/hearing-guard.c) is about 760 lines of C, plus the pure functions in
[`guard_dsp.h`](../guard/guard_dsp.h) and [`guard_watch.h`](../guard/guard_watch.h) that the host tests cover. It is the only process that
opens the sound device. openMHA's IO library [`MHAIOqnxmsg`](../patches/openmha) (openMHA patch 0008)
opens no device; it exchanges one block per period with the guard over QNX message passing
([`guard_msg.h`](../guard/guard_msg.h)):

```
openMHA  MsgSendv(hello)                  → guard replies with input block 0
openMHA  MsgSendv(output of block n)      → guard replies with input block n+1
```

For every block the guard:
1. reads the input block from io-snd;
2. replies to openMHA (reply-blocked since its last send) with that block;
3. waits for openMHA's output for it, with `TimerTimeout` on `MsgReceive`, until the deadline: 14 ms after
   the input arrived, of the 16 ms period;
4. plays openMHA's block if it came in time, or else the input itself at a fixed gain through a broadband compressor (`-k`, 3:1 above -20 dBFS; the **fallback**);
5. limits every sample to the ceiling (0.2 full scale; NaN becomes 0) and writes the block to io-snd.

So a late, missing or broken block from openMHA costs that block its processing, never its sound. A
late answer is dropped and openMHA gets the next input block.

A new client's first two blocks are played from the fallback even when they come in time: openMHA's
filterbank starts with silence (its delay is 21 ms at 16 ms blocks), and a block of it would be the one
silent block of a restart.

**The watchdog.** If openMHA has held an input block for 500 ms without answering, the guard asks the
kernel what openMHA's audio thread is doing (`devctl(DCMD_PROC_TIDSTATUS)` on `/proc/<pid>/ctl`: thread
state and CPU time) and decides ([`guard_watch.h`](../guard/guard_watch.h)):

| openMHA's audio thread | Verdict | Action |
|---|---|---|
| stopped (`SIGSTOP`, a debugger) or blocked (on a mutex, a device, another process) | hung | `SIGKILL`; SLM starts a new one |
| ready or running, used at most half of the next 500 ms | starved by higher-priority work | wait: a new openMHA would starve too |
| running, used more than half of the next 500 ms without answering | livelock | `SIGKILL` |
| gone | | wait for the disconnect pulse |

A starved openMHA is left alone, and the guard keeps playing the fallback (the load test: two CPU hogs at
priority 51 for 10 s, and openMHA is still the same process afterwards). The new openMHA after a kill
loads the wearer's kept settings before it processes its first block.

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
  1500, openMHA's user) may feed the speaker; root is refused too. A second client is refused while
  openMHA is connected ([`guard-probe`](../guard/guard-probe.c) checks both on the target).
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

**What the wearer hears during a fallback** is the microphone signal itself, limited, without the
compression and volume of their program. That is chosen over silence: silence is the failure the wearer
cannot work around. The fallback gain is fixed at start (`-g`, 0 dB here).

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
and SLM and io-snd run as root. The three hearing-aid processes run as three users: openMHA as 1500, the
guard as 1501 (with the two abilities above), and `mha-resmgr` as 1502 once `/dev/mha` is registered,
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
| `slm_t` | SLM (uid 0) | start processes as the four types below, send SIGTERM | anything else: no other type, no other signal |
| `io_snd_t` | io-snd (uid 0) | map DMA memory, use its interrupt, register `/dev/snd` | send signals, start other types |
| `hearing_guard_t` | the guard (1501) | connect to io-snd, register `/dev/name/local/hearing-guard`, read thread state of uid 1500, send SIGKILL | send any other signal, setuid to anything but 1501, connect to anything else |
| `mha_t` | openMHA (1500) | connect to the guard, pipes and the TCP stack | **open the sound card** (no connection to `io_snd_t`), send any signal, register any path |
| `mha_resmgr_t` | `mha-resmgr` (1502) | register `/dev/mha`, connect to the TCP stack | register anything else, send signals |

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

Under a policy, a process's abilities come from its type, not from its uid or its `procmgr_ability()`
calls. On the secure image, `test-hearing.sh` therefore runs its "as openMHA" checks with `on -T mha_t`.
It reads the guard's limits from the loaded policy (`secpol -t hearing_guard_t -f capability`) instead
of running `priv-probe`. It adds three checks: each service's type, `mha_t` refused the sound card and
any signal to the guard even as uid 0, and the guard untouched afterwards. Result: 81 of 81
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
wearer's volume and program). It writes a temporary file, calls `fsync`, then renames it over the state
file. When the manager starts, it replays each saved line through the same rules before registering
`/dev/mha`, and `openmha-run.sh` loads the same lines (checked by `mha-resmgr -C`) before openMHA
starts. So:
- after any crash, the wearer gets their own settings back, not the defaults;
- an edited state file cannot carry an out-of-range value (`test-hearing.sh` checks both).

## Failure handling

| Fault | Detected by | What the wearer hears | Recovery |
|---|---|---|---|
| openMHA crashes | the guard (disconnect pulse, or the deadline) | the fallback in that same block; no gap | SLM restarts openMHA (back-off 0) with the kept settings; mha-resmgr restarts with it |
| openMHA hangs | the guard (deadline, then 500 ms watchdog, which asks the kernel for its thread state) | the fallback; no gap | the guard kills it, SLM restarts it |
| openMHA is starved of CPU | the guard (deadline; the watchdog sees a ready thread that gets no CPU) | the fallback; no gap | nothing: openMHA answers again when the load ends |
| openMHA sends a late or broken block | the guard (deadline; NaN, size) | that block from the fallback; every sample limited | none needed |
| the guard crashes | SLM | a short gap (0.3-1.2 s measured) | SLM restarts the guard; openMHA reconnects by itself |
| io-snd crashes | `io-snd-run.sh` sees `/dev/snd/pcmC0D1c` disappear and exits | a gap until io-snd is back (see the [results](results/)) | SLM restarts io-snd, then the guard (session); openMHA reconnects by itself |
| mha-resmgr crashes | SLM | nothing | restart; audio is unaffected |
| A component keeps crashing | SLM | — | restarted up to 10 times a minute (`slm -R 10/min`), then left stopped |

The measured figures are in [`results/recovery-time-qnx.txt`](results/recovery-time-qnx.txt) and
[`results/load-test-qnx.txt`](results/load-test-qnx.txt).
