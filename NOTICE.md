# Notices and credits

This repository holds the QNX porting and integration work only. It contains no upstream source trees:
the build fetches them by URL at pinned commits and applies the patches in `patches/`.

| Component | Upstream | Licence | How it is used here |
|---|---|---|---|
| openMHA (open Master Hearing Aid) | https://github.com/HoerTech-gGmbH/openMHA, HörTech gGmbH and Hörzentrum Oldenburg gGmbH | AGPL-3.0 | Ported to QNX 8.0; patches in `patches/openmha` |
| qnx-virtio-snd, a virtio sound driver for io-snd | https://github.com/Midknight56/qnx-virtio-snd, Copyright 2026 Adrian Ferguson | Apache-2.0 | Audio device for QEMU; three fixes in `patches/qnx-virtio-snd` |
| libsndfile 1.2.2 | https://github.com/libsndfile/libsndfile | LGPL-2.1 | Statically linked into openMHA for WAV file I/O |
| googletest 1.14.0 | https://github.com/google/googletest | BSD-3-Clause | openMHA unit tests on QNX |
| resfuzz | https://github.com/itulo/resfuzz (commit 8ddd6d0) | Apache-2.0 | Not vendored: run against `/dev/mha` ([docs/independent-checks.md](docs/independent-checks.md)); our dictionary and campaign script are in `tools/independent` |
| Sentinel | https://github.com/dropjoin/sentinel-qnx (commit 7f77235) | MIT | Not vendored: run on the images' configuration (same page) |
| TraceLens | https://github.com/sheikh2583/QNX-Global-Hackathon (commit 70410ea) | MIT | Not vendored: run on a kernel trace of a takeover (same page) |
| QNX SDP 8.0 (io-snd, libasound, slm, mkqnximage, qcc) | QNX Software Development Platform | QNX licence | Not redistributed: the scripts copy them from your own SDP install |

The patches to openMHA are offered under openMHA's licence (AGPL-3.0). The patches to qnx-virtio-snd
are offered under its licence (Apache-2.0). Everything else in this repository is AGPL-3.0 (see LICENSE).

openMHA is research software for hearing-aid signal processing. This project is a software port and
a demonstration. It is not a medical device, it has not been fitted or validated for anyone's hearing,
and it must not be used as a hearing aid.
