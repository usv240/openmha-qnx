# Shared settings for the build scripts. Source this after the QNX SDP 8.0 environment:
#   source ~/qnx800/qnxsdp-env.sh && source scripts/env.sh
# Everything is pinned: upstream commits, dependency versions and their SHA-256.

: "${QNX_TARGET:?source the QNX SDP 8.0 environment first: source ~/qnx800/qnxsdp-env.sh}"

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
WORK="${WORK:-$HOME/openmha-qnx-work}"     # sources, dependencies and build output live here
ARCH=${ARCH:-x86_64}                        # x86_64 (QEMU pc, the default) or aarch64le (QEMU virt)
case $ARCH in
x86_64)    TRIPLE=x86_64-pc-nto-qnx8.0.0 ;;
aarch64le) TRIPLE=aarch64-unknown-nto-qnx8.0.0 ;;
*) echo "ARCH must be x86_64 or aarch64le"; exit 1 ;;
esac
BUILD_DIR=$ARCH-QNX-gcc                     # openMHA's name for this platform's build directories
OUT="$WORK/out"                             # what goes onto the QNX target
[ $ARCH = x86_64 ] || OUT="$WORK/out-$ARCH" # another architecture builds beside it, in the same tree

# Upstream projects (referenced by URL and commit; patches in patches/ apply on top).
OPENMHA_URL=https://github.com/HoerTech-gGmbH/openMHA.git
OPENMHA_COMMIT=f7869611dccdf0bf70bfa0f00200f55e01d71987        # 2026-08-05 "Update dependencies"
VSND_URL=https://github.com/Midknight56/qnx-virtio-snd.git
VSND_COMMIT=109716e022f6fabc489b217b2614a41dc83ae62b           # 2026-12-04

# Cross-compiled dependencies.
SNDFILE_VER=1.2.2
SNDFILE_URL=https://github.com/libsndfile/libsndfile/releases/download/$SNDFILE_VER/libsndfile-$SNDFILE_VER.tar.xz
SNDFILE_SHA256=3799ca9924d3125038880367bf1468e53a1b7e3686a934f098b7e1d286cdb80e
GTEST_VER=1.14.0
GTEST_URL=https://github.com/google/googletest/archive/refs/tags/v$GTEST_VER.tar.gz
GTEST_SHA256=8ad598c73ad796e0d8280b082cebd82a630d73e73cd3c70057938a6501bba5d7

# Parallel jobs: openMHA needs about 1 GB per compiler job at -O3; raise JOBS if you have the memory.
JOBS=${JOBS:-4}
mkdir -p "$WORK/download" "$WORK/src" "$OUT"
step() { printf '\n==> %s\n' "$*"; }
fetch() { # fetch <url> <sha256>: download once into $WORK/download and verify
    local f="$WORK/download/$(basename "$1")"
    [ -f "$f" ] || { curl -fsSL -o "$f.part" "$1" && mv "$f.part" "$f"; }   # no partial file on failure
    echo "$2  $f" | sha256sum -c --quiet - || { echo "checksum mismatch: $f (removed)"; rm -f "$f"; exit 1; }
    echo "$f"
}
