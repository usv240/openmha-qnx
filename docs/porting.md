# Porting openMHA to QNX 8.0: what changed and why

Upstream: https://github.com/HoerTech-gGmbH/openMHA at `f7869611` (2026-08-05).
Offered upstream: patches 0001-0006 and 0011 in [openMHA #76](https://github.com/HoerTech-gGmbH/openMHA/pull/76)
and 0010 in [openMHA #77](https://github.com/HoerTech-gGmbH/openMHA/pull/77)
(branch `qnx-build`); all 11 are on the [`qnx-port`](https://github.com/usv240/openMHA/tree/qnx-port) branch.
Toolchain: QNX SDP 8.0, gcc 12.2.0 (`x86_64-pc-nto-qnx8.0.0`), cross-compiled from Linux/WSL2.
The changes are small. QNX is POSIX, so most of the port is build configuration, plus the parts where
QNX differs: library layout, feature-test macros and the sound architecture.

## openMHA patches (`patches/openmha`)

### 0001 Add QNX Neutrino 8.0 cross-compile support (+75 / -7 lines, 7 files)

| Change | Why |
|---|---|
| `configure --platform=QNX [--arch=x86_64\|aarch64le]` | openMHA's configure looks at `uname -s` and so cannot cross-compile; QNX needs a target platform. It checks for `qnxsdp-env.sh` and selects the `*-nto-qnx8.0.0-` toolchain |
| `LDLIBS += -lsocket` | On QNX the BSD socket functions live in `libsocket`, not libc (openMHA's TCP control server needs them) |
| `-D_XOPEN_SOURCE=700` (not `_QNX_SOURCE`) | With `-std=c++17`, QNX headers hide POSIX names unless a feature macro is set. `_QNX_SOURCE` would also expose QNX's `delay()`, which collides with openMHA's `delay` plugin |
| Empty `libpthread.a` in `qnx-compat/` | openMHA links `-lpthread`; on QNX threads are in libc and there is no libpthread |
| `-DASIO_HAS_UNISTD_H=1` | Asio's platform detection does not know QNX |
| `-Wno-alloc-size-larger-than` | gcc 12 gives a false positive in `std::vector` copy-assignment at `-O3`, and openMHA builds with `-Werror` |
| `gettimeofday(&tv, NULL)` | QNX does not support the obsolete timezone argument |
| No PortAudio plugin on QNX | QNX audio is io-snd; see 0002 |
| `external_libs/Makefile` | Builds external libraries with `--host=$(QNX_TRIPLE)` |

### 0002 Build the ALSA io plugin on QNX (+5 / -1)

QNX's io-snd ships an ALSA-compatible `libasound` (`alsa/asoundlib.h`). openMHA's existing `MHAIOalsa`
plugin builds against it unchanged, with `-D_QNX_SOURCE` on that one file (needed by `asound_qnx.h`).
`WITH_ALSA` now defaults to yes on QNX. QNX's libasound has no `snd_pcm_link`, so configurations set
`io.link = no`.

### 0003-0005 MHAIOalsa: a robust audio loop (+166 / -30, one file)

These came from running openMHA live on io-snd, and are not QNX-specific. They would help on Linux too.

| Problem found on QNX | Fix |
|---|---|
| io-snd returns a read or write shorter than the fragment (it works in its own period size); the plugin counted that as an xrun and restarted | Finish partial transfers in a loop. Only `-EPIPE` counts as an xrun; xruns are counted by direction (`in_xruns`, `out_xruns`) |
| A transfer that moves 0 frames made a SCHED_FIFO thread retry at once, starving everything below it, sshd included (the VM hung) | Wait for the device with `snd_pcm_wait` instead of retrying |
| After repeated underruns the audio thread stayed REPLY-blocked on io-snd for good | Non-blocking PCMs, with each fragment's wait bounded to 1 s (`wait_ready`). No progress means a restart, not a hung thread |
| `EIO` from a capture read ended the audio thread | `EIO`, `EBADFD` and `ESTRPIPE` restart the devices after a 10 ms pause (`device_errors` counter) |
| An exception escaping `stop()` on the audio thread called `std::terminate` | `stop()` errors are caught and reported |
| `alsa_start_counter` counts restarts, not lost audio | New `processed_blocks` monitor: blocks lost = elapsed × rate / fragsize − processed_blocks |

### 0006 Build testalsadevice on QNX (+4)

With ALSA enabled on QNX, the frameworks directory also builds `testalsadevice.c`. QNX's
`alsa/asound_qnx.h` uses `shm_handle_t`, which `<sys/types.h>` declares only under `_QNX_SOURCE`, so that
one file gets `-D_QNX_SOURCE`. Found by the first from-scratch build: an incremental build had compiled the
frameworks before ALSA was turned on.

### 0007 Optional control token for TCP connections (`--token-file`, +63 / -1, `mhamain.cpp`)

openMHA's control port answers any local connection, so any process on the device could change any
setting, including the output limits that `/dev/mha` is there to lock. With `--token-file=FILE`:
- the first line of every connection must equal the first line of FILE, compared in constant time;
- any other first line gets `control token required` / `(MHA:failure)` and the connection is closed;
- authentication is per connection and held through weak pointers, so a reused socket never inherits it;
- an unreadable or empty token file stops `mha` at start-up rather than leaving the port open;
- `--interactive` sends the token itself.

Without the option nothing changes. This is not QNX-specific either. On QNX the token file is created at
boot, readable only by openMHA's user (uid 1500) and root, and `mha-resmgr` is the one client that reads it
([architecture](architecture.md#the-control-token)).

### 0008 `MHAIOqnxmsg`: sound IO through QNX message passing (+438, new IO library, QNX only)

An IO library that opens no sound device. It finds an audio server by name (`name_open`) and exchanges
one block per period with it using `MsgSendv`: the send carries openMHA's output for block n, and the
reply carries input block n+1. The server decides what to play if an answer is late or openMHA is gone.
In this repository the server is [`hearing-guard`](../guard/hearing-guard.c), which plays a limited
fallback in that case, so a crash or hang of openMHA costs no silence
([architecture](architecture.md#hearing-guard)).

- Variables: `name` (the server's name, default `hearing-guard`) and `priority` (SCHED_FIFO of the
  processing thread). Monitors: `processed_blocks`, `connects`, `send_errors`, `last_error`.
- If the server goes away (`MsgSendv` fails with `ESRCH` or `EBADF`) or refuses the connection, the
  library reconnects by itself. A restarted server costs openMHA no restart and no settings.
- Built only on QNX (`PLATFORM=QNX`), with `-D_QNX_SOURCE` for `SETIOV` and the Neutrino calls.

### 0009 `MHAIOqnxmsg`: bounded exchange, configuration errors, unit tests (+284 / -11, 3 files)

Found by reviewing 0008 against the guard's failure modes:

| Problem | Fix |
|---|---|
| A server that took a block and never replied held openMHA's audio thread for good | Each exchange is bounded to 1 s (`TimerTimeout` with `_NTO_TIMEOUT_SEND \| _NTO_TIMEOUT_REPLY`); on a timeout the library reconnects |
| A signal (`EINTR`) during the exchange lost the block | The block is sent again |
| A server that refuses openMHA (`EPERM`: wrong user; `EINVAL`: wrong block size) was retried forever | Configuration errors stop processing with the server's reason (`stop_event` with `ERR_USER`) |
| A reply with the wrong block header was played | It is a fatal error |

Five googletest tests (`MHAIOqnxmsg_unit_tests.cpp`) run a server thread in the test itself: a normal
exchange, `EPERM`, `EINVAL`, a server that replies once and then stalls (the library times out and
reconnects), and stop with no server. They pass on QNX 8.0 (`target/run-unit-tests.sh`).

### 0010 overlapadd test: allow for fused multiply-add (+3 / -1, 1 file)

Found by the first run of the unit tests on 64-bit ARM: 232 of 233 passed, and
`overlapadd_testing.scaling_noise_signal` failed for seeds 17 and 78. The test sums the squares of 600
float samples, scaled to RMS 1, and expects 600 within 0.001. GCC fuses multiply and add by default on
aarch64, which rounds the float sums differently than on x86_64: the two seeds came out 0.0010376 and
0.0010986 from 600. A copy of the test's arithmetic, built for aarch64 both ways and run on the target,
gave the same two seeds and values with fused multiply-add, and at most 0.0006 for all 100 seeds with
`-ffp-contract=off`. The level is right either way; the tolerance is now 0.002. Nothing outside the test
changes. Offered upstream as [openMHA #77](https://github.com/HoerTech-gGmbH/openMHA/pull/77).

### 0011 MHAIOalsa, configure: fixes from the upstream review (+50 / -22, 2 files)

GitHub's automated review of [openMHA #76](https://github.com/HoerTech-gGmbH/openMHA/pull/76) found
four problems in 0001 and 0003-0005; all were real:

| Problem | Fix |
|---|---|
| A device error from `snd_pcm_wait` skipped `recoverable()`: not counted, no 10 ms pause, so repeated errors could spin a SCHED_FIFO thread | It goes through `recoverable()` like a failed transfer |
| Every wait under 1 ms was followed by a 1 ms pause, which at small periods (32 frames at 48 kHz) is longer than the buffer | The pause follows only a second wait in a row that returns at once (under 50 us) with no frames moved |
| `processed_blocks` counted blocks whose write failed, and was not reset by `start()` | It counts written blocks, from 0 at each start |
| `configure --platform=QNX` exited 0 after an error (unsupported `--arch`, no `qnxsdp-env.sh`), leaving a partial `config.mk` | The configuration's own exit status is returned |

Tested on QNX 8.0 aarch64le: 1270 blocks in 20.27 s (1267 expected) through io-snd with no xruns;
the counter read 137 two seconds after a stop and start.

## qnx-virtio-snd patches (`patches/qnx-virtio-snd`)

Upstream: https://github.com/Midknight56/qnx-virtio-snd at `109716e` (Apache-2.0), an io-snd driver for
virtio-sound devices. Without it QEMU gives QNX no working sound card (see below). All three are
offered upstream: [#1](https://github.com/Midknight56/qnx-virtio-snd/pull/1),
[#2](https://github.com/Midknight56/qnx-virtio-snd/pull/2) and
[#3](https://github.com/Midknight56/qnx-virtio-snd/pull/3).

| Patch | Problem | Fix |
|---|---|---|
| 0001 | QEMU 11.1 reports a nonzero `latency_bytes` in every completed playback period; the driver treated that as an error, so playback stalled | Judge a returned period by its status only |
| 0002 | All driver threads ran at priority 10 (inherited), below a SCHED_FIFO 50 client and below ordinary CPU load. Under load, openMHA processed 283 of 1527 blocks even at FIFO 50 | Create threads with io-snd's `ado_thread_create()` at the configured `data_thread_prio` (25) and `intr_thread_prio` (50); the IRQ pulse uses the interrupt priority. Afterwards: 1511 of 1510 (the expected count comes from the wall clock, so it is good to about one block). The image sets these in io-snd's `[global]` section to 60 and 56, above the guard and openMHA; io-snd refuses a data priority only one or two below the interrupt priority (55 and 54 fail) |
| 0003 | QNX has no PCI support for QEMU's ARM `virt` board, whose virtio devices sit in memory-mapped slots; the driver only looked on PCI, so io-snd found no card ("Failed to mount sndrv DLLs") | When there is no PCI sound device, `VSND_MMIO=base:irq[:count]` names virtio-mmio slots to search with libvirtio's `viod_find_mmio`. On `virt`: `0x0a000000:48:32` (set by `io-snd-run.sh` on aarch64), with QEMU's `-global virtio-mmio.force-legacy=false -device virtio-sound-device` (`run-qemu.ps1 -Arch aarch64le`) |

## Things that did not work (so others need not repeat them)

- **QEMU `intel-hda`** is not in the QNX HDA driver's device list. `ich9-intel-hda` is, with `msi=off`.
  The controller then needed a reset-timing shim ([`tools/hda_statests_shim.c`](../tools/hda_statests_shim.c)),
  and the QNX HDA mixer rejects QEMU's codec ID `0x1af40022`. Dead end.
- **QEMU `usb-audio`** on UHCI or xHCI never finished enumerating under io-usb-otg.
- **io-snd software mixer** with 10 ms periods, and openMHA blocks of 480 frames: many underruns under
  emulation. The chain uses the mixer off and 768-frame (16 ms) blocks.
- **io-snd and SLM**: io-snd always daemonizes, so SLM cannot watch it directly. `target/io-snd-run.sh`
  stays in the foreground for SLM and exits when io-snd's device disappears.
- SLM's default restart limit (2 per minute) gave up during repeated fault tests; `-R 10/min` is used.
