# Reviewing openmha-qnx in five minutes

openMHA, the open-source hearing-aid platform, ported to QNX 8.0 and run behind a small QNX process that
owns the speaker, so a passenger with hearing loss keeps hearing the conversation, and the car's warnings,
when the processing crashes or hangs.

## 1. Watch and listen (2 minutes)

- [The Lab tab filmed live](docs/img/panel-faults.gif) while the played openMHA is killed, then hung, then
  both are killed as a chime is sent. Each bar is who made the 16 ms block the speaker played.
- [Listen in the browser](https://usv240.github.io/openmha-qnx/listen/): 32 s of speech through the chain while it is broken, with a button for each fault ([also on GitHub](docs/listen/heard.mp4)), with the
  [input](docs/listen/input.wav) and [what each fault sounds like](docs/listen/README.md).

## 2. Check the main claims (2 minutes)

Every figure below is re-read from the raw output by [`tools/check-numbers.py`](tools/check-numbers.py),
which CI runs on every push.

| claim | evidence | made by |
|---|---|---|
| Before the guard, a crash of openMHA meant 2.1-2.5 s of silence (5 of 5) | [recovery-time-before-guard.txt](docs/results/recovery-time-before-guard.txt) | [`recovery-time.sh`](target/recovery-time.sh) |
| With the hot standby, the same kill: unheard 7 times in 8, the eighth back in 0.11 s | [recovery-time-qnx.txt](docs/results/recovery-time-qnx.txt), [recovery-tone-qnx.txt](docs/results/recovery-tone-qnx.txt) | [`recovery-time.sh`](target/recovery-time.sh) |
| A hang is told from a starved process by asking the kernel, and only a hung one is stopped | [chaos-qnx.txt](docs/results/chaos-qnx.txt), [load-test-qnx.txt](docs/results/load-test-qnx.txt) | [`guard_watch.h`](guard/guard_watch.h) |
| The car's chime still plays when both openMHAs are dead, over the fallback | [recall-modes-qnx.txt](docs/results/recall-modes-qnx.txt) | [`recall-modes.sh`](target/recall-modes.sh) |
| The panel, the one part on the network, cannot open the sound device, and a setting outside `/dev/mha`'s limits is refused and logged | [secpol-qnx.txt](docs/results/secpol-qnx.txt), [observe-secure-qnx.txt](docs/results/observe-secure-qnx.txt) | [`hearing.policy`](target/secpol/hearing.policy), [`policy.c`](mha-resmgr/policy.c) |
| Any supplier's processor gets the same protection through one header | [any-processor-qnx.txt](docs/results/any-processor-qnx.txt) | [`guard_client.h`](guard/guard_client.h), [`speech-lift.c`](guard/speech-lift.c) |
| Three tools by other entrants (a fuzzer, an image auditor, a trace analyzer) found two problems, both fixed and measured | [independent-checks.md](docs/independent-checks.md), [fuzz](docs/results/fuzz-mha-resmgr-qnx.txt), [audit](docs/results/sentinel-qnx.txt), [trace](docs/results/tracelens-takeover-qnx.txt) | resfuzz, Sentinel, TraceLens |
| The same chain runs on 64-bit ARM | [test-hearing-aarch64le.txt](docs/results/test-hearing-aarch64le.txt), [observe-aarch64le.txt](docs/results/observe-aarch64le.txt) | `ARCH=aarch64le` build |
| On real ARM hardware (QNX OS 8.0.5 on AWS Graviton3): 233 of 233 unit tests, and the chain 43 times faster than real time at 1 ms blocks | [docs/results/graviton](docs/results/graviton) | [`run-unit-tests.sh`](target/run-unit-tests.sh), [`file-tests.sh`](target/file-tests.sh) |

The full fault table, with how "missing" is measured and its noise, is in the
[details page](docs/details.md#what-the-listener-hears-when-something-breaks).

## 3. Run something without QNX (1 minute)

The guard's sample processing and the `/dev/mha` rules are plain C with host tests (any C compiler; with
sanitizers where the compiler has them):

```sh
make -C guard/tests          # fallback, ceiling, watchdog decision, chime mixing
make -C mha-resmgr/tests     # /dev/mha policy, property-tested against openMHA's own parser
python3 tools/check-numbers.py
```

On QNX: the [codelab](https://usv240.github.io/openmha-qnx/qnx-audio-qemu/) builds an image with sound in
QEMU in about 90 minutes, and [Build](README.md#build) and [Run](README.md#run) cover the full chain.

## What is new here, and what is not

| new in this project | taken from others |
|---|---|
| openMHA building and running on QNX 8.0, x86_64 and aarch64le (11 patches) | openMHA itself (HörTech, Oldenburg) |
| `hearing-guard`: owns the speaker, hot standby, fallback, ceiling, kernel-checked watchdog, warning chime | io-snd, libasound, SLM, secpol: QNX 8.0 |
| `/dev/mha`: a resource manager that checks every setting before openMHA sees it | the virtio sound driver ([qnx-virtio-snd](https://github.com/Midknight56/qnx-virtio-snd)); three fixes sent back |
| the security policy image, the panel, the hearing-test starting point, the fault scripts | QEMU 11.1 |
| a codelab in QNX's format | |

## Sent upstream

| pull request | what it does | state |
|---|---|---|
| [openMHA #76](https://github.com/HoerTech-gGmbH/openMHA/pull/76) | QNX build; the ALSA plugin survives stalled and failing devices | open; GitHub's automated review answered |
| [openMHA #77](https://github.com/HoerTech-gGmbH/openMHA/pull/77) | a unit-test tolerance for ARM's fused multiply-add | open |
| [qnx-ports/build-files #367](https://github.com/qnx-ports/build-files/pull/367) | openMHA as a qnx-ports port, x86_64 and aarch64le | open; a reviewer's comments answered |
| [qnx/codelabs #120](https://github.com/qnx/codelabs/pull/120) | the codelab | open |
| [qnx-virtio-snd #1](https://github.com/Midknight56/qnx-virtio-snd/pull/1), [#2](https://github.com/Midknight56/qnx-virtio-snd/pull/2), [#3](https://github.com/Midknight56/qnx-virtio-snd/pull/3) | playback period accounting, thread priorities, finding the card without PCI on ARM | open |

## Next steps

The chain runs on QNX 8.0 in QEMU on x86_64 and on 64-bit ARM (Cortex-A76, the Raspberry Pi 5's core), and
on real ARM hardware, QNX on AWS Graviton3. Next are live sound on a Raspberry Pi 5 with 1-2 ms blocks, the
upstream pull requests merged, and the room classifier trained on recorded rooms
([Next steps](README.md#next-steps)).
