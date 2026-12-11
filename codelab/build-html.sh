#!/usr/bin/env bash
# build-html.sh: render the codelab with Google's claat into a static site, as published on GitHub Pages
# (.github/workflows/pages.yml runs this on every push to main).
#   codelab/build-html.sh [out dir, default codelab/site]   (needs claat: github.com/googlecodelabs/tools)
# claat's page loads its elements from storage.googleapis.com; the analytics element it adds by default
# is removed, so the page sends no analytics.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"; OUT=${1:-$HERE/site}
CLAAT=${CLAAT:-claat}
rm -rf "$OUT"; mkdir -p "$OUT"
( cd "$OUT" && "$CLAAT" export "$HERE/qnx-audio-qemu.md" )
P="$OUT/qnx-audio-qemu/index.html"
sed -i -e '/<google-codelab-analytics/d' -e '/support.google.com\/inapp\/api.js/d' -e 's/codelab-gaid="[^"]*"/codelab-gaid=""/' "$P"
grep -q 'google-codelab-analytics\|UA-' "$P" && { echo "analytics still in $P" >&2; exit 1; }
# The site root sends readers to the codelab.
cat > "$OUT/index.html" <<'EOF'
<!doctype html>
<meta charset="utf-8">
<title>openmha-qnx codelab</title>
<meta http-equiv="refresh" content="0; url=qnx-audio-qemu/">
<p><a href="qnx-audio-qemu/">Sound on QNX 8.0 in QEMU: from a Silent VM to a Supervised Real-Time Audio App</a></p>
EOF
# The listening page, with its recordings and the panel film.
ROOT="$(cd "$HERE/.." && pwd)"
mkdir -p "$OUT/listen"
cp "$ROOT/site/listen/index.html" "$ROOT/docs/listen/heard.mp4" "$ROOT/docs/listen/heard.wav" \
   "$ROOT/docs/listen/heard.png" "$ROOT/docs/listen/input.wav" "$ROOT/docs/img/panel-faults.mp4" "$OUT/listen/"
echo "codelab site in $OUT (open $OUT/qnx-audio-qemu/index.html)"
