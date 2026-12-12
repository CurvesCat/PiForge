#!/usr/bin/env bash
# Build the PiForge native engine.
#
# Run from an MSYS2 UCRT64 shell, or let tools/setup-toolchain.sh invoke it.
#
#   ./build.sh              -O3 -march=native, tuned for the host CPU
#   PORTABLE=1 ./build.sh   -O3 on a baseline x86-64 target, redistributable
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(dirname "$HERE")"
OUT="$ROOT/build"
PREFIX="${PREFIX:-/ucrt64}"
CXX="$PREFIX/bin/g++"

if [ ! -x "$CXX" ]; then
  echo "error: $CXX not found. Install mingw-w64-ucrt-x86_64-gcc and -gmp first." >&2
  exit 1
fi

mkdir -p "$OUT"

if [ "${PORTABLE:-0}" = "1" ]; then
  ARCH_FLAGS="-O3 -mtune=generic"
  LABEL="portable"
else
  ARCH_FLAGS="-O3 -march=native -mtune=native"
  LABEL="native"
fi

echo "==> building pi_engine ($LABEL)"
# shellcheck disable=SC2086
"$CXX" $ARCH_FLAGS -std=c++20 -flto -Wall -Wextra \
  -I"$PREFIX/include" \
  -o "$OUT/pi_engine.exe" "$HERE/pi_engine.cpp" \
  -L"$PREFIX/lib" -lgmp

echo "==> collecting runtime dependencies"
# Copy only the UCRT64 DLLs; Windows system DLLs resolve on their own.
ldd "$OUT/pi_engine.exe" \
  | awk '/=> \// {print $3}' \
  | grep -F "$PREFIX/bin/" \
  | while read -r dll; do cp -v "$dll" "$OUT/"; done || true

echo "==> build complete: $OUT/pi_engine.exe"
echo "==> running correctness gate"
"$OUT/pi_engine.exe" --selftest
