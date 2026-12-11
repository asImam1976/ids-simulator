# IDS Engine: architecture and design

The IDS Engine is the simulation core for the Indigenous Driving Simulator (IDS). This document covers the NDA/NASST *Technical and interoperability specification*. It explains how the engine is built, which parts of the specification it covers, and what is left to do.

It is an original engine, written for this project. It follows the same general approach as current soft-body simulators: the vehicle is a deformable node-beam structure, the tyres follow a physical model, and the time step is fixed and high. It contains no code, assets, names or data from BeamNG or any other product.

---

## 1. Design goals (derived from the specification)

| Spec requirement | Engine design decision |
|---|---|
| Vendor-neutral, replaceable simulation software (§ intro, §3) | Engine is a plain C++17 library (`idscore`) with no third-party dependencies. Rendering and device backends live in separate apps. |
| Separate device integration from the simulation interface (§3) | The simulation only consumes `DriverInputs`. Devices are mapped through `CalibrationProfile` files (per station). The vehicle model never sees a device. |
| Interchangeable controls, mixed brands, hardware substitution (§2, §4.2) | Calibration profiles bind each logical control (steering, throttle, brake, clutch, handbrake, H-pattern gears, buttons) to *any* device GUID and axis or button. Swapping a wheelbase means editing or choosing a profile. Lessons, vehicles and scoring stay the same. |
| Vehicle profiles per training level (§1) | Vehicles are JSON data: dimensions, mass/CG, axles, tyres, suspension, steering, engine, gearbox, brakes, driver eye point, mirrors, and reference values for fidelity checks. |
| Repeatable assessment, identical inputs score identically (§4.5) | Fixed 2 kHz physics step and 100 Hz control/scoring step. Single-threaded and deterministic. No wall clock inside the simulation. Strict floating point (`/fp:precise`, `-ffp-contract=off`). Recordings store inputs and instructor commands by tick and re-simulate to the same state hash. |
| Instructor control of scenarios and events, synchronised replay, export of records (§3) | `Session` takes instructor commands (UDP or local) at tick boundaries and records them. Scripted lesson events inject faults. Replay files and JSON reports are written for every session. |
| Turning circle, braking and handling vs reference vehicles (§4.4) | `ids_headless --validate-vehicle` measures turning circle, 50→0 km/h stopping distance, 0→50 km/h time and handbrake hold on 12 % and 20 % grades, and compares them with the reference values in the profile. |
| Safety and recovery (§4.6) | Input-device dropout triggers a controlled stop (throttle cut, progressive braking). The telemetry status word carries paused, e-stop, finished and input-fault flags. Motion cues wash out to neutral when paused or e-stopped. Telemetry has a sequence counter so receivers can detect signal loss. |
| Motion and tactile (§2) | 100 Hz UDP telemetry with body-frame specific force, angular rates, attitude and wheel data (`TelemetryPacketV1`). |
| Force feedback derived from the engine (§2 wheelbases) | Steering torque is computed from tyre aligning moments, mechanical trail, power-assist level, dry-park scrub and soft lock. It is output in Nm and scaled per wheelbase by the calibration profile (max torque, gain, invert). |

---

## 2. Layered architecture

```
 ┌──────────────────────────── stations ─────────────────────────────┐
 │ ids_viewer (raylib 3D, mirrors, dashboard, SDL2 devices + FFB)    │
 │ ids_headless (acceptance runs, replay, validation, network station)│
 │ ids_instructor (instructor GUI, replay review, trainee records)   │
 │ ids_records · tools/instructor.py · tools/telemetry_monitor.py    │
 └───────────────┬──────────────────────────────────┬────────────────┘
                 │ DriverInputs                     │ UDP commands / telemetry
 ┌───────────────▼──────────────────────────────────▼────────────────┐
 │ Session  (lesson + world + assessor + recorder + instructor + net) │
 ├─────────────┬──────────────┬───────────────┬──────────────────────┤
 │ Lesson      │ Assessor     │ Recorder /    │ AutoDriver           │
 │ (JSON)      │ (rule engine)│ Replay        │ (reference driver)   │
 ├─────────────┴──────────────┴───────────────┴──────────────────────┤
 │ World: fixed-step clock, vehicles, obstacles, collisions, events  │
 ├───────────────────────────────────────────────────────────────────┤
 │ Vehicle: SoftBody chassis · suspension · Tyres · Steering ·       │
 │          Powertrain (engine, clutch/converter, gearbox, diff,     │
 │          brakes + ABS, air system) · Faults · Telemetry           │
 ├───────────────────────────────────────────────────────────────────┤
 │ Terrain (heights, surfaces, wetness, lanes, obstacles) · Json · Net│
 └───────────────────────────────────────────────────────────────────┘
```

Source layout:

| Path | Purpose |
|---|---|
| `core/include/ids/*.h`, `core/src/*.cpp` | engine library `idscore` |
| `apps/headless` | `ids_headless` CLI |
| `apps/viewer` | `ids_viewer` 3D station (raylib, fetched by CMake) and SDL2 device backend |
| `apps/instructor` | `ids_instructor` graphical instructor station (raylib + raygui, fetched by CMake) |
| `apps/records` | `ids_records` trainee records CLI (import, history, verify, export, accounts, sign-off, syllabus) |
| `apps/records_server` | `ids_records_server` shared records for several instructor stations (TCP 9300) |
| `core/*/records.*` | trainee records store, progress, CSV/HTML/PDF export (dependency-free PDF writer) |
| `core/*/replay_player.*` | step-by-step re-simulation of a recording, for replay review and verification |
| `core/*/traffic.*` | AI traffic and pedestrians on the imported lane network, plus speed advice for the reference driver ([MULTIDRIVER.md](MULTIDRIVER.md)) |
| `core/*/interaction.*` | scoring of following distance, giving way and pedestrian clearance |
| `core/*/station_net.*` | driver-station protocol for shared sessions (host snapshots, station inputs) |
| `data/vehicles` | vehicle profiles |
| `data/lessons` | lessons with scoring rules, scripted events and reference-driver legs |
| `data/maps` | training-ground map |
| `data/devices` | station calibration profiles |
| `tests` | unit and acceptance tests (`ids_tests`, `ids_tests_instructor`, `ids_roadnet_tests`, `ids_traffic_tests`) |
| `tools` | instructor console, telemetry decoder, compatibility register template |

---

## 3. Physics

### 3.1 Time stepping
* Physics runs at **2000 Hz** (`World::kPhysicsDt`), with 20 substeps per control tick.
* Control, scoring, telemetry and recording run at **100 Hz** (`World::kControlDt`).
* The integrator is semi-implicit (symplectic) Euler on nodes. Beam stiffness and damping come from each node pair's reduced mass and a target frequency, so every beam stays inside the explicit stability limit for any vehicle size, from a pickup to a laden 15 t truck.

### 3.2 Soft-body chassis (`softbody.h`, `Vehicle::build`)
* The body is generated from the profile: stations about every 0.85 m along the length, each with four nodes (floor left/right, roof left/right). Roof height follows the profile's `body_sections` silhouette (bonnet, cab, bed and so on).
* Beam sets are the floor and roof cross members, pillars, longitudinals, and diagonal bracing in every face, which together form a closed truss.
* Mass is spread linearly along x to match the CG position, and split between floor and roof to match CG height. Payload mass is added to floor nodes in the profile's payload region (`setPayload`), which gives realistic sag, load transfer and longer braking distances.
* **Damage:** each structural beam has a yield strain (its rest length creeps, which is permanent deformation) and a break strain (the beam fails). `SoftBodyStats` tracks broken beams, plastic deformation and peak impact speed. The viewer bends its 3D body model with the live lattice nodes on the GPU, so dents show directly (docs/GRAPHICS.md).
* Body nodes collide with the terrain (penalty contact with Coulomb friction) for scraping and rollover. They also collide with static boxes and other vehicles, resolved on velocity and position so contact stays stable at 2 kHz.

### 3.3 Suspension
Each wheel has a **hub node** (unsprung mass). Two stiff links run to inboard pivot nodes fore and aft of the axle line, making a swing arm whose only free movement is a vertical arc. A preloaded **spring/damper beam** runs to an upper mount. The spring rate comes from a ride frequency at a rated load (unladen plus 60 % of payload), with travel limits and bump stops. Mount nodes are tied into the lattice by beams to their nearest six chassis nodes.

Tyre forces act at the hub node. A couple is applied to the chassis to move the tangential force from hub height down to the contact patch, so longitudinal and lateral **load transfer is correct** even though the force acts at hub height.

### 3.4 Tyre model (`tyre.h`)
* Magic-Formula curve on **normalised combined slip** ρ = √((κ/κpk)² + (α/αpk)²), with friction shared between the longitudinal and lateral directions.
* Load-sensitive friction, twin-tyre (dual) support, and a surface friction scale that includes wetness.
* **Transient slip states** with separate longitudinal and lateral relaxation lengths, integrated exactly. This keeps the tyre well behaved at walking pace and at standstill (hill holds, creeping in parking, reversing), with bounded low-speed damping.
* Self-aligning moment through a pneumatic trail that collapses near the peak slip angle. This drives force feedback.
* Rolling resistance per surface. Surfaces are asphalt, concrete, gravel, dirt, grass and mud, each with its own friction, wet factor, rolling resistance and roughness.

### 3.5 Steering
* The steering-wheel angle is absolute (degrees), clamped to the vehicle's lock-to-lock range, and rate-limited by the rack and assist.
* The steering ratio is derived from lock-to-lock and maximum road-wheel angle. Each steered wheel gets **Ackermann** geometry, and secondary steer axles turn proportionally less.
* **FFB torque** is the kingpin moment (aligning moment plus mechanical caster trail) divided by the ratio and reduced by power assist, plus dry-park scrub at low speed and a soft-lock spring beyond the vehicle lock. The *assist loss* fault removes the assist.

### 3.6 Powertrain (`powertrain.h`)
* **Engine:** full-load torque curve, friction and pumping losses (engine braking), idle governor, rev limiter, starter motor and firing, start grace period, and **stalling** when the clutch is engaged too quickly.
* **Manual clutch:** uses a torque-to-synchronise formulation capped by clutch capacity × engagement², which is stable when locked and when slipping. The model has a biting point, can stall and can launch.
* **Manual gearbox:** H-pattern or sequential. Engaging a gear without the clutch is refused and produces a `gear_grind` event for scoring.
* **Automatic:** P/R/N/D with a brake-shift interlock out of P, a hydrodynamic torque converter (with torque multiplication) in low gears, lock-up from 3rd gear, and a throttle-dependent shift schedule. Park locks the driven wheels.
* **Differential:** open, with equal torque split across driven wheels, so 4×2 and 4×4 both work.
* **Brakes:** pedal-to-pressure lag (hydraulic about 0.06 s, air about 0.35 s), per-axle torque, handbrake on the rear axle, wheel stiction for holds, and **ABS** with per-wheel slip thresholds.
* **Air brakes (trucks):** compressor, consumption per application, low-air warning, and **spring brakes** that engage below a threshold pressure.

### 3.7 Faults (instructor or scripted)
`brake_fade <k>`, `engine_stall`, `puncture <wheel>`, `assist_loss`, `abs_failure`, `oil_warning`, `overheat`, `clear_faults`. Punctures change tyre radius, stiffness and grip, so the vehicle pulls to the side.

---

## 4. Lessons and assessment

A **lesson** (JSON) names a map, a vehicle profile, a start pose, payload, wetness and time limit. It also lists scoring **rules**, **scripted events** (fault injections triggered by time or position), a **finish zone** (optionally requiring the handbrake), and reference-driver legs.

Rules are evaluated every 10 ms from simulation state only:

| Rule | Measures |
|---|---|
| `procedure` | seatbelt, mirror check and signal within a time window before moving off, and handbrake released |
| `speed_limit` | fixed or lane limit with tolerance and duration, plus a critical overspeed |
| `lane_keeping` | lateral position against lane width and vehicle width; departures and RMS offset |
| `speed_limit` options | `use_lane_limits` takes the limit from the lane under the vehicle (imported roads, up to 200 km/h); `critical_margin_kph` sets the critical threshold relative to that limit |
| `wrong_way` | driving forwards against the direction of the nearest lane (wrong side of the road) for more than `min_duration_s`; `critical` optional |
| `stop_line` | stopping accuracy of the front bumper at a line; missing the stop can be marked critical |
| `rollback` | distance rolled against the selected direction (hill starts), with a critical limit |
| `stall`, `gear_grind` | powertrain events |
| `collision` | cone strikes and impacts with vehicles or structures (with impact speed) |
| `harsh_braking` | deceleration above a threshold |
| `stopping_distance` | emergency stop distance from a trigger line with a minimum entry speed (loaded and wet braking) |
| `park_bay` | footprint inside the bay and heading error |
| `fault_response` | after an injected fault, stop with hazards on within a time limit |

The score starts at 100 and penalties are subtracted. Any critical error fails the lesson. The pass mark comes from the lesson file. Instructors can add penalties, critical errors and notes, which are recorded. The report includes events with timestamps, metrics (max speed, distance, duration, RMS lane offset, measured stopping distances, stop-line error, rollback) and the finish reason.

Starter lessons, matching the first delivery in spec §5:

1. `basic_moveoff_stop` (Hilux): starting procedure, moving off, lane position, stop-line accuracy, finish with handbrake.
2. `basic_hill_start` (Hilux): 12 % grade hill start, with rollback and stall scoring.
3. `basic_reverse_park` (Hiace): reverse into a coned bay against a rear wall.
4. `intermediate_wet_loaded_braking` (Coaster, 2 t of passengers): wet emergency stop with measured distance.
5. `intermediate_fault_response` (TATA truck, 6 t laden): brake fade injected by position, safe-stop response.

## 5. Recording, replay and after-action review
* `Session::recording()` stores the lesson, input changes per tick (exact doubles), instructor commands per tick, the final state hash and the report.
* `Session::replay()` re-simulates and must reproduce the **state hash, score and event list** exactly. This is checked in the test suite and by `ids_headless --replay`, and it is the evidence for spec §4.5.
* The viewer writes `sessions/<time>_<lesson>_replay.json` and `_report.json` for every session. `--csv` exports 100 Hz telemetry.
* The instructor station (`ids_instructor`, [INSTRUCTOR.md](INSTRUCTOR.md)) downloads each finished session's report and recording over the instructor port and stores them in the trainee records. Its replay view re-simulates the recording tick by tick (`ReplayPlayer`) with a scrubbable timeline and event marks. When the re-simulation ends, it compares the final state hash with the station's hash and stores the result with the session.

## 6. Determinism rules for contributors
1. No wall-clock time, randomness or threads inside `World::tick`.
2. Anything that changes the simulation from outside, such as an instructor command, is applied at a tick boundary and recorded.
3. Keep `-ffp-contract=off` or `/fp:precise`. Replays are only guaranteed bit-exact for the same binary on the same CPU architecture.

## 7. Defaults chosen where the specification is silent
* **Language and platform:** C++17 with CMake. It targets Windows 10/11 (MSVC) and also builds on Linux for CI and headless servers.
* **Renderer:** raylib 5.5 (zlib licence), fetched at build time. It renders the soft-body mesh, three mirror views and a dashboard.
* **Devices:** SDL2 (zlib licence) for joystick input, hot-plug and constant-force FFB, with a keyboard fallback. Using SDL2 covers DirectInput, XInput and HID wheels on Windows.
* **Traffic:** right-hand. Speed limits are set per lesson or lane.
* **Units:** SI. World axes are X east, Y north, Z up. Body axes are x forward, y left, z up.
* **Vehicle data:** the five starter profiles use approximate public brochure-level figures and are marked `validation_status: APPROXIMATE`. Fleet authorities must confirm the variant, model year and parameters, as spec §1 requires.

## 8. Status, and what remains
**Working now:** shared sessions with several trainees, AI traffic and pedestrians ([MULTIDRIVER.md](MULTIDRIVER.md)), the soft-body engine, five vehicle profiles, five lessons with scoring, deterministic replay, the 3D station with mirrors and dashboard, SDL2 input with FFB and calibration profiles, the instructor UDP interface, the graphical instructor station with replay review and trainee records (PDF, HTML and CSV export), motion telemetry, vehicle fidelity checks, and the automated checks in `ids_tests` and `ids_tests_instructor`.

**Next steps, in priority order:**
1. **Hardware qualification on the delivered rigs** (spec §2, §4.1, §4.2): run `--list-devices` on each wheelbase, pedal set and shifter, save calibration profiles, fill in `tools/compatibility_register.csv`, and verify FFB direction and torque limits. Vendor SDK features (for example active pedal effects) need vendor-specific plug-ins.
2. **Fleet-validated vehicle data:** replace approximate parameters with confirmed data, and tune against measured turning circle and braking (`--validate-vehicle`).
3. **Instructor station:** done (`ids_instructor`, `ids_records`, `ids_records_server`), including instructor accounts with roles (instructor, chief instructor, administrator), chief instructor sign-off of sessions and levels, an audit log, syllabus files with prerequisites, pass criteria and level progression (`data/syllabus/`), and a shared records server for several instructor PCs. The shipped syllabus's pass rules were confirmed on 11 Dec 2026. Still open: encrypted transport if records ever leave the training network.
4. **Networked multi-driver stations** (spec §1 advanced, §5): done as a server-authoritative shared session (see [MULTIDRIVER.md](MULTIDRIVER.md)). One host simulates every trainee vehicle, the AI traffic and pedestrians (`traffic.h`) and the scoring (`interaction.h`). Driver stations send inputs and draw the host's snapshots (`station_net.h`), and replays stay exact. Still open: a trial on real PCs and on Windows, traffic lights and signs (once the map data has them), overtaking and lane changes for AI vehicles, and host names instead of IPv4 addresses.
5. **Real Nigerian routes:** OpenDRIVE and OpenStreetMap import, SRTM elevation and route-lesson generation are in place (`ids_roadimport`, the `ids_roadstudio` editor for adding roads and route lessons on deployed stations, and SRTM elevation for Kaduna; see [ROADS.md](ROADS.md)). Still to do: import more NDA/Kaduna areas, signs and signals from the data, bridges, and OpenSCENARIO lesson import (spec §3).
6. **Articulated vehicles:** tractor + semi-trailer done (see [ARTICULATED.md](ARTICULATED.md)): fifth-wheel joint between two soft bodies, landing legs, trailer air brakes, coupling faults, jack-knife detection, four yard lessons, AI articulated trucks, replay and networking. The TATA LPS 4018 tractor and the generic flatbed trailer are PROVISIONAL data. Still open: confirmed fleet data, drawbar trailers, dollies and low-beds.
7. **BeamNG.tech / BeamNGpy bridge** (spec §3, primary integration candidate): an adapter that drives the same `Lesson`/`Assessor` from BeamNG telemetry, so scoring and records stay in the IDS application whichever engine runs.
8. **Protected and tracked familiarisation modules:** 17 of the Nigerian Army's 18 listed types (track and soil model, vision blocks, off-road lessons; see [ARMOURED.md](ARMOURED.md)). The figures are PROVISIONAL from public sources, several types have little public data (estimates listed per profile), and all need approved reference data. Camel has no public data and no profile yet.
9. **HLA/DIS gateway** where required.
10. Visual fidelity: textured models, weather and lighting, and multi-screen or 49-inch display layout calibration (spec §4.4).
