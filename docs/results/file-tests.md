# tools/levels_report.py on the recordings of target/file-tests.sh (2026-12-10)

Compression and output ceiling (768-sample blocks, the live configuration):

| input dB RMS (re full scale) | -60 | -40 | -20 | -6 | 0 |
|---|---|---|---|---|---|
| measured input dBFS | -60.0 | -40.0 | -20.0 | -6.0 | -1.9 |
| output dBFS | -58.5 | -43.5 | -28.5 | -18.7 | -17.6 |
| gain dB | +1.5 | -3.5 | -8.5 | -12.7 | -15.7 |
| output peak (limit 0.2) | 0.0023 | 0.0176 | 0.0992 | 0.2000 | 0.2000 |

At every block size:

| block | samples | window / FFT | processing delay | output peak, max over all steps | processing speed on the QNX VM |
|---|---|---|---|---|---|
| 16.0 ms | 768 | 1536 / 2048 | 21.3 ms | 0.2000 | 4.0x real time |
| 5.3 ms | 256 | 512 / 1024 | 10.7 ms | 0.2000 | 2.2x real time |
| 2.0 ms | 96 | 192 / 512 | 5.3 ms | 0.2000 | 1.6x real time |
| 1.0 ms | 48 | 96 / 256 | 2.7 ms | 0.2000 | 1.0x real time |
