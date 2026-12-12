# Installing IDS on macOS

The macOS build gives the same programs as the Windows installer ([WINDOWS_INSTALL.md](WINDOWS_INSTALL.md))
and the Ubuntu packages ([UBUNTU_INSTALL.md](UBUNTU_INSTALL.md)): driver station, instructor station,
Scenario Editor, Road Studio, network station and the command-line tools. It is meant for instructor
laptops, demonstrations and lesson authoring on a Mac. Rig PCs with wheels, motion platforms and VR
headsets should stay on Windows (see §6).

## 1. Requirements

* macOS 11 Big Sur or later, on Apple silicon (M1 and later) or Intel. The disk image is universal: one app runs natively on both.
* A local network between driver stations and the instructor computer (UDP 9100 for control, 9200 for
  telemetry; TCP 9300 to a shared records server, if used).

## 2. Install

1. Download `IDS-Simulator-<version>-macos-universal.dmg` from the release page.
2. Open it and drag **IDS Simulator** onto the **Applications** folder next to it.
3. Eject the disk image.

### First launch: "IDS Simulator Not Opened"

The app is not signed with an Apple Developer ID or notarised by Apple (that needs a paid Apple developer
account), so the first time you open it macOS says *"Apple could not verify "IDS Simulator" is free of
malware"*. This is expected. Click **Done**, never *Move to Bin*, and allow it once in one of the ways below.

Before you start: the app must be **copied into Applications** first. Do not open it from inside the disk
image window, because macOS then runs a read-only copy that it blocks every time. Drag it to the
Applications folder, wait for the copy to finish, then eject the disk image.

**Way 1: Terminal (works on every macOS version, recommended)**

1. Open **Terminal** (Applications > Utilities > Terminal).
2. Paste this line and press Return:

   ```bash
   xattr -cr "/Applications/IDS Simulator.app"
   ```

   If it says *No such file*, the app is not in Applications yet (see above). If it says *Permission
   denied*, run it again with `sudo` in front and type your Mac password (nothing shows while you type).
3. Check that the download flag is gone; this must print nothing:

   ```bash
   xattr -lr "/Applications/IDS Simulator.app" | grep quarantine
   ```

4. Double-click **IDS Simulator** in Applications. It opens without the warning from now on.

**Way 2: System Settings (macOS 15 Sequoia and later)**

1. Double-click **IDS Simulator** in Applications. macOS blocks it; click **Done**.
2. Within the next hour, open **System Settings > Privacy & Security** and scroll all the way **down** to the
   **Security** section (below the list of Location Services, Contacts, Full Disk Access and so on).
3. Next to *"IDS Simulator" was blocked to protect your Mac*, click **Open Anyway**. Double-click the app
   again, click **Open Anyway** in the new warning and enter your password.

**Way 2 on macOS 14 Sonoma and earlier:** in Applications, Control-click (or right-click) **IDS Simulator**,
choose **Open**, then click **Open** in the warning.

macOS remembers the choice, so later launches open normally. A newer version copied over the old one has to
be allowed once more.

**Still blocked?** Run these two lines and send the output to whoever supports the simulator:

```bash
xattr -lr "/Applications/IDS Simulator.app" | grep -c quarantine
codesign --verify --deep --strict --verbose=2 "/Applications/IDS Simulator.app"
```

The first should print `0` and the second *valid on disk* and *satisfies its Designated Requirement*.

### Other permission prompts

* **Local network** (macOS 15 and later): allow it, or the driver and instructor stations cannot find each other.
* **Microphone**: asked when the instructor first records a debrief voice note.
* **Terminal**: the network station and the shared-drive host open in a Terminal window.

## 3. Starting the programs

Double-click **IDS Simulator**. A list asks which program to start; pick one and click **Start**. Open the
app again to start another program at the same time (for example the instructor station and the Scenario
Editor).

| Choice | What it runs |
|---|---|
| Driver Station | `ids_viewer --devices data/devices/station.json` (windowed) |
| Driver Station (full screen / low graphics / triple screen) | same, with `--fullscreen`, `--quality low` or `--display data/display/triple_27in_45deg.json` |
| Driving in traffic / Night drive in rain (this Mac) | the Kaduna traffic and night-rain lessons |
| Shared Drive - join host / host on this Mac | as `ids-shared join` / `host` on Ubuntu, settings in `shared_drive.txt` |
| Instructor Station | `ids_instructor` with every station in `stations.txt` |
| Scenario Editor, Road Studio | `ids_scenario`, `ids_roadstudio` |
| Wheel, pedals and shifter check | `ids_viewer --list-devices`, shown in a dialog |
| Network Station (no graphics) | `ids_headless --serve` in a Terminal window |
| Check for updates, Station ID and licence | `ids_update check`, `ids_licence status` |
| Edit instructor station list / shared drive settings / triple-screen measurements | opens the file in TextEdit |
| Open the IDS folder | the workspace in Finder |

A choice can also be given directly, which is handy for a Dock or login item script:

```bash
open -a "IDS Simulator" --args instructor     # also: viewer, fullscreen, low, triple, traffic, night,
                                              # join, host, scenario, roadstudio, network, folder
```

### Command line

Every program can be run from Terminal through the launcher, which starts it in the workspace:

```bash
L="/Applications/IDS Simulator.app/Contents/Resources/ids-launch"
"$L" ids_headless --lesson data/lessons/basic_moveoff_stop.json --auto
"$L" ids_records --help
```

## 4. Where things go

* Programs: inside the app, `IDS Simulator.app/Contents/Resources/bin`.
* Workspace: `/Users/Shared/IDS-Simulator`, with `data/`, `records/`, `sessions/`, `stations.txt` and
  `shared_drive.txt`. Every account on the Mac can write there, so trainees and instructors share records,
  and Road Studio can add maps and lessons. Paths in the other guides (`data/lessons/...`) are relative to
  it. Set `IDS_HOME=/some/folder` to use another workspace. Program output is logged to `launch.log` there.
* Offline licence files: `data/licence` in the workspace, or `/Library/Application Support/IDS-Simulator/licence`.

A newer version of the app refreshes the shipped data the first time it runs. Maps and lessons made on the
Mac, the rig calibration `data/devices/station.json`, `stations.txt`, trainee records and sessions are kept.
To uninstall, drag the app to the Bin; delete `/Users/Shared/IDS-Simulator` as well only if you no longer
need the records.

## 5. Updates

`ids_update check` (or **Check for updates** in the list) looks for a newer `.dmg` in the configured
offline folder or on the GitHub release page and verifies its SHA-256. It never installs by itself:
`ids_update install` downloads and checks the disk image, then you open it and drag the new app over the
old one ([UPDATES.md](UPDATES.md)).

## 6. What is different on macOS

* **VR headsets are not supported.** There is no OpenXR runtime for OpenGL programs on macOS, so the viewer
  is built without VR (`--vr` reports that it is not available). Use triple screens or a Windows rig.
* **Wheels, pedals and shifters** go through SDL2 like on the other systems, and Logitech, Thrustmaster and
  Fanatec wheels usually show up. Force feedback on macOS depends on the wheel's own driver and is much less
  reliable than on Windows; many wheels give no force feedback at all. Check each device with **Wheel,
  pedals and shifter check** before relying on it.
* **Motion platforms**: the UDP motion feed works, but most platform vendors' own software is Windows only.
* **BeamNG.tech** runs only on Windows; the bridge can still reach a BeamNG.tech PC over the network.
* **OpenGL** is deprecated on macOS but still works on all supported versions, on Apple silicon through
  Apple's own translation layer. Expect lower frame rates than a gaming PC on the highest quality setting;
  use the low-graphics choice on older Macs.
* Not yet tested on real Mac hardware with a wheel; CI builds and runs the test suites and a headless lesson
  on Apple silicon and under Rosetta (Intel code) on every change.

## 7. Building the disk image yourself

On a Mac with the Xcode command line tools (`xcode-select --install`) and CMake (`brew install cmake`):

```bash
bash packaging/macos/build_dmg.sh                 # universal (arm64 + x86_64), runs the tests
ARCHS=arm64 SKIP_TESTS=1 bash packaging/macos/build_dmg.sh   # quicker, Apple silicon only
```

The disk image lands in `dist/`. CI (`.github/workflows/macos.yml`) does the same on every push and attaches
the disk image and `SHA256SUMS-macos.txt` to the release for a `v*` tag.
