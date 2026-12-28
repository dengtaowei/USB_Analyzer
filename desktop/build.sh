#!/usr/bin/env bash
set -euo pipefail
src=$(cd "$(dirname "$0")" && pwd)
out=${BUILD_DIR:-"$src/../build/qt-linux"}
mkdir -p "$out"
cd "$out"
"${QMAKE:-qmake}" "$src/UsbScope.pro" "$@"
make -j"${JOBS:-$(nproc)}"
printf '%s\n' "$PWD/bin/UsbScope"
