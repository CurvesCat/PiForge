#!/usr/bin/env bash
# Fetch the third-party assets that are deliberately not committed.
#
#   ./tools/fetch-vendor.sh
#
# KaTeX is pulled from the npm registry; the two typefaces are self-hosted
# through the impeccable font-fetch helper so the unicode-range blocks in
# ui/styles.css stay in sync with the files on disk.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
KATEX_VERSION="${KATEX_VERSION:-0.16.22}"
mkdir -p "$ROOT/ui/vendor" "$ROOT/assets/fonts"

echo "==> KaTeX $KATEX_VERSION"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
curl -fsSL -o "$TMP/katex.tgz" "https://registry.npmjs.org/katex/-/katex-$KATEX_VERSION.tgz"
tar -xzf "$TMP/katex.tgz" -C "$TMP"
rm -rf "$ROOT/ui/vendor/katex"
mkdir -p "$ROOT/ui/vendor/katex"
cp -R "$TMP/package/dist/." "$ROOT/ui/vendor/katex/"

echo "==> typefaces (Archivo, Spline Sans Mono)"
SK="${IMPECCABLE_SKILL:-$HOME/.qoder-cn/skills/impeccable}"
if [ -f "$SK/scripts/impeccable" ]; then
  ( cd "$ROOT" && bash "$SK/scripts/impeccable" font-fetch Archivo )
  ( cd "$ROOT" && bash "$SK/scripts/impeccable" font-fetch "Spline Sans Mono" )
else
  echo "error: impeccable skill not found at $SK" >&2
  echo "set IMPECCABLE_SKILL to its folder, or fetch the two woff2 subsets by hand" >&2
  exit 1
fi

echo "==> done. ui/ now runs fully offline."
