# Build files for qnx-ports

Offered upstream as [qnx-ports/build-files #367](https://github.com/qnx-ports/build-files/pull/367).

[`openMHA/`](openMHA) is a port of openMHA in the format of
[qnx-ports/build-files](https://github.com/qnx-ports/build-files): it goes in `ports/openMHA`, and
[`openMHA.yml`](openMHA.yml) in `.github/workflows/`. It builds openMHA with QNX's recursive makefiles
(`make -C ports/openMHA install`), on top of the `libsndfile` and `googletest` ports. See
[`openMHA/README.md`](openMHA/README.md).

Tested (2026-12-09): `make install check CPULIST=x86_64` with QNX SDP 8.0 on Ubuntu 22.04 (WSL) built
`mha`, `analysemhaplugin`, `libopenmha.so`, 109 plugins and libopenmha's unit-test runner from a fresh
clone of the `qnx-build` branch of [usv240/openMHA](https://github.com/usv240/openMHA/tree/qnx-build), in
423 s. libsndfile and googletest were staged at the paths their ports install to. The aarch64le
variant is included but has not been built. On QNX 8.0 in QEMU the port's `mha` ran openMHA's `00-gain` example and its unit-test runner passed
113 of 113 tests.
