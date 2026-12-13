# openMHA on QNX, on real ARM hardware: AWS Graviton3

Run on 13 December 2026 (UTC) on QNX OS 8.0.5 from the AWS Marketplace AMI, on a c7g.2xlarge instance
(Graviton3, 8 x ARMv8.4-A at 2600 MHz; [system.txt](system.txt)). The binaries are the aarch64le build
from this repository, the same files that run on the QEMU `virt` image, and the scripts are
[`target/run-unit-tests.sh`](../../../target/run-unit-tests.sh) and
[`target/file-tests.sh`](../../../target/file-tests.sh), with only their paths moved from `/data` to the
user's home directory.

**Unit tests:** 233 of 233 pass, in all 14 runners ([unit-tests.txt](unit-tests.txt), one log per runner
in `ut-*.log`).

**The hearing-aid chain** ([`hearing-file.cfg`](../../../target/hearing-file.cfg): two-band compression,
volume, output ceiling) on 10 s of audio, at four block sizes ([file-timing-graviton.txt](file-timing-graviton.txt)):

| block | 16 ms | 5.3 ms | 2 ms | 1 ms |
|---|---|---|---|---|
| speed, times real time | 115.1 | 81.9 | 60.1 | 42.9 |
| processing delay | 21.3 ms | 10.7 ms | 5.3 ms | 2.7 ms |

Every level, output-ceiling and delay figure ([report.md](report.md), [file-tests-graviton.json](file-tests-graviton.json))
is the same as on the emulated image ([file-tests.json](../file-tests.json)).
