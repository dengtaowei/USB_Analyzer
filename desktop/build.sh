#!/usr/bin/env bash
set -euo pipefail
src=$(cd "$(dirname "$0")" && pwd)
out=${BUILD_DIR:-"$src/../build/qt-linux"}
mkdir -p "$out"
cd "$out"
"${QMAKE:-qmake}" "$src/UsbScope.pro" "$@"
make -j"${JOBS:-$(nproc)}"
"${QMAKE:-qmake}" -o Makefile.engine "$src/UsbScopeEngine.pro" "$@"
make -f Makefile.engine -j"${JOBS:-$(nproc)}"
printf '%s\n' "$PWD/bin/UsbScopeEngine"
printf '%s\n' "$PWD/bin/UsbScope"
