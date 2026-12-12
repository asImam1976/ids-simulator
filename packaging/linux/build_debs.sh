#!/usr/bin/env bash
# Build the Ubuntu/Debian packages and a one-file bundle.
#   bash packaging/linux/build_debs.sh
# Needs: build-essential cmake dpkg-dev libsdl2-dev libgl1-mesa-dev libx11-dev libxrandr-dev
#        libxinerama-dev libxcursor-dev libxi-dev
# Output (dist/):
#   ids-simulator-common_<v>_amd64.deb      data, guides, Road Studio, ids_roadimport, launchers, udev, ufw
#   ids-simulator-station_<v>_amd64.deb     ids_viewer + ids_headless (rig PCs)
#   ids-simulator-instructor_<v>_amd64.deb  ids_instructor + ids_records + ids_records_server
#   ids-simulator-<v>-<distro>-amd64.tar.gz all three + install.sh (sudo ./install.sh station|instructor|full)
# Packages are built against the distribution they are built on (24.04 -> 24.04 and later).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
PKG="$ROOT/packaging/linux"
BUILD="${BUILD:-$ROOT/build-linux-pkg}"
VERSION="$(sed -n 's/^project(IDSEngine VERSION \([0-9.]*\).*/\1/p' "$ROOT/CMakeLists.txt")"
ARCH="$(dpkg --print-architecture)"
DISTRO="$( . /etc/os-release; echo "${ID}${VERSION_ID}")"
OUT="$ROOT/dist"
mkdir -p "$OUT"

cmake -S "$ROOT" -B "$BUILD" -DCMAKE_BUILD_TYPE=Release -DIDS_INSTALL_BINDIR=bin
cmake --build "$BUILD" -j"$(nproc)"
if [ "${SKIP_TESTS:-0}" != 1 ]; then ctest --test-dir "$BUILD" --output-on-failure; fi

STAGE="$BUILD/debstage"
rm -rf "$STAGE"
for c in core station instructor roadtools; do
  cmake --install "$BUILD" --prefix "$STAGE/$c" --component "$c" --strip
done

# raylib's GLFW loads OpenGL and the X11 libraries at run time, so dpkg-shlibdeps cannot see them.
GLDEPS="libgl1, libx11-6, libxrandr2, libxinerama1, libxcursor1, libxi6"

shlibs() {  # runtime library dependencies of the given executables, as a Depends: string
  local tmp; tmp="$(mktemp -d)"; mkdir -p "$tmp/debian"
  printf 'Source: ids\n\nPackage: ids\nArchitecture: any\n' > "$tmp/debian/control"
  (cd "$tmp" && dpkg-shlibdeps -O "$@" 2>/dev/null | sed -n 's/^shlibs:Depends=//p')
  rm -rf "$tmp"
}

control() {  # name, depends, description-short, description-long
  cat <<EOF
Package: $1
Version: $VERSION
Architecture: $ARCH
Maintainer: IDS Simulator project <ids-simulator@localhost>
Section: education
Priority: optional
Depends: $2
Description: $3
$(echo "$4" | fold -s -w 78 | sed 's/^/ /')
EOF
}

# ---- common ----
C="$STAGE/pkg-common"; mkdir -p "$C/DEBIAN" "$C/opt/ids-simulator/bin" "$C/usr/bin" \
  "$C/usr/share/applications" "$C/usr/share/icons/hicolor/scalable/apps" "$C/usr/lib/udev/rules.d" \
  "$C/etc/ufw/applications.d" "$C/usr/share/doc/ids-simulator-common"
cp -a "$STAGE/core/data" "$STAGE/core/docs" "$STAGE/core/README.md" "$C/opt/ids-simulator/"
cp -a "$STAGE/roadtools/bin/." "$C/opt/ids-simulator/bin/"
cp -a "$STAGE/core/bin/." "$C/opt/ids-simulator/bin/"   # ids_update, ids_licence
cp -a "$STAGE/roadtools/tools" "$C/opt/ids-simulator/"
install -m755 "$PKG/ids-launch" "$C/opt/ids-simulator/ids-launch"
install -m755 "$PKG/ids-instructor-start" "$C/usr/bin/ids-instructor-start"
install -m644 "$PKG/stations.txt" "$C/opt/ids-simulator/stations.txt.default"
install -m644 "$PKG/shared_drive.txt" "$C/opt/ids-simulator/shared_drive.txt.default"
install -m755 "$PKG/ids-shared" "$C/usr/bin/ids-shared"
for p in ids_viewer ids_headless ids_instructor ids_records ids_records_server ids_roadimport ids_roadstudio ids_scenario ids_update ids_licence; do
  ln -s ../../opt/ids-simulator/ids-launch "$C/usr/bin/$p"
done
install -m644 "$PKG/ids-simulator.svg" "$C/usr/share/icons/hicolor/scalable/apps/"
install -m644 "$PKG/desktop/ids-road-studio.desktop" "$C/usr/share/applications/"
install -m644 "$PKG/70-ids-simulator-wheels.rules" "$C/usr/lib/udev/rules.d/"
install -m644 "$PKG/ufw-ids-simulator" "$C/etc/ufw/applications.d/ids-simulator"
echo /etc/ufw/applications.d/ids-simulator > "$C/DEBIAN/conffiles"
install -m755 "$PKG/postinst" "$PKG/postrm" "$C/DEBIAN/"
control ids-simulator-common "$(shlibs "$C"/opt/ids-simulator/bin/*), $GLDEPS, udev" \
  "IDS driving simulator - shared data, guides and road tools" \
  "Vehicles, lessons, Kaduna roads and elevation, device profiles, screen languages and guides for the Indigenous Driving Simulator, plus Road Studio and ids_roadimport, ids_update (update check) and ids_licence (offline licences), launchers, wheel udev rules and a ufw profile. Install ids-simulator-station on rig PCs and ids-simulator-instructor on the instructor PC." \
  > "$C/DEBIAN/control"

role() {  # package, description-short, description-long, component, desktop files...
  local name="$1" short="$2" long="$3" comp="$4"; shift 4
  local D="$STAGE/pkg-$comp"; mkdir -p "$D/DEBIAN" "$D/opt/ids-simulator/bin" "$D/usr/share/applications"
  cp -a "$STAGE/$comp/bin/." "$D/opt/ids-simulator/bin/"
  for f in "$@"; do install -m644 "$PKG/desktop/$f.desktop" "$D/usr/share/applications/"; done
  control "$name" "ids-simulator-common (= $VERSION), $(shlibs "$D"/opt/ids-simulator/bin/*), $GLDEPS" "$short" "$long" > "$D/DEBIAN/control"
  dpkg-deb --root-owner-group --build -Zxz "$D" "$OUT/${name}_${VERSION}_${ARCH}.deb"
}

dpkg-deb --root-owner-group --build -Zxz "$C" "$OUT/ids-simulator-common_${VERSION}_${ARCH}.deb"
role ids-simulator-station "IDS driving simulator - driver station" \
  "ids_viewer (driver's 3D view, mirrors, dashboard, wheel/pedal/shifter input with force feedback through SDL2) and ids_headless (network station without graphics). Install on every rig PC." \
  station ids-driver-station ids-driver-station-fullscreen ids-driver-station-low ids-calibrate ids-device-check ids-network-station \
  ids-shared-join ids-shared-host ids-edit-shared ids-traffic-drive ids-night-rain-drive
role ids-simulator-instructor "IDS driving simulator - instructor station" \
  "ids_instructor (watch and control several driver stations, replay, assessment), ids_scenario (Scenario Editor: hazards, faults, traffic, weather and triggers on any map, saved as lessons), ids_records (trainee records with PDF/HTML/CSV export) and ids_records_server (shared records for several instructor stations)." \
  instructor ids-instructor-station ids-edit-stations ids-scenario-editor

# ---- bundle ----
B="$STAGE/ids-simulator-$VERSION-$DISTRO-$ARCH"; rm -rf "$B"; mkdir -p "$B"
cp "$OUT"/ids-simulator-{common,station,instructor}_"${VERSION}_${ARCH}".deb "$B/"
install -m755 "$PKG/install.sh" "$B/install.sh"
cp "$ROOT/docs/UBUNTU_INSTALL.md" "$B/"
tar -C "$STAGE" -czf "$OUT/ids-simulator-$VERSION-$DISTRO-$ARCH.tar.gz" "$(basename "$B")"
ls -la "$OUT"
