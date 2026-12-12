# Installing IDS on Ubuntu

This guide covers the Ubuntu packages, rig hardware checks and building the packages yourself. The
Windows installer is described in [WINDOWS_INSTALL.md](WINDOWS_INSTALL.md); both give the same programs
and the same station/instructor roles.

## 1. Requirements

* Ubuntu 24.04 LTS or later, 64-bit (packages for 22.04 can be built with the same script, see §5).
* An OpenGL 3.3 graphics driver. IDS uses X11; on a Wayland desktop it runs through XWayland automatically.
* A local network between driver stations and the instructor PC (UDP 9100 for control, 9200 for telemetry; TCP 9300 to a shared records server, if used).

## 2. Install

Download `ids-simulator-<version>-ubuntu24.04-amd64.tar.gz`, then:

```bash
tar xzf ids-simulator-0.1.2-ubuntu24.04-amd64.tar.gz
cd ids-simulator-0.1.2-ubuntu24.04-amd64
sudo ./install.sh station      # rig PC
sudo ./install.sh instructor   # instructor PC
sudo ./install.sh full         # both, for demos and testing on one PC
```

`install.sh` uses `apt`, so it pulls in SDL2 and the OpenGL/X11 libraries automatically. You can also install
the packages directly:

| Package | Contents |
|---|---|
| `ids-simulator-common` | data, guides, Road Studio, `ids_roadimport`, launchers, wheel udev rules, ufw profile |
| `ids-simulator-station` | `ids_viewer`, `ids_headless` and their menu entries |
| `ids-simulator-instructor` | `ids_instructor`, `ids_records`, `ids_records_server` and their menu entries |

```bash
sudo apt install ./ids-simulator-common_0.1.2_amd64.deb ./ids-simulator-station_0.1.2_amd64.deb
```

### Where things go

* Programs: `/opt/ids-simulator/bin`. Commands `ids_viewer`, `ids_headless`, `ids_instructor`, `ids_records`,
  `ids_roadimport` and `ids_roadstudio` in `/usr/bin` start them in the shared workspace.
* Workspace: `/var/lib/ids-simulator`, with `data/`, `records/`, `sessions/` and `stations.txt`. Every account on
  the PC can write there, so trainees and instructors do not need sudo, and Road Studio can add maps and
  lessons on a deployed station. Commands and paths in the other guides (`data/lessons/...`) are relative to it.
  Set `IDS_HOME=/some/folder` to use another workspace.

Upgrading (installing a newer bundle) refreshes the shipped data. Maps and lessons made on the PC, the rig
calibration `data/devices/station.json`, `stations.txt`, trainee records and sessions are kept.
`sudo apt remove ids-simulator-common` removes the programs and keeps the whole workspace;
`sudo apt purge ids-simulator-common` also removes the data folder, but trainee records and sessions are always kept.

## 3. Menu entries

Search the applications menu for **IDS**:

| Entry | What it runs |
|---|---|
| IDS Driver Station | `ids_viewer --devices data/devices/station.json` (windowed) |
| IDS Driver Station (full screen) | same, `--fullscreen` |
| IDS Wheel, pedals and shifter check | `ids_viewer --list-devices` in a terminal: device GUIDs, axes, buttons, live raw values |
| IDS Network Station (no graphics) | `ids_headless --serve` in a terminal |
| IDS Shared Drive - join host | `ids-shared join`: `ids_viewer --join <host> --slot <slot>` |
| IDS Shared Drive - host on this PC | `ids-shared host` in a terminal: runs the shared world with AI traffic |
| IDS Edit shared drive settings | opens `/var/lib/ids-simulator/shared_drive.txt` (host, slot, lesson) |
| IDS Driving in traffic (this PC) | one trainee on Kaduna roads among AI traffic and pedestrians |
| IDS Instructor Station | `ids_instructor` with a `--station` for every line of `stations.txt` |
| IDS Edit instructor station list | opens `/var/lib/ids-simulator/stations.txt` |
| IDS Road Studio | `ids_roadstudio` |

## 4. First run on a rig

1. Plug in the wheel, pedals and shifter. Most wheels work with the kernel's own drivers. For Logitech wheels,
   the `oversteer` app (`sudo apt install oversteer`) sets the rotation range (900° matches the IDS profile).
   Some Fanatec and Moza bases need the community `hid-fanatecff` or `moza-ff` kernel modules for force feedback.
2. The package's udev rule (`/usr/lib/udev/rules.d/70-ids-simulator-wheels.rules`) gives the logged-in user
   access to common wheel brands' raw HID nodes, which SDL2 uses for some force-feedback devices. Unplug and
   replug the wheel once after installing.
3. Run **IDS Wheel, pedals and shifter check**, move each control and note which device GUID, axis and button
   changes. Press Ctrl+C to stop.
4. Edit `/var/lib/ids-simulator/data/devices/station.json` with those numbers (field meanings in
   [INTERFACES.md](INTERFACES.md) §6). Leave `"device": ""` for a single-device setup.
5. Start **IDS Driver Station** and drive the move-off lesson. Check steering direction, pedal ranges, shifter
   gates and force feedback strength.
6. On the instructor PC, open **IDS Edit instructor station list**, put each rig's IP address (`hostname -I`
   on the rig) on its own line, and start **IDS Instructor Station** (see [INSTRUCTOR.md](INSTRUCTOR.md)).

**Shared driving** (see [MULTIDRIVER.md](MULTIDRIVER.md)): start **IDS Shared Drive - host on this PC** on one PC.
On each rig, set `host=` and `slot=` (0, 1, 2, ...) in **IDS Edit shared drive settings** and start
**IDS Shared Drive - join host**. List the host once per slot (`HOST:9100`, `HOST:9101`, ...) in the instructor's
`stations.txt`.

**Firewall.** Ubuntu's firewall (ufw) is off by default. If it is on (`sudo ufw status`), allow the simulator's
ports (UDP 9100-9115, one per shared-drive slot, 9200, and TCP 9300 for the records server) on every station, the host and the instructor PC with:

```bash
sudo ufw allow "IDS Simulator"
```

## 5. Building the packages yourself

```bash
sudo apt install build-essential cmake dpkg-dev libsdl2-dev libgl1-mesa-dev libx11-dev \
  libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev
bash packaging/linux/build_debs.sh
```

This builds Release, runs the three test suites, and writes the three `.deb` files and the
`ids-simulator-<version>-<release>-amd64.tar.gz` bundle to `dist/`. Packages are tied to the Ubuntu release
they were built on, so build on 22.04 to get 22.04 packages. `.github/workflows/linux-packages.yml` does this
on GitHub for 22.04 and 24.04, installs the result and runs a lesson as a check.
