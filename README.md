# IDS Engine: Indigenous Driving Simulator core

This is an original soft-body driving simulation engine for the NDA/NASST Indigenous Driving Simulator. It provides physics-based vehicle dynamics (a deformable node-beam chassis, Magic-Formula tyres with transient slip, suspension, steering with force feedback, and an engine, clutch, gearbox and brakes including air brakes). It also provides data-driven vehicle profiles and lessons, deterministic assessment and replay, instructor control, motion telemetry and a 3D driver station.

![Driver station, reverse parking lesson](docs/images/reverse_park_orbit.png)

* Design and spec coverage: [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)
* Interfaces (instructor commands, telemetry, schemas, calibration): [docs/INTERFACES.md](docs/INTERFACES.md)
* Instructor station and trainee records, session debrief with voice notes, class dashboard: [docs/INSTRUCTOR.md](docs/INSTRUCTOR.md)
* Scenario Editor: instructors place obstacles, mud and water, hazards, faults, traffic, weather and triggers on any map and save the scenario as a lesson, without code: [docs/SCENARIOS.md](docs/SCENARIOS.md)
* Windows installer, rig PC setup and building the installer: [docs/WINDOWS_INSTALL.md](docs/WINDOWS_INSTALL.md)
* Ubuntu packages (.deb) and rig PC setup on Linux: [docs/UBUNTU_INSTALL.md](docs/UBUNTU_INSTALL.md)
* macOS disk image (.dmg, Apple silicon and Intel), first-launch Gatekeeper step and Mac limits: [docs/MACOS_INSTALL.md](docs/MACOS_INSTALL.md)
* Real roads and the Road Studio (OpenStreetMap / OpenDRIVE / SRTM import, drawing roads, route lessons): [docs/ROADS.md](docs/ROADS.md)
* Shared driving: several driver stations in one world, AI traffic and pedestrians, interaction scoring: [docs/MULTIDRIVER.md](docs/MULTIDRIVER.md)
* Convoy driving: trainees and AI vehicles in one convoy behind an AI lead, scored on spacing, speed and position, instructor halt and move controls: [docs/CONVOY.md](docs/CONVOY.md)
* Traffic signals and road signs (import, Road Studio placement, AI compliance, red-light and STOP scoring): [docs/SIGNALS.md](docs/SIGNALS.md)
* Motion platform output (washout cueing, vendor-neutral UDP feed, off by default; what to ask for when a platform is bought): [docs/MOTION.md](docs/MOTION.md)
* Optional BeamNG.tech bridge (BeamNG.tech physics with IDS lessons, scoring and instructor station; needs your own BeamNG.tech licence): [docs/BEAMNG.md](docs/BEAMNG.md)
* Vehicle faults (tyre blowout, engine failure, stuck throttle, limp mode, brake failure, progressive brake fade) and the scoring of the trainee's response: [docs/FAULTS.md](docs/FAULTS.md)
* Recovery training: towing a broken-down vehicle with a rope or rigid bar, and winch self-recovery with anchors and a snatch block: [docs/RECOVERY.md](docs/RECOVERY.md)
* First Parade vehicle checks (six stages from FRSC-based guidance, pending unit MT standing orders): logbook, walk-round, fluids and fuel (WOFT), cab, start-up lamps and a walking-pace brake test. The trainee finds planted defects (low oil, cut tyre, coolant leak, flat battery, failed lamps, low fuel ...), tops up or reports them; defects left in the vehicle take effect on the road; fuel use and running dry: [docs/PREDRIVE.md](docs/PREDRIVE.md)
* Articulated trucks: tractor + semi-trailer, coupling and uncoupling, swept-path and reversing lessons: [docs/ARTICULATED.md](docs/ARTICULATED.md)
* Driving test mode: tests made of lessons, test conditions on the station, automatic PASS or FAIL, result sheets: [docs/DRIVING_TEST.md](docs/DRIVING_TEST.md)
* Road hazards: pedestrians stepping out, goats and cattle on the road, potholes and police checkpoints, with hazard-perception scoring: [docs/HAZARDS.md](docs/HAZARDS.md)
* Off-road terrain: sand, soft-ground sinkage, tyre pressure, water crossings (buoyancy, drag, bow wave, drowned engine, wet brakes): [docs/OFFROAD.md](docs/OFFROAD.md)
* Four-wheel drive: 2H / 4H / 4L selector (Hilux, Land Cruiser and F-550 based vehicles) and H4 / H4L / L4L (Prado), rear diff lock, scoring of 4WD left on sealed roads: [docs/FOURWD.md](docs/FOURWD.md)
* Seasons: Sahel dry-season sand, rainy-season mud and river floods from real river data and SRTM (Maiduguri/Ngadda river, Gubio, Yenagoa/Epie Creek maps): [docs/SEASONS.md](docs/SEASONS.md)
* Triple-screen monitors (true geometry with bezel compensation) and VR headsets through OpenXR: [docs/DISPLAYS.md](docs/DISPLAYS.md)
* Screen languages: English, Hausa, Yoruba and Igbo on the driver station (draft translations awaiting native review): [docs/LANGUAGES.md](docs/LANGUAGES.md)
* Updates from the release page or an offline USB/shared folder, with SHA-256 checks (`ids_update`): [docs/UPDATES.md](docs/UPDATES.md)
* Offline licences and the station register for sites without internet (`ids_licence`, off by default): [docs/LICENSING.md](docs/LICENSING.md)

## Build

You need CMake 3.16 or later and a C++17 compiler (Visual Studio 2022 on Windows, or GCC/Clang). SDL2 is optional but strongly recommended for wheels, pedals, shifters and force feedback. raylib is downloaded automatically at configure time.

**Windows installer:** `packaging\windows\build_installer.ps1` builds with Visual Studio 2022, runs the tests and writes `dist\IDS-Simulator-<version>-win64-setup.exe` (station or instructor install). See [docs/WINDOWS_INSTALL.md](docs/WINDOWS_INSTALL.md).

**Windows (Visual Studio 2022):** SDL2 is downloaded and built automatically when CMake cannot find it, so the vcpkg step below is optional.
```bat
vcpkg install sdl2:x64-windows
cmake -S . -B build -DCMAKE_TOOLCHAIN_FILE=%VCPKG_ROOT%/scripts/buildsystems/vcpkg.cmake
cmake --build build --config Release
build\Release\ids_tests.exe
```

**Ubuntu packages:** `bash packaging/linux/build_debs.sh` builds, runs the tests and writes station/instructor `.deb` packages plus a one-file bundle to `dist/`. See [docs/UBUNTU_INSTALL.md](docs/UBUNTU_INSTALL.md).

**macOS disk image:** `bash packaging/macos/build_dmg.sh` (on a Mac) builds for Apple silicon and Intel, runs the tests and writes the universal `dist/IDS-Simulator-<version>-macos-universal.dmg` with `IDS Simulator.app`. It is not notarised, so the first launch needs one confirmation. See [docs/MACOS_INSTALL.md](docs/MACOS_INSTALL.md).

**Linux:**
```bash
sudo apt install build-essential cmake libsdl2-dev libgl1-mesa-dev libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/ids_tests
```
To build without graphics (CI or servers), add `-DIDS_BUILD_VIEWER=OFF`.

## Run

Run all commands from the repository root, where the `data/` folder is.

```bash
# 3D driver station (keyboard, or a wheel through a calibration profile)
ids_viewer --lesson data/lessons/basic_hill_start.json
ids_viewer --lesson data/lessons/basic_moveoff_stop.json --devices data/devices/example_mixed_brand.json
ids_viewer --list-devices                # device GUIDs plus live raw axes, for calibration
ids_viewer --lesson data/lessons/basic_reverse_park.json --auto   # watch the reference driver
ids_viewer --lesson data/lessons/basic_moveoff_stop.json --quality low   # weaker PCs (see docs/GRAPHICS.md)
ids_viewer --lesson data/lessons/route_kaduna_unguwar_sarki.json --display data/display/triple_27in_45deg.json --camera 0   # three monitors
ids_viewer --lesson data/lessons/route_kaduna_unguwar_sarki.json --vr   # VR headset (docs/DISPLAYS.md)

# headless: acceptance run, report, recording, CSV telemetry
ids_headless --lesson data/lessons/intermediate_fault_response.json --auto --log --report out.json --record rec.json --csv telem.csv
ids_headless --replay rec.json           # re-simulates and verifies the score and state hash
ids_headless --validate-vehicle data/vehicles/toyota_hilux.json   # turning circle, braking, accel, grade hold

# networked station plus instructor console and telemetry monitor
ids_headless --lesson data/lessons/basic_moveoff_stop.json --auto --realtime --instructor-port 9100 --telemetry 127.0.0.1:9200
python3 tools/instructor.py fault brake_fade 0.4
python3 tools/telemetry_monitor.py --port 9200

# graphical instructor station (lessons, trainee, pause/e-stop, faults, penalties, live map and telemetry,
# replay with integrity check, trainee records with PDF/HTML/CSV export)
ids_viewer --lesson data/lessons/basic_moveoff_stop.json      # or: ids_headless --lesson ... --auto --serve
ids_instructor --instructor "Sgt Okafor"                      # add --station HOST for a station on another PC
ids_records history NA/12345                                  # the same records from the command line
ids_records dashboard NA/12345                                # progress over time, common faults, flags
# shared driving in traffic (see docs/MULTIDRIVER.md): one PC, or a host plus one driver station per slot
ids_viewer --lesson data/lessons/shared_kaduna_traffic.json            # you drive Station 1, reference drivers in the others
ids_headless --lesson data/lessons/shared_kaduna_traffic.json --serve  # host PC (UDP 9100 + slot)
ids_viewer --join 192.168.1.10 --slot 1                                # driver station for Station 2
ids_instructor --station 192.168.1.10:9100 --station 192.168.1.10:9101 # one tab per slot
# Road Studio: drop .osm/.xodr/.hgt files, draw roads, click routes, save lessons (no rebuild needed)
ids_roadstudio
# Scenario Editor: hazards, faults, traffic, weather and triggers on any map, saved as a lesson (docs/SCENARIOS.md)
ids_scenario
ids_scenario --check data/lessons/scenario_kaduna_dusk_brake_fade.json   # rebuild a saved scenario, list problems
# the same from the command line: OpenStreetMap or OpenDRIVE -> IDS map -> route lesson (see docs/ROADS.md)
python3 tools/fetch_osm.py --center LAT,LON --radius-km 2 --out data/maps/osm/area.osm
ids_roadimport map data/maps/osm/area.osm data/maps/area.json --data data
ids_roadimport route data/maps/area.json --from-geo LAT,LON --to-geo LAT,LON --lesson data/lessons/route_area.json --map-ref maps/area.json
```

Keyboard controls in the viewer: arrows or WASD to drive, Q/Shift for the clutch, 1–6/R/N for gears, F5–F8 for automatic P/R/N/D, Space for the handbrake, I for ignition, Enter for the starter, B for the seatbelt, `,` and `.` for the indicators, H for hazards, V for the headlights, X for main beam, F for fog lamps, ; (semicolon) for the wipers, and J/K/L to look at the mirrors. C cycles the camera, F2 shows the beam view, F3 pauses, F4 resets and F10 toggles the auto-driver. Every session is saved to `sessions/` as a replay plus a report.

## Contents

| | |
|---|---|
| Vehicles | Toyota Hilux 2.4D 6MT, Land Cruiser Prado 2.8D 6AT (4WD), Hiace H200 2.5D 5MT, Coaster 4.0D 5MT (rear duals), TATA LPT 1613 (air brakes, rear duals). All are **approximate** and need fleet confirmation. |
| Protected and tracked | Nigerian Army driver training (no weapons), all 18 of the Army's listed types: MRAPs (Ezugwu, Proforce Ara and Ara 2, CS/VP3 Bigfoot, Proforce Hulk, STREIT Typhoon), STREIT Spartan, Dongfeng Mengshi CSK141 (Camel), light APCs and light armoured vehicles (DICON Vanquisher, Proforce Viper, Otokar Cobra, Arquus Dagger), wheeled APCs (BTR-3U, MOWAG Piranha), VP1 Type 89 tracked APC and main battle tanks (T-72, VT-4, Vickers Mk 3); skid-steer track and soil model with pivot turns, driver's vision blocks and hatch-up view (`U`), rollover-risk, slope, descent and pivot scoring, off-road training area and five lessons. Figures are **PROVISIONAL** from public sources ([docs/ARMOURED.md](docs/ARMOURED.md)) |
| Graphics | Full 3D models generated from each vehicle profile (body, glass, lamps, arches, steering and spinning wheels, cab interior with working steering wheel and gauges), physically based paint and glass, sun shadows, sky reflections and haze; no third-party assets ([docs/GRAPHICS.md](docs/GRAPHICS.md)) |
| Displays | One monitor, three monitors with per-screen off-axis views and bezel compensation measured for the rig, or a VR headset through OpenXR (SteamVR, Meta Link, Mixed Reality) with head tracking, mirrors in the cab and head-turn mirror checks ([docs/DISPLAYS.md](docs/DISPLAYS.md)) |
| Real roads | Kaduna, Abuja (Wuse 2) and Lagos (Ikeja) town maps from OpenStreetMap with SRTM elevation, with four Kaduna, three Abuja and three Lagos route lessons, plus 31 more barracks-town and operation-area maps (26 with a route lesson); Road Studio and `ids_roadimport` for any other area ([docs/ROADS.md](docs/ROADS.md)) |
| Shared driving | Up to 16 trainees in one world (`ids_headless --serve` host, `ids_viewer --join` stations), AI cars, minibuses, tricycles and trucks plus pedestrians on the imported roads, scoring of following distance, giving way and pedestrian clearance, exact replay. Lessons `shared_kaduna_traffic` (4 stations) and `traffic_kaduna_unguwar_sarki` ([docs/MULTIDRIVER.md](docs/MULTIDRIVER.md)) |
| Convoy driving | Several trainees and AI vehicles in one convoy on the Kaduna roads behind an AI lead that sets the pace, makes halts and waits when contact is lost; scoring of spacing (closing up, dropping back, lost contact), convoy speed and position; instructor move-off, halt, speed and spacing controls. Lessons `convoy_kaduna_town_loop` (3 stations) and `convoy_kaduna_single` (PLACEHOLDER figures pending Army standing orders) ([docs/CONVOY.md](docs/CONVOY.md)) |
| Weather and light | Any time of day (Kaduna sun path), night with headlights, main beam and street lamps from map data, rain with wet grip, aquaplaning, spray and working wipers, fog and harmattan haze; set by lessons or live from the instructor station; AI traffic slows and lights up; scoring of lights, wipers and speed for the conditions ([docs/WEATHER.md](docs/WEATHER.md)) |
| Blackout and night vision | Blackout lights (no white light, markers and drive lamp), moonlight, night-vision goggles and the hatch-down night periscope with a generic image-intensifier look; light-discipline scoring on tactical lessons and two blackout lessons for the MRAP and tracked APC ([docs/BLACKOUT.md](docs/BLACKOUT.md)) |
| Signals and signs | Traffic signals, STOP, GIVE WAY, NO ENTRY, speed-limit signs and zebra crossings from OpenStreetMap / OpenDRIVE or placed in the Road Studio, drawn in FRSC style; AI traffic obeys them; red-light, amber, STOP and NO ENTRY faults scored; signal-failure drills for the instructor ([docs/SIGNALS.md](docs/SIGNALS.md)) |
| Lessons | Move-off and stop-line accuracy; 12 % hill start; reverse bay parking; loaded wet emergency stop; brake-fade, tyre-blowout, engine-failure and stuck-throttle fault responses; towing with a rope and a rigid bar and winch self-recovery up a muddy bank; night drive in rain and harmattan morning on the Kaduna routes with traffic; five off-road lessons for protected and tracked vehicles |
| Instructor | `ids_instructor`: multi-station control, live map and telemetry, fault injection, penalties and notes, automatic saving, verified replay review, trainee profiles, lesson progress and PDF/HTML/CSV records. `ids_records`: the same records from the command line. Instructor log-ins with roles, chief instructor sign-off, syllabus rules (prerequisites, pass criteria, level progression) and `ids_records_server` for several instructor PCs sharing one set of records. Trainee progress dashboards (score trend, common faults, needs-attention flags) and course reports for chief instructors as PDF and CSV. Driving test mode: a basic test and a Kaduna road test made of the syllabus lessons, driven under test conditions (no score on the trainee screen) and graded PASS or FAIL automatically, with result sheets ([docs/DRIVING_TEST.md](docs/DRIVING_TEST.md); criteria follow UK DVSA test marking and US Army go/no-go road test practice, **not yet confirmed** by the Nigerian Army) |
| Tests | `ids_tests` covers static loads, payload sag, all lessons with the reference driver, determinism and replay, crash deformation, calibration mapping, input-loss controlled stop, faults and air brakes. `ids_tests_instructor` covers the instructor protocol, chunked recording download, step replay and tamper detection, trainee records and exports, and UDP loopback. `ids_roadnet_tests` covers road import and routing. `ids_traffic_tests` covers the traffic lane graph, traffic flow and determinism, interaction scoring, collisions with traffic and pedestrians, a four-driver shared drive with exact replay, and the driver-station protocol over UDP loopback. `ids_weather_tests` covers the sun path, weather commands and presets, wetting and drying, wet grip and aquaplaning, AI traffic in a night storm, scoring of lights, wipers and speed for the conditions, exact replay with live weather changes, and street lamps from OpenStreetMap. `ids_controls_tests` covers signal and sign import, timing, scoring, AI and reference-driver compliance and Road Studio placement. `ids_armour_tests` covers the protected and tracked profiles, top speeds, pivot and skid steering, mud traction, rollover risk, slope and pivot rules, run-flat tyres and the off-road lessons. `ids_articulated_tests` covers the tractor + semi-trailer: static loads, coupling and its faults, jack-knife detection, the four heavy-vehicle lessons, replay and the station mirror. `ids_recovery_tests` covers the tyre blowout, engine failure with servo and steering loss, stuck throttle, limp mode, progressive brake fade, fault-response scoring, rope and bar towing with the steersman, towing faults, winch self-recovery, winch stall and the snatch block, anchor failure and exact replay. `ids_convoy_tests` covers convoy line-up, the AI lead and followers, contact keeping, spacing and speed scoring, halts, the debus point, instructor commands and exact replay. `ids_tests_reports` covers the trainee dashboards and course reports: trend, flags, cohort totals, lesson, fault and weekly tables, and the CSV and PDF exports. `ids_display_tests` covers the single and triple-screen geometry, bezel gaps and the display files. `ids_scenario_tests` covers the Scenario Editor: the item catalogue, template filling, saving and reopening, free and route drives with triggers (driven, with replay), the checks and the lesson `map_additions` block. `ids_drivetest_tests` covers the driving test mode: test files, fault classes, automatic grading and early fail, eligibility and retest waits, the records flow with abandon, level sign-off gating, reports and the records server. `ids_hazard_tests` covers sand and soft-ground sinkage, tyre pressure, fords (depth, buoyancy, drowned engine, bow wave, wet brakes), potholes, the pedestrian, goat, cattle and checkpoint hazards and their scoring, instructor hazards with exact replay, and the two hazard and off-road lessons with the reference driver. |
