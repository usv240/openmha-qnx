#!/usr/bin/env bash
# Cross-compile openMHA's two external dependencies for QNX 8.0 ($ARCH, scripts/env.sh) into openMHA's external_libs:
#   libsndfile (static, WAV only: openMHA reads and writes WAV files) and googletest (unit tests).
set -euo pipefail
source "$(dirname "$0")/env.sh"
X="$WORK/src/openMHA/external_libs/$BUILD_DIR"; mkdir -p "$X/lib" "$X/include"

step "libsndfile $SNDFILE_VER"
t=$(fetch "$SNDFILE_URL" "$SNDFILE_SHA256")
rm -rf "$WORK/src/libsndfile-$SNDFILE_VER"; tar -xJf "$t" -C "$WORK/src"
(
  cd "$WORK/src/libsndfile-$SNDFILE_VER"
  CC=$TRIPLE-gcc CXX=$TRIPLE-g++ AR=$TRIPLE-ar RANLIB=$TRIPLE-ranlib \
  CFLAGS="-O2 -fPIC -D_QNX_SOURCE" CXXFLAGS="-O2 -fPIC -D_QNX_SOURCE" \
  ./configure --host=$TRIPLE --build=x86_64-pc-linux-gnu --prefix="$X" \
    --enable-static --disable-shared --disable-external-libs --disable-mpeg --disable-sqlite --disable-alsa \
    --disable-full-suite --disable-octave --disable-werror > configure.log 2>&1 || { tail -30 configure.log; exit 1; }
  make -j"$JOBS" src/libsndfile.la > make.log 2>&1 || { grep -E 'error:|undefined reference' make.log | head; exit 1; }
  cp src/.libs/libsndfile.a "$X/lib/"; cp include/sndfile.h include/sndfile.hh "$X/include/"
)
$TRIPLE-objdump -f "$X/lib/libsndfile.a" > "$WORK/libsndfile-objdump.txt"
grep -m1 'file format' "$WORK/libsndfile-objdump.txt"

step "googletest $GTEST_VER"
t=$(fetch "$GTEST_URL" "$GTEST_SHA256")
rm -rf "$WORK/src/googletest-$GTEST_VER"; tar -xzf "$t" -C "$WORK/src"
(
  cd "$WORK/src/googletest-$GTEST_VER"; o=$(mktemp -d)
  # QNX's <regex.h> differs from glibc's; googletest's simple built-in matcher is enough for openMHA.
  cxx="$TRIPLE-g++ -std=c++17 -O2 -D_XOPEN_SOURCE=700 -D_QNX_SOURCE -DGTEST_HAS_POSIX_RE=0"
  inc="-Igoogletest/include -Igoogletest -Igooglemock/include -Igooglemock"
  $cxx $inc -c googletest/src/gtest-all.cc -o "$o/gtest-all.o"
  $cxx $inc -c googlemock/src/gmock-all.cc -o "$o/gmock-all.o"
  $cxx $inc -c googlemock/src/gmock_main.cc -o "$o/gmock_main.o"
  $TRIPLE-ar rcs "$X/lib/libgtest.a" "$o/gtest-all.o"
  $TRIPLE-ar rcs "$X/lib/libgmock.a" "$o/gmock-all.o"
  $TRIPLE-ar rcs "$X/lib/libgmock_main.a" "$o/gmock_main.o"
  cp -r googletest/include/gtest googlemock/include/gmock "$X/include/"
  rm -rf "$o"
)
ls "$X/lib"
