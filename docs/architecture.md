# Architecture

## Processes

| Process | Started by | Priority | Role |
|---|---|---|---|
| `slm` | `post_startup.sh` → `/data/hearing-up.sh` | 30 (SLM default) | Starts the three components below in dependency order, restarts any that dies |
| `io-snd` + virtio driver | SLM (via `io-snd-run.sh`) | data threads 25, interrupt thread 50 | QNX sound service; virtio-sound device |
| `mha` (openMHA) | SLM (via `openmha-run.sh`) | audio thread SCHED_FIFO 50, control 10 | Signal processing; control port on 127.0.0.1:33337 only |
| `mha-resmgr` | SLM | 10 | Registers `/dev/mha`; checks every line against rules, forwards allowed lines to openMHA |

SLM dependencies ([`target/slm-hearing.xml`](../target/slm-hearing.xml)):

```
io-snd ──(session)──► openmha ──(stateless)──► mha-resmgr
```

- `session`: when io-snd is restarted, openMHA is stopped and restarted with it, because its open PCM
  handles died with the old io-snd.
- `stateless`: a restarted openMHA does not restart the manager; the manager reconnects on its next write.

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

## Control path and rules

openMHA accepts any configuration command on its TCP port, including `?read:file` (load a configuration
into any node), `?save` and `cmd=quit`. Here that port listens on 127.0.0.1 only, and the supported way
in is `/dev/mha`:

```
echo "mha.mhachain.volume.gains=[-15 -15]" > /dev/mha   # write(): checked, then forwarded
cat /dev/mha                                            # read(): openMHA's reply, or manager status
```

[`mha-resmgr.c`](../mha-resmgr/mha-resmgr.c) is a QNX resource manager (`resmgr_attach`, `iofunc`
defaults, a custom OCB per open). For every write:

1. Split into lines and check each one: limit rules (`-l var:min:max` caps every number in a scalar,
   vector or matrix value), deny prefixes (`-x prefix`), and always refuse `?read` and `?save`.
   Queries (`name?`, `name?val`) always pass, so locked values stay readable.
2. If any line is refused, send nothing and fail the write with `EPERM`; `cat /dev/mha` says why.
3. Otherwise send the lines to openMHA and keep its replies for the next `read()` on that open.

The rules used by the image ([`slm-hearing.xml`](../target/slm-hearing.xml)):

| Rule | Effect |
|---|---|
| `-l mha.mhachain.volume.gains:-40:0` | Volume at most 0 dB |
| `-l mha.mhachain.overlapadd.mhachain.dc.gtdata:-10:30` | Compression gains within -10 … 30 dB |
| `-x mha.calib_out`, `-x mha.calib_in` | Output ceiling and calibration locked |
| `-x mha.mhachain.algos`, `-x …overlapadd.mhachain.algos`, `-x mha.plugin_name`, `-x mhalib`, `-x iolib` | Processing chain cannot be swapped or emptied |
| `-x io.` | Audio device and audio-thread priority locked |
| `-x cmd=` | Cannot stop or quit openMHA |

Because the rules sit in a separate process at the OS interface, they hold whoever the writer is: a
fitting app, a script, or a compromised component.

## Failure handling

| Fault | Detected by | Recovery |
|---|---|---|
| openMHA crashes | SLM (child exit) | Restart (back-off 1 s); configuration re-read from `hearing-live.cfg` |
| io-snd crashes | `io-snd-run.sh` sees `/dev/snd/pcmC0D1c` disappear and exits | SLM restarts io-snd, then openMHA (session dependency) |
| mha-resmgr crashes | SLM | Restart; audio is unaffected |
| Device stops answering | MHAIOalsa `wait_ready` (1 s bound) | Devices restarted inside openMHA; `device_errors` and `alsa_start_counter` count it |
| Underrun or overrun | `-EPIPE` | Devices restarted; `out_xruns` and `in_xruns` count it |
