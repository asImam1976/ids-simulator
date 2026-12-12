# Installing IDS on Windows rig PCs

This guide covers the Windows installer, rig hardware checks and building the installer yourself.

## 1. Requirements

* 64-bit Windows 10 or 11, an OpenGL 3.3 graphics card with current drivers.
* A local network between driver stations and the instructor PC (UDP 9100 for control, 9200 for telemetry; TCP 9300 to a shared records server, if used).
* Wheel, pedals and shifter drivers from the manufacturer (Logitech G HUB, Thrustmaster, Fanatec, Moza, ...). IDS reads any DirectInput/XInput device through SDL2, with force feedback.
* No Visual C++ redistributable or other runtime is needed: the programs are self-contained.

## 2. Install

Run `IDS-Simulator-<version>-win64-setup.exe` as administrator and pick the install type:

| Install type | Programs | Use on |
|---|---|---|
| Driver station | `ids_viewer`, `ids_headless`, Road Studio | every rig PC |
| Instructor station | `ids_instructor`, `ids_records`, `ids_records_server`, Road Studio | instructor's PC (and the records PC) |
| Full | everything | one PC for demos and testing |

Everything goes into one folder (default `C:\IDS-Simulator`): the programs, `data\`, `docs\`, and the
`records\` and `sessions\` folders that the programs write to. The installer gives ordinary Windows
accounts write access to that folder, so trainees and instructors do not need administrator rights,
and Road Studio can add maps and lessons on a deployed station.

The installer also adds Windows Firewall rules for the three network programs (untick the component to skip),
Start-menu shortcuts under **IDS Simulator**, and a desktop shortcut for the station or instructor program.

Silent rollout to many rigs:

```
IDS-Simulator-0.1.2-win64-setup.exe /S /TYPE=station
IDS-Simulator-0.1.2-win64-setup.exe /S /TYPE=instructor /D=D:\IDS-Simulator
```

(`/D=` must be last.) Re-running a newer installer upgrades in place. Trainee records, session recordings
and the rig calibration file `data\devices\station.json` are kept.

Uninstall from **Settings > Apps** or the Start menu. Records and sessions are always kept; the data folder
is only deleted if you say Yes when asked.

## 3. Start-menu shortcuts

| Shortcut | What it runs |
|---|---|
| IDS Driver Station | `ids_viewer --devices data\devices\station.json` (windowed) |
| IDS Driver Station (full screen) | same, `--fullscreen` |
| Calibrate wheel and pedals | `ids_viewer --devices data\devices\station.json --calibrate`: guided set-up of the wheel, pedals, handbrake and gear lever (section 3a) |
| Wheel, pedals and shifter check | `ids_viewer --list-devices`: device GUIDs, axes and buttons, live raw values |
| IDS Network Station (no graphics) | `ids_headless --serve`: station controlled entirely by the instructor |
| IDS Shared Drive - join host | `ids_viewer --join <host> --slot <slot>`: this rig drives its slot in a shared world |
| IDS Shared Drive - host on this PC | `ids_headless --lesson data\lessons\<lesson>.json --serve`: runs the shared world with AI traffic |
| Edit shared drive settings | opens `shared_drive.txt` (host address, slot, lesson, reference drivers for empty slots) |
| IDS Driving in traffic (this PC) | one trainee on Kaduna roads among AI traffic and pedestrians |
| IDS Instructor Station | `ids_instructor` with a `--station` for every line of `stations.txt` |
| Edit instructor station list | opens `stations.txt` in Notepad |
| IDS Road Studio | `ids_roadstudio` |
| IDS Command Prompt | a console in the install folder, for `ids_records`, `ids_roadimport` and command-line options |

All shortcuts start in the install folder, so relative paths such as `data\lessons\...` work as in the
other guides. Each program opens a console window next to its main window; it shows log messages, which
are useful while qualifying hardware.

## 4. First run on a rig

1. Plug in the wheel, pedals and shifter, install the manufacturer driver, and set the wheel rotation in the
   manufacturer software (900° is the default in the IDS profile).
2. Start **Calibrate wheel and pedals**. Follow the instructions on screen: let go of everything, turn the
   wheel fully left and fully right, press each pedal fully down, pull the handbrake, and put the gear lever in
   each gear. Hold each one until the bar fills, then let go. Press **S** to skip anything the rig does not have
   (no clutch, no 6th gear, no handbrake). At the end press **Enter** to save. The result goes to
   `C:\IDS-Simulator\data\devices\station.json` (the old file is kept as `station.json.bak`). The wizard finds
   the right device and axis itself, works out pedals that read backwards, and handles separate USB pedals,
   shifters and handbrakes. It can also be opened while driving with **Shift+F1**.
3. If you prefer to edit the file by hand: start **Wheel, pedals and shifter check**, move each control and note
   which device GUID, axis number and button number changes (Ctrl+C stops it), then edit `station.json` in
   Notepad. Field meanings are in [INTERFACES.md](INTERFACES.md) §6.
4. Start **IDS Driver Station** and drive the move-off lesson. Check steering direction, pedal ranges
   (fully released must read 0), shifter gates and force feedback strength (`force_feedback.max_torque_nm`).
5. On the rig, start **IDS Driver Station** (or **IDS Network Station**). On the instructor PC, open
   **Edit instructor station list**, put each rig's IP address on its own line (`ipconfig` on the rig shows it),
   save, and start **IDS Instructor Station**; each rig gets a tab (see [INSTRUCTOR.md](INSTRUCTOR.md)).
   The list is kept on upgrade. If a rig does not appear, check that both PCs are on the same
   network profile and that the firewall rules exist (`wf.msc`, rules named "IDS ...").

**"Check the controls" warning.** If the driver station starts with the wheel at full lock or a pedal reading
pressed while nobody is touching them (for example `steer +450 deg  thr 100%  clutch 100%` and the car will not
move), the calibration file does not match the rig. A red banner says so: press **Shift+F1** and calibrate. The
file the installer copies in is for a single wheel with built-in pedals, so a rig with separate pedals, shifter or
handbrake always needs this step once.

**Shared driving** (several trainees in one world, see [MULTIDRIVER.md](MULTIDRIVER.md)): pick one PC as host
(any station, or the instructor PC with Full installed) and start **IDS Shared Drive - host on this PC** there.
On each rig, open **Edit shared drive settings**, set `host=` to the host's IPv4 address and `slot=` to 0, 1, 2, ...
(one per rig), then start **IDS Shared Drive - join host**. In the instructor's `stations.txt`, list the host once
per slot as `HOST:9100`, `HOST:9101`, and so on. The settings files are kept on upgrade.

Record what you test in `tools\compatibility_register.csv`.

## 5. Building the installer yourself

**On Windows with Visual Studio 2022** (Desktop development with C++, which includes CMake), Git and NSIS 3
(`winget install NSIS.NSIS`):

```
powershell -ExecutionPolicy Bypass -File packaging\windows\build_installer.ps1
```

This configures with the Visual Studio 2022 generator, builds Release, runs the three test suites, stages
the files with `cmake --install` and writes `dist\IDS-Simulator-<version>-win64-setup.exe`. raylib, raygui and
SDL2 are downloaded and built automatically (internet access to github.com is needed on the first build).

**On Linux** (cross-compile with MinGW-w64; Ubuntu: `apt install g++-mingw-w64-x86-64-posix nsis`):

```
bash packaging/windows/build_installer.sh
```

**On GitHub**: `.github/workflows/windows.yml` builds with MSVC on `windows-2022`, runs the tests and attaches
the installer as a workflow artifact on every push and pull request; a second job checks the MinGW cross build.

Build details: the C/C++ runtime is linked statically (`/MT` on MSVC, `-static` on MinGW), SDL2 2.30 is built as
a static library (option `IDS_FETCH_SDL2`, on by default on Windows) with its Direct3D renderer turned off
because only joystick and haptic support is used. The installer script is `packaging/windows/ids.nsi`.
