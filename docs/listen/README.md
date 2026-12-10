# Listen: speech through the chain while it is being killed

[`heard.mp4`](heard.mp4) is 32 s of what hearing-guard sent to the speaker on QNX 8.0 (QEMU) while
[`target/listen-demo.sh`](../../target/listen-demo.sh) killed and hung parts of the chain, with a play head
over the spectrogram ([`heard.png`](heard.png)). The same sound is in [`heard.wav`](heard.wav); the speech
that went in is [`input.wav`](input.wav) (Windows text-to-speech, [`host/make-speech.ps1`](../../host/make-speech.ps1),
at -26 dB with quiet room noise).

![spectrogram of what was played, with the faults marked](heard.png)

| at | fault | what you hear |
|---|---|---|
| 5.82 s | `kill -9` of openMHA A | nothing changes: the hot standby, B, had processed the same block, and is played from then on |
| 12.06 s | `kill -9` of both openMHAs | the sound goes flat for 1.3 s, at about the same loudness: the guard plays the input itself, at the gain the listener was getting just before, compressed and limited, until a restarted openMHA answers |
| 19.41 s | `SIGSTOP` of openMHA B (a hang) | nothing: A is played; the guard's watchdog sees B stopped, kills it, and SLM starts a new one |
| 25.59 s | `kill -9` of hearing-guard | 0.33 s of silence: the one part whose crash cannot be covered, until SLM restarts it |

Over the 31.8 s ([`heard.txt`](heard.txt)): 30.1 s from openMHA, one 16 ms block from the standby
taking over, 1.3 s from the guard's fallback, 0.33 s of nothing. The processed sound has about 7 dB
more high frequencies than the input, relative to its lows (2-8 kHz against 100-1000 Hz: the compression
program lifts them); the fallback has one broadband gain (tilt +0.3 dB), so the switch is audible as a
change of tone, not as a gap or a jump in loudness.

**The fallback follows the listener's loudness.** While openMHA plays, the guard keeps the average of
(output - input) over the last ~2 s of blocks with sound in them; in a fallback it plays the input at
that gain, never above its configured maximum (`-g`, 0 dB here), then compresses and limits it as
before ([`guard_dsp.h`](../../guard/guard_dsp.h), tested in `guard/tests`). In this recording openMHA
turned the speech down by 6.9 dB (7.5-11.9 s) and the fallback played it at -5.0 dB (12.1-13.3 s), so the
fallback was within 2 dB of the processed output. With the earlier fixed 0 dB gain it was about 5 dB louder
than the fitting ([that recording](https://github.com/usv240/openmha-qnx/tree/18688ea/docs/listen)).

Levels are speech-active 16 ms blocks of `heard.wav` against `input.wav`
([`tools/listen_levels.py`](../../tools/listen_levels.py)).

Made with: `sh /data/listen-demo.sh` on the target, then
`python host/listen.py guard-out.bin guard-faults.txt OUTDIR` on the host (fetch `/tmp/guard-out.bin` and
`/tmp/guard-faults.txt` first).
