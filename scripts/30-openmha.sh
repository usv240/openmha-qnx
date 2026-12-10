#!/usr/bin/env bash
# Cross-compile openMHA for QNX 8.0 ($ARCH, scripts/env.sh: x86_64 or aarch64le) (mha, libopenmha.so, all plugins incl. MHAIOalsa) and the
# googletest unit-test runners, then stage them as $OUT/openmha-qnx.tar and $OUT/mha-unit-tests.tar.
set -euo pipefail
source "$(dirname "$0")/env.sh"
M="$WORK/src/openMHA"; cd "$M"

step "configure --platform=QNX"
./configure --platform=QNX --arch=$ARCH --nodebug > "$WORK/openmha-configure.log" 2>&1   || { tail -20 "$WORK/openmha-configure.log"; exit 1; }
grep -E 'PLATFORM|ALSA' "$WORK/openmha-configure.log" || true

# FFTW 2 (in openMHA's external_libs) builds inside its own source directory, so objects left there by
# a build for the other architecture would be archived into this one's library ("file in wrong format"
# at link time). Clean them unless this architecture's FFTW is already installed.
E="$M/external_libs"
if [ ! -f "$E/$BUILD_DIR/fftw.is_installed" ] && [ -f "$E/fftw-2.1.5/Makefile" ]; then
    make -C "$E/fftw-2.1.5" clean > /dev/null 2>&1 || true
fi

step "make (log: $WORK/openmha-build.log)"
make -j"$JOBS" > "$WORK/openmha-build.log" 2>&1 || { grep -E 'error:|\*\*\*|undefined reference' "$WORK/openmha-build.log" | head -20; exit 1; }
test -x mha/frameworks/$BUILD_DIR/mha
test -f mha/plugins/io/$BUILD_DIR/MHAIOalsa.so
test -f mha/plugins/io/$BUILD_DIR/MHAIOqnxmsg.so
{ echo "openMHA $(cat version 2>/dev/null) at $(git log -1 --format='%h %s') ($(git rev-list --count "$OPENMHA_COMMIT"..HEAD) patches)"
  echo "compiler: $($TRIPLE-gcc --version | head -1)"
  echo "plugins built: $(find mha/plugins -path "*/$BUILD_DIR/*.so" | wc -l)"
  echo "mha: $(file -b mha/frameworks/$BUILD_DIR/mha | cut -d, -f1-2)"; } | tee "$OUT/build-summary.txt"

step "unit-test runners"
# Every openMHA directory with *_unit_tests.cpp, except plugins that are not built for QNX and tests
# that upstream keeps disabled; the list and the reasons are recorded in $OUT/unit-test-dirs.txt.
# compiler_id_unit_tests.cpp needs Boost.Predef, which is not part of this cross build.
ut_dirs=""; skipped=""
for d in $(find mha -name '*_unit_tests.cpp' -printf '%h\n' | sed 's#/src$##' | sort -u); do
    case $d in
    */disabled) skipped="$skipped $d (disabled upstream);"; continue ;;
    mha/plugins/*) ls $d/$BUILD_DIR/*.so >/dev/null 2>&1 || { skipped="$skipped $d (plugin not built for QNX);"; continue; } ;;
    esac
    ut_dirs="$ut_dirs $d"
done
{ echo "unit-test directories built: $(echo $ut_dirs | wc -w)"; for d in $ut_dirs; do echo "  $d"; done
  echo "skipped:${skipped:- none}"; } | tee "$OUT/unit-test-dirs.txt"
for d in $ut_dirs; do
    extra=()
    [ $d = mha/libmha ] && extra=("unit_tests_test_files=$(cd mha/libmha && ls src/*_unit_tests.cpp | grep -v compiler_id | tr '\n' ' ')")
    make -C $d $BUILD_DIR/unit-test-runner "${extra[@]}" >> "$WORK/openmha-unittests.log" 2>&1 \
        || { echo "unit-test runner for $d failed:"; tail -20 "$WORK/openmha-unittests.log"; exit 1; }
    echo "built $d"
done

step "stage"
S=$(mktemp -d); mkdir -p $S/openmha/bin $S/openmha/lib $S/ut-stage
cp mha/frameworks/$BUILD_DIR/mha mha/frameworks/$BUILD_DIR/analysemhaplugin $S/openmha/bin/
cp mha/libmha/$BUILD_DIR/libopenmha.so $S/openmha/lib/
find mha/plugins -path "*/$BUILD_DIR/*.so" -exec cp {} $S/openmha/lib/ \;
mkdir -p $S/openmha/examples && cp -r examples/00-gain $S/openmha/examples/   # target/run-gain.sh
cat > $S/openmha/env.sh <<'EOF'
# source /data/openmha/env.sh on the QNX target
export MHA_INSTALL_DIR=/data/openmha/lib
export LD_LIBRARY_PATH=/data/openmha/lib:$LD_LIBRARY_PATH
export PATH=/data/openmha/bin:$PATH
EOF
for r in $(find mha -path "*/$BUILD_DIR/unit-test-runner"); do
    cp "$r" "$S/ut-stage/$(echo "${r%/$BUILD_DIR/unit-test-runner}" | tr '/' '_')"
done
tar -C $S -cf "$OUT/openmha-qnx.tar" openmha
tar -C $S -cf "$OUT/mha-unit-tests.tar" ut-stage
rm -rf $S
ls -la "$OUT/openmha-qnx.tar" "$OUT/mha-unit-tests.tar"
