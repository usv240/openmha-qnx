#!/usr/bin/env bash
# Cross-compile openMHA for QNX 8.0 x86_64 (mha, libopenmha.so, all plugins incl. MHAIOalsa) and the
# googletest unit-test runners, then stage them as $OUT/openmha-qnx.tar and $OUT/mha-unit-tests.tar.
set -euo pipefail
source "$(dirname "$0")/env.sh"
M="$WORK/src/openMHA"; cd "$M"

step "configure --platform=QNX"
./configure --platform=QNX --arch=$ARCH --nodebug > "$WORK/openmha-configure.log" 2>&1   || { tail -20 "$WORK/openmha-configure.log"; exit 1; }
grep -E 'PLATFORM|ALSA' "$WORK/openmha-configure.log" || true

step "make (log: $WORK/openmha-build.log)"
make -j"$(nproc)" > "$WORK/openmha-build.log" 2>&1 || { grep -E 'error' "$WORK/openmha-build.log" | head -20; exit 1; }
test -x mha/frameworks/$BUILD_DIR/mha
test -f mha/plugins/io/$BUILD_DIR/MHAIOalsa.so
echo "plugins: $(find mha/plugins -path "*/$BUILD_DIR/*.so" | wc -l)"

step "unit-test runners"
# compiler_id_unit_tests.cpp needs Boost.Predef, which is not part of this cross build.
ut_dirs="mha/libmha mha/frameworks mha/plugins/io mha/plugins/ac_mul mha/plugins/acrec mha/plugins/altconfig
  mha/plugins/dc mha/plugins/dc_simple mha/plugins/delay mha/plugins/example7 mha/plugins/fshift
  mha/plugins/overlapadd mha/plugins/wave2spec mha/plugins/windnoise"
for d in $ut_dirs; do
    extra=()
    [ $d = mha/libmha ] && extra=("unit_tests_test_files=$(cd mha/libmha && ls src/*_unit_tests.cpp | grep -v compiler_id | tr '\n' ' ')")
    make -C $d $BUILD_DIR/unit-test-runner "${extra[@]}" >> "$WORK/openmha-unittests.log" 2>&1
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
