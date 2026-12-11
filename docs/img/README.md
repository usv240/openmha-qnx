# Pictures, and how they were made

All are of the panel (`panel/index.html`) served by `hearing-panel` on the QNX 8.0 target in QEMU, taken in
headless Chrome through its DevTools protocol after a real wait (the panel keeps its last minute in the
browser, so an early picture would be empty).

| file | what |
|---|---|
| `panel-faults.gif`, `panel-faults.mp4` | The Lab tab filmed while the chain is broken three times (below) |
| `panel-phone.png` | The Listener tab at 390 px wide, as on a phone |
| `panel-listener.png` | The Listener tab while a warning chime sounds over speech |
| `panel-lab.png` | The Lab tab after kills, a hang and a chime over the fallback |
| `panel-fit.png` | The hearing-test card after "Use as my starting point" |

## The film

1. The guard plays a speech recording in place of the microphone, so the levels move: on the target,
   `echo 'GUARD_TEST="-t file:/data/speech.raw"' > /tmp/guard-test.env; slay -s KILL hearing-guard`
   (SLM restarts it with that input).
2. [`tools/film/labfilm.mjs`](../../tools/film/labfilm.mjs) opens `http://127.0.0.1:8080/#lab` in headless
   Chrome at 1280 px and saves a screenshot every 250 ms for 62 s.
3. Five seconds in, [`target/film-faults.sh`](../../target/film-faults.sh) runs on the target: at 8 s it
   kills the played openMHA (`kill -9`), at 22 s it stops the played one (`SIGSTOP`), at 36 s it kills both
   and sends a chime through `hearing-alert`. On the run filmed it ended with 0 silent blocks.
4. [`tools/film/caption.py`](../../tools/film/caption.py) crops each frame to the top of the tab and adds
   the caption bar; `ffmpeg` makes the GIF (8 frames a second, so twice real time, 64 colours) and the MP4.

The film shows what the panel showed; the numbers to cite are the measured ones in the README, from
`docs/results`. QEMU ran with little free memory on the host that evening, which is why the double kill's
fallback lasted longer than the 1.5-2.0 s the fault table reports.
