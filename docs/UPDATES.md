# Updates: checking the release page, and offline update folders

Stations can find out when a newer IDS Simulator is published, download it, and install it. All of
it is optional and works without internet: a PC that cannot reach GitHub just reports "offline".
**Nothing installs by itself**; someone runs `ids_update install` (or the installer) on purpose.

## Where updates come from

1. **The GitHub release page** of the project (`github.com/asImam1976/ids-simulator/releases`).
   Only releases that carry a file for this kind of PC count, so a tag published with no files
   (or still being built) is never offered, and the newest such release wins.
   Each release built from a `v*` tag carries the Windows installer, the Ubuntu bundles and `.deb`
   packages, and `SHA256SUMS-*.txt` files listing their SHA-256 checksums.
2. **An offline update folder**: a USB stick, or a shared folder on the instructor PC, holding
   installers that were downloaded once on a PC with internet. This is how barracks without
   internet update.

Every file is checked against its SHA-256 before it is installed: the checksum GitHub publishes for
the release file, the release's `SHA256SUMS-*.txt`, or the `<file>.sha256` written next to a
downloaded installer. A file whose checksum is missing is refused unless `--allow-unverified` is
given; a file whose checksum does not match is deleted.

## Commands

```
ids_update                         # check: offline folder first, then the release page
ids_update download --to E:\ids    # newest installer for this PC + its .sha256, for a USB stick
ids_update install                 # check, download, verify, then start the installer
ids_update install --from E:\ids   # install from the USB stick / shared folder
ids_update status                  # result of the last check
```

On Windows `install` starts the installer silently with the same install type the PC has now
(driver station, instructor station or full) into the same folder; Windows asks for administrator
rights. Close the simulator programs first. On Ubuntu `install` runs `apt-get install` for a
`.deb` (as root), or downloads and verifies the bundle and tells you to run its `install.sh`.

`--platform windows | macos | ubuntu22.04 | ubuntu24.04 | deb-station | deb-instructor` picks files for
another kind of PC, e.g. to fill a USB stick for Ubuntu rigs from a Windows PC.

The Start menu has **Check for updates** (Windows installer).

## Barracks without internet

On a PC with internet (an office PC, or the instructor PC when it is online):

```
ids_update download --to E:\ids-updates                       # Windows installer
ids_update download --to E:\ids-updates --platform ubuntu24.04   # and/or the Ubuntu bundle
```

Then on each station: `ids_update install --from E:\ids-updates`. Or copy the folder to a share on
the instructor PC and set it as the station's offline folder (below), so `ids_update` and the
instructor station find new versions there by themselves.

## Settings: data/update.json

Without the file, the defaults apply. Copy `data/update.example.json` to `data/update.json` to
change them (the installer never overwrites `update.json`):

| Setting | Default | Meaning |
|---|---|---|
| `enabled` | `true` | the instructor station checks at start (at most once per interval) |
| `repo` | `asImam1976/ids-simulator` | GitHub repository whose releases are checked |
| `check_interval_hours` | `24` | how often the instructor station checks |
| `allow_prerelease` | `false` | also offer releases marked as pre-release |
| `offline_folder` | empty | USB path or share (e.g. `\\\\INSTRUCTOR\\ids-updates`) checked first |
| `timeout_s` | `6` | how long to wait for the release page |

## Instructor station

When the check is due, the instructor station runs it in the background at start. If a newer
version exists it shows **Update x.y.z available** in the status bar; nothing else changes. With no
internet it shows nothing. The result is kept in `%LOCALAPPDATA%\IDS-Simulator\update_status.json`
(Windows) or `~/.local/state/ids-simulator/update_status.json` (Ubuntu).

## Notes

* Version numbers come from CMake's project version: bump `project(IDSEngine VERSION ...)` in
  `CMakeLists.txt` with each release tag, or stations will keep offering the same release.
* The checksums protect against broken or swapped downloads. They come from the same GitHub
  release, so they do not protect against someone who controls the GitHub account itself; keep
  that account secured with two-factor sign-in.
* Ubuntu uses `curl` for downloads (installed on Ubuntu by default); Windows uses WinHTTP and the
  PC's proxy settings.
