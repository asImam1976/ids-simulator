#!/usr/bin/env bash
# Build the macOS disk image (run on a Mac with Xcode command line tools and CMake).
#   bash packaging/macos/build_dmg.sh
# Builds the simulator twice (Apple silicon arm64 and Intel x86_64), joins the programs into
# universal binaries with lipo, wraps them in "IDS Simulator.app" and puts that in
#   dist/IDS-Simulator-<version>-macos-universal.dmg
# The app is ad-hoc signed only (no Apple developer ID), so macOS asks the user to confirm the
# first launch (docs/MACOS_INSTALL.md).
# Environment: ARCHS="arm64 x86_64" (default; one arch gives a thin app named -macos-<arch>.dmg),
#              SKIP_TESTS=1, BUILD_ROOT=build-macos
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PKG="$ROOT/packaging/macos"
VERSION="$(sed -n 's/^project(IDSEngine VERSION \([0-9.]*\).*/\1/p' "$ROOT/CMakeLists.txt")"
ARCHS="${ARCHS:-arm64 x86_64}"
BUILD_ROOT="${BUILD_ROOT:-$ROOT/build-macos}"
OUT="$ROOT/dist"
NATIVE="$(uname -m)"
JOBS="$(sysctl -n hw.ncpu)"
mkdir -p "$OUT"

for arch in $ARCHS; do
  B="$BUILD_ROOT/$arch"
  tests=OFF; [ "$arch" = "$NATIVE" ] && [ "${SKIP_TESTS:-0}" != 1 ] && tests=ON
  cmake -S "$ROOT" -B "$B" -DCMAKE_BUILD_TYPE=Release -DIDS_INSTALL_BINDIR=bin \
    -DCMAKE_OSX_ARCHITECTURES="$arch" -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0 -DIDS_BUILD_TESTS=$tests
  cmake --build "$B" -j"$JOBS"
  [ $tests = ON ] && ctest --test-dir "$B" --output-on-failure
  rm -rf "$B/stage"
  cmake --install "$B" --prefix "$B/stage" --strip
done

APP_NAME="IDS Simulator"
STAGE="$BUILD_ROOT/dmg"
APP="$STAGE/$APP_NAME.app"
rm -rf "$STAGE"; mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources/bin" "$APP/Contents/Resources/share"
set -- $ARCHS
FIRST="$BUILD_ROOT/$1/stage"

# programs: one universal binary per program (lipo of every arch built)
for f in "$FIRST"/bin/*; do
  n="$(basename "$f")"
  parts=(); for arch in $ARCHS; do parts+=("$BUILD_ROOT/$arch/stage/bin/$n"); done
  if [ ${#parts[@]} -gt 1 ]; then lipo -create "${parts[@]}" -output "$APP/Contents/Resources/bin/$n"
  else cp "$f" "$APP/Contents/Resources/bin/$n"; fi
  chmod 755 "$APP/Contents/Resources/bin/$n"
done
lipo -info "$APP/Contents/Resources/bin/"*

# data, guides and road tools (shared by both architectures)
cp -R "$FIRST/data" "$FIRST/docs" "$FIRST/README.md" "$APP/Contents/Resources/share/"
[ -d "$FIRST/tools" ] && cp -R "$FIRST/tools" "$APP/Contents/Resources/share/"
cp "$ROOT/packaging/linux/stations.txt" "$APP/Contents/Resources/share/stations.txt.default"
cp "$ROOT/packaging/linux/shared_drive.txt" "$APP/Contents/Resources/share/shared_drive.txt.default"
echo "$VERSION" > "$APP/Contents/Resources/share/VERSION"
install -m755 "$PKG/ids-launch" "$APP/Contents/Resources/ids-launch"
install -m755 "$PKG/IDS Simulator" "$APP/Contents/MacOS/$APP_NAME"
sed "s/@VERSION@/$VERSION/g" "$PKG/Info.plist.in" > "$APP/Contents/Info.plist"
printf 'APPL????' > "$APP/Contents/PkgInfo"

# icon from the Ubuntu SVG (Quick Look renders SVG); the app still works without one
ICON_TMP="$BUILD_ROOT/icon"; rm -rf "$ICON_TMP"; mkdir -p "$ICON_TMP/ids.iconset"
if qlmanage -t -s 1024 -o "$ICON_TMP" "$ROOT/packaging/linux/ids-simulator.svg" >/dev/null 2>&1 && [ -f "$ICON_TMP/ids-simulator.svg.png" ]; then
  for s in 16 32 128 256 512; do
    sips -z $s $s "$ICON_TMP/ids-simulator.svg.png" --out "$ICON_TMP/ids.iconset/icon_${s}x${s}.png" >/dev/null
    sips -z $((s * 2)) $((s * 2)) "$ICON_TMP/ids-simulator.svg.png" --out "$ICON_TMP/ids.iconset/icon_${s}x${s}@2x.png" >/dev/null
  done
  iconutil -c icns "$ICON_TMP/ids.iconset" -o "$APP/Contents/Resources/ids.icns" || echo "warning: no app icon"
else
  echo "warning: could not render the icon; the app gets the default icon"
fi

# ad-hoc signature: Apple silicon refuses to run unsigned code, and lipo/strip drop the linker's own
# signature. Sign the inner programs first, then the bundle.
for f in "$APP/Contents/Resources/bin/"*; do codesign --force --sign - --timestamp=none "$f"; done
codesign --force --sign - --timestamp=none "$APP"
codesign --verify --deep --strict --verbose=2 "$APP"

# disk image: the app, a link to /Applications and the install guide
cp "$ROOT/docs/MACOS_INSTALL.md" "$STAGE/READ ME FIRST - how to open the app.txt"
ln -s /Applications "$STAGE/Applications"
if [ "$(echo $ARCHS | wc -w | tr -d ' ')" -gt 1 ]; then suffix=universal; else suffix="$ARCHS"; fi
DMG="$OUT/IDS-Simulator-$VERSION-macos-$suffix.dmg"
rm -f "$DMG"
# hdiutil sometimes fails with "Resource busy" on build machines: try a few times
for i in 1 2 3 4 5; do
  hdiutil create -volname "IDS Simulator $VERSION" -srcfolder "$STAGE" -fs HFS+ -format UDZO -imagekey zlib-level=9 -ov "$DMG" && break
  [ $i = 5 ] && exit 1
  sleep $((i * 5))
done
ls -la "$OUT"
