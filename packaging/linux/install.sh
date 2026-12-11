#!/bin/sh
# Install the IDS simulator on Ubuntu from this folder:
#   sudo ./install.sh station      rig PC (driver station)
#   sudo ./install.sh instructor   instructor PC
#   sudo ./install.sh full         both, for demos and testing on one PC
set -e
cd "$(dirname "$0")"
role="${1:-}"
case "$role" in
  station)    pkgs="./ids-simulator-common_*.deb ./ids-simulator-station_*.deb" ;;
  instructor) pkgs="./ids-simulator-common_*.deb ./ids-simulator-instructor_*.deb" ;;
  full)       pkgs="./ids-simulator-common_*.deb ./ids-simulator-station_*.deb ./ids-simulator-instructor_*.deb" ;;
  *) echo "usage: sudo $0 station|instructor|full"; exit 2 ;;
esac
[ "$(id -u)" = 0 ] || { echo "run with sudo"; exit 1; }
apt-get update -qq || true
# shellcheck disable=SC2086
apt-get install -y $pkgs
echo
echo "Installed ($role). Start it from the applications menu (search 'IDS')."
echo "Workspace with data, records and sessions: /var/lib/ids-simulator"
command -v ufw >/dev/null && ufw status | grep -q "Status: active" && \
  echo "ufw is active: allow station/instructor traffic with  sudo ufw allow 'IDS Simulator'"
exit 0
