#!/usr/bin/env bash
# Fetch upstream openMHA and qnx-virtio-snd at pinned commits and apply this repository's patches.
set -euo pipefail
source "$(dirname "$0")/env.sh"

checkout() { # checkout <url> <commit> <dir> <patch dir>
    local url=$1 commit=$2 dir=$3 patches=$4
    if [ ! -d "$dir/.git" ]; then
        git clone --quiet "$url" "$dir"
    fi
    git -C "$dir" am --abort >/dev/null 2>&1 || true   # left over from an earlier run whose patches failed
    git -C "$dir" fetch --quiet origin
    git -C "$dir" checkout --quiet --force "$commit"
    git -C "$dir" clean --quiet -fdx -e external_libs/
    git -C "$dir" -c user.name=build -c user.email=build@localhost am --quiet "$patches"/*.patch
    echo "$(basename "$dir"): $(git -C "$dir" log --oneline "$commit"..HEAD | wc -l) patches on ${commit:0:7}"
}

step "openMHA $OPENMHA_COMMIT + patches/openmha"
checkout "$OPENMHA_URL" "$OPENMHA_COMMIT" "$WORK/src/openMHA" "$REPO/patches/openmha"
step "qnx-virtio-snd $VSND_COMMIT + patches/qnx-virtio-snd"
checkout "$VSND_URL" "$VSND_COMMIT" "$WORK/src/qnx-virtio-snd" "$REPO/patches/qnx-virtio-snd"
