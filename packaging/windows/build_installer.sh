#!/usr/bin/env bash
# Cross-build the Windows installer on Linux (Ubuntu: apt install g++-mingw-w64-x86-64-posix nsis).
# Output: dist/IDS-Simulator-<version>-win64-setup.exe
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
BUILD="${BUILD:-$ROOT/build-win64}"
STAGE="$BUILD/stage"
VERSION="$(sed -n 's/^project(IDSEngine VERSION \([0-9.]*\).*/\1/p' "$ROOT/CMakeLists.txt")"
cmake -S "$ROOT" -B "$BUILD" -DCMAKE_TOOLCHAIN_FILE="$ROOT/cmake/mingw-w64-x86_64.cmake" \
      -DCMAKE_BUILD_TYPE=Release -DIDS_BUILD_TESTS=ON
cmake --build "$BUILD" -j"$(nproc)"
rm -rf "$STAGE"
cmake --install "$BUILD" --prefix "$STAGE" --strip
mkdir -p "$ROOT/dist"
makensis -V2 -DVERSION="$VERSION" -DSTAGE="$STAGE" \
         -DOUTFILE="$ROOT/dist/IDS-Simulator-$VERSION-win64-setup.exe" "$ROOT/packaging/windows/ids.nsi"
echo "Installer: $ROOT/dist/IDS-Simulator-$VERSION-win64-setup.exe"
