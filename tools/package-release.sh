#!/usr/bin/env bash
# Package a runnable Windows bundle: engine, host and the offline UI, with no
# toolchain required on the target machine.
#
#   ./tools/package-release.sh [version-tag]
#
# Prerequisites: engine built (engine/build.sh), host built
# (dotnet build host/PiForge.csproj -c Release), and third-party assets
# fetched (tools/fetch-vendor.sh) so the UI runs offline.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TAG="${1:-dev}"
STAGE="$ROOT/dist/piforge-windows-x64"
# Version sort, not lexicographic: Release9 must not outrank Release17.
HOST_BIN="$(ls -d "$ROOT"/host/bin/Release* 2>/dev/null | sort -V | tail -1)"

if [ ! -f "$ROOT/build/pi_engine.exe" ]; then
  echo "error: build/pi_engine.exe missing; run engine/build.sh first" >&2
  exit 1
fi
if [ -z "$HOST_BIN" ] || [ ! -f "$HOST_BIN/PiForge.exe" ]; then
  echo "error: no Release host build found; run dotnet build first" >&2
  exit 1
fi
if [ ! -d "$ROOT/ui/vendor/katex" ]; then
  echo "error: ui/vendor missing; run tools/fetch-vendor.sh first" >&2
  exit 1
fi

rm -rf "$STAGE"
mkdir -p "$STAGE/engine" "$STAGE/host" "$STAGE/ui"

cp "$ROOT"/build/pi_engine.exe "$ROOT"/build/*.dll "$STAGE/engine/"
# The host resolves the engine and the ui by walking up from its own
# directory, so the bundle mirrors the repository layout.
cp "$HOST_BIN"/PiForge.exe "$HOST_BIN"/PiForge.dll "$STAGE/host/"
cp "$HOST_BIN"/*.dll "$STAGE/host/" 2>/dev/null || true
rm -f "$STAGE"/host/*.pdb "$STAGE"/host/*.xml
cp -R "$ROOT/ui/." "$STAGE/ui/"

cat > "$STAGE/README.txt" <<EOF
PiForge $TAG - Windows x64

Run host\PiForge.exe. It asks for elevation once (hardware sensors) and
retires any stale PiForge or engine process on launch.

The interface starts with an unskippable self-check of roughly thirty
seconds: every line is a real measurement. Endless mode is on by default;
Abort or closing the window are the only ways to stop a run.

No network access is required or performed at runtime.
EOF

cd "$ROOT/dist"
rm -f "piforge-windows-x64-$TAG.zip"
powershell.exe -NoProfile -Command "Compress-Archive -Path 'piforge-windows-x64' -DestinationPath 'piforge-windows-x64-$TAG.zip' -Force"
echo "packaged: dist/piforge-windows-x64-$TAG.zip"
du -h "piforge-windows-x64-$TAG.zip"
