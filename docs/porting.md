# Porting openMHA to QNX 8.0: what changed and why

Upstream: https://github.com/HoerTech-gGmbH/openMHA at `f7869611` (2026-08-05).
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

## qnx-virtio-snd patches (`patches/qnx-virtio-snd`)

Upstream: https://github.com/Midknight56/qnx-virtio-snd at `109716e` (Apache-2.0), an io-snd driver for
virtio-sound devices. Without it QEMU gives QNX no working sound card (see below).

| Patch | Problem | Fix |
|---|---|---|
| 0001 | QEMU 11.1 reports a nonzero `latency_bytes` in every completed playback period; the driver treated that as an error, so playback stalled | Judge a returned period by its status only |
| 0002 | All driver threads ran at priority 10 (inherited), below a SCHED_FIFO 50 client and below ordinary CPU load. Under load, openMHA processed 283 of 1527 blocks even at FIFO 50 | Create threads with io-snd's `ado_thread_create()` at the configured `data_thread_prio` (25) and `intr_thread_prio` (50); the IRQ pulse uses the interrupt priority. Afterwards: 1511 of 1510 |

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
