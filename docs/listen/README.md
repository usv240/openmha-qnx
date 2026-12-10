# Listen: speech through the chain while it is being killed

[`heard.mp4`](heard.mp4) is 32 s of what hearing-guard sent to the speaker on QNX 8.0 (QEMU) while
[`target/listen-demo.sh`](../../target/listen-demo.sh) killed and hung parts of the chain, with a play head
over the spectrogram ([`heard.png`](heard.png)). The same sound is in [`heard.wav`](heard.wav); the speech
that went in is [`input.wav`](input.wav) (Windows text-to-speech, [`host/make-speech.ps1`](../../host/make-speech.ps1),
at -26 dB with quiet room noise).

![spectrogram of what was played, with the faults marked](heard.png)

| at | fault | what you hear |
|---|---|---|
| 5.9 s | `kill -9` of openMHA A | nothing changes: the hot standby, B, had processed the same block, and is played from then on |
| 12.2 s | `kill -9` of both openMHAs | the sound goes flat and about 5 dB louder for 1.7 s: the guard plays the input itself, limited and compressed, until a restarted openMHA answers |
| 19.6 s | `SIGSTOP` of openMHA B (a hang) | nothing: A is played; the guard's watchdog sees B stopped, kills it, and SLM starts a new one |
| 25.8 s | `kill -9` of hearing-guard | 0.77 s of silence: the one part whose crash cannot be covered, until SLM restarts it |

Over the 32.1 s ([`heard.txt`](heard.txt)): 29.5 s from openMHA, 0.06 s from the standby taking over,
1.7 s from the guard's fallback, 0.77 s of nothing. The processed sound has about 6 dB more high
frequencies than the input (the compression program lifts them) and is quieter overall; the fallback is
the input as it came, so the switch is audible as a change of tone, not as a gap.

Why louder: the fallback plays the input at 0 dB gain through its own compressor (3:1 above -20 dBFS)
and the ceiling, while this fitting turns speech at this level down by about 7 dB (output -34.6 dB
against an input of -27.5 dB re full scale, 8-12 s), so the fallback is about 5 dB above the fitted
output (-29.6 dB, 12.25-13.85 s) and still under the same ceiling. The fallback gain is a guard option
(`-g`, in dB); a fitting that turns sound down would set it to match, so a fallback is never louder than
the wearer's program.

Made with: `sh /data/listen-demo.sh` on the target, then
`python host/listen.py guard-out.bin guard-faults.txt OUTDIR` on the host (fetch `/tmp/guard-out.bin` and
`/tmp/guard-faults.txt` first).
