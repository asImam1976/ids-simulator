# IDS Engine: interface reference

This document defines the open interfaces for integrators and for the technical handover (spec §4.7): instructor commands, telemetry, the data file schemas, and calibration.

## 1. Instructor command interface (UDP, text)

Start a station with `--instructor-port N` (the viewer uses 9100 by default). Send one UTF-8 command per datagram. Each command gets a JSON reply. `tools/instructor.py` is a reference client.

| Command | Effect | Recorded for replay |
|---|---|---|
| `status` | returns time, paused, speed, score, finished, lesson | no |
| `pause`, `resume` | freezes or resumes the simulation clock | no (no ticks pass) |
| `estop` | pauses and raises the e-stop flag; motion cues go to neutral | no |
| `reset` | restarts the lesson | starts a new recording |
| `report` | returns the current assessment report JSON | no |
| `fault brake_fade <0..1>` | brake effectiveness multiplier | yes |
| `fault engine_stall` | stops the engine once | yes |
| `fault puncture <wheel>` | deflates a tyre (wheel 0 = front left, 1 = front right, 2 = rear left, ...) | yes |
| `fault assist_loss` / `fault abs_failure` | removes power steering assist / disables ABS | yes |
| `fault oil_warning` / `fault overheat` | dashboard warning lamps | yes |
| `clear_faults` | repairs all faults and every planted pre-drive defect (fuel stays as it is) | yes |
| `predrive start [required]` / `stop` | six-stage First Parade check (see [PREDRIVE.md](PREDRIVE.md)) | yes |
| `predrive defect <item> [state]` / `predrive repair <item>\|all` | plants or repairs a defect, e.g. `predrive defect engine_oil low`, `predrive defect tyre_1 cut` | yes |
| `check inspect\|ok\|defect\|topup <item>` / `check done` | the trainee's actions on the check (the driver station sends them); a refusal carries `refused` | yes |
| `predrive status` / `check status` | the check's items, states and marks, fuel | no |
| `fuel <litres>\|<N>%\|full` / `fuel rate <k>` / `fuel bleed` | fuel in the tank, fuel use speeded up k times for drills, bleed a diesel that ran dry | yes |
| `wet on` / `wet off` | wet surface everywhere (same as `weather wet` / `weather dry`) | yes |
| `weather <settings>` | time of day, rain, fog, harmattan haze and road wetness, e.g. `weather night rain`, `weather time 21:30 fog 120` (see [WEATHER.md](WEATHER.md) §3); also `season dry/rainy/none` and `flood M`; the reply carries `environment` | yes |
| `season dry` / `season rainy` / `season none` [`flood M`] | dry season (sand on sandy soil) or rainy season (soaked ground, mud); optional flood stage in metres above the river water line (see [SEASONS.md](SEASONS.md)) | yes |
| `flood M` | river flood stage in metres (0 = none, up to 5) on maps with river data | yes |
| `payload <kg>` | changes the load | yes |
| `tyres <kPa>` | inflation pressure of every tyre (central tyre inflation), 40 to 130 % of the profile pressure; reply `tyre_kpa` (see [OFFROAD.md](OFFROAD.md)) | yes |
| `hazard <type> [dist_m] [left\|right]` | puts a `pedestrian`, `goats`, `cattle`, `pothole` or `checkpoint` ahead of the trainee (default 40 m, checkpoint 100 m); `hazard <type> at X Y HEADING` puts it at a map point; `hazard wave` waves the trainee through a checkpoint; `hazard clear` removes instructor hazards; `hazard` lists them (see [HAZARDS.md](HAZARDS.md)) | yes (list: no) |
| `penalty <points> <reason>` | instructor-awarded penalty | yes |
| `critical <reason>` | instructor-declared critical error (fail) | yes |
| `note <text>` | free-text note in the event log | yes |

Commands that change the simulation are applied at the next 10 ms tick boundary, so a replay reproduces them exactly.

### 1.1 Instructor-station commands

These commands support `ids_instructor` (see [INSTRUCTOR.md](INSTRUCTOR.md)). None of them changes the running simulation, and none is recorded as a simulation command.

| Command | Reply |
|---|---|
| `info` | lesson id, title, level, pass mark and time limit; vehicle id, name and validation status; trainee; time, paused, e-stop, input fault, finished, finish reason, score, passed; wet, payload; `environment` (time of day, rain, fog, haze, wetness, visibility, daylight, `headlights_required`, `summary`); active faults (`faults`: `brake_fade`, `assist_loss`, `abs_failure`, `oil_warning`, `overheat`, `punctured[]`); `generation` (increments on every load or reset); `log_size` |
| `lessons` | `lessons[]`: `id`, `title`, `level`, `vehicle` for every file in the station's `data/lessons` |
| `load <lesson id>` | loads `data/lessons/<id>.json` and starts a new session and recording. Only plain ids are accepted, never paths. The lesson and its vehicle are checked first, and a failed load leaves the running session untouched |
| `trainee <service no> [name]` | tags the session with a trainee, kept across restarts and written into the recording as `trainee_id` and `trainee_name`. `trainee -` clears it |
| `exam <text>` | driving test conditions (docs/DRIVING_TEST.md): the trainee display shows `<text>` instead of the score and hides the fault list. Kept across restarts and lesson loads, reported by `info` as `exam`, never recorded or replayed. `exam -` ends them |
| `log <from>` | `lines[]` of the event log from index `from` (at most 60 per reply), with `next`, `size` and `generation`. If `from` is beyond the log, for example after a restart, the reply starts again from 0 |
| `fetch_recording <offset>` | `data` holds up to 8000 characters of the recording JSON from `offset`, with `total`. Offset 0 takes a fresh snapshot, and later offsets read from that snapshot |
| `subscribe <port>` / `unsubscribe <port>` | sends 100 Hz telemetry to the requesting host on `<port>` as well. A subscription lasts 10 s and is renewed by repeating the command (the instructor station renews every 3 s), with at most 8 subscribers. This feed is separate from `--telemetry`, so it never takes over the motion platform feed |

The `report` reply also carries `trainee_id` and `trainee_name`.

### 1.2 Shared sessions (several driver slots)

A shared lesson (see [MULTIDRIVER.md](MULTIDRIVER.md)) has one driver slot per station. The host listens on the base port for slot 0 and on base + N for slot N (9100, 9101, ...). Every command above applies to the slot of the port it arrives on, except `pause`, `resume`, `estop`, `wet`, `weather`, `season` and `flood`, which apply to the whole session. A command prefixed with `@N ` applies to slot N whichever port it arrives on, and recordings store slot commands that way.

| Command | Reply |
|---|---|
| `info` | adds `shared`, `slot`, `slots`, `slot_label`, `shared_id`, `shared_title`, `station_connected`, and with traffic `traffic_vehicles` and `pedestrians` (active counts) |
| `lessons` | for shared lessons `vehicle` reads "shared: N drivers" and `drivers` gives the slot count |
| `traffic` | `vehicles[]` as `[id, kind, x, y, yaw, speed_kph, crashed]` (kind 0 car, 1 minibus, 2 tricycle, 3 truck), `pedestrians[]` as `[id, state, x, y]` (0 walk, 1 wait, 2 cross, 3 down), `trainees[]` as `[slot, x, y, yaw, length, width, label, trainee_id]`, plus `slot` and `time` |
| `join` | a driver station claims the slot. Replies with the `info` fields plus `lesson_id` (the lesson the station loads to draw the world), or `ok: false` if another station used the slot in the last 2 s |
| `leave` | frees the slot |

Driver stations also exchange binary packets on the slot's port: `IDSI` inputs (station to host, every frame) and, every tick, `IDSW` world snapshots and `IDSB` vehicle states (host to station). The layouts are in `core/include/ids/station_net.h`. `IDSI` carries the headlight, main beam, fog lamp and wiper controls; `IDSW` carries the session's weather and light; `IDSB` carries each vehicle's lights and wipers (so other stations draw them). Bit 25 of the `IDSB` flags tells a station that its slot is under driving test conditions (`exam`), so it hides the score. A station that goes quiet for 0.5 s gets an input fault (controlled stop), and after 10 s its slot is free again.

## 2. Telemetry (UDP, binary, 100 Hz)

Start a station with `--telemetry HOST:PORT`. Each datagram is one `TelemetryPacketV1` (160 bytes, little-endian, packed). `tools/telemetry_monitor.py` is a reference decoder.

| Offset | Type | Field |
|---|---|---|
| 0 | char[4] | magic `IDS1` |
| 4 | uint32 | sequence (increments each packet; gaps mean loss) |
| 8 | uint32 | status bits: 0 paused, 1 emergency stop, 2 lesson finished, 3 input fault |
| 12 | float | simulation time [s] |
| 16 | float[3] | position, world [m] (X east, Y north, Z up) |
| 28 | float[3] | velocity, world [m/s] |
| 40 | float[3] | yaw, pitch, roll [rad] |
| 52 | float[3] | specific force, body frame (x fwd, y left, z up) [m/s²]; reads (0, 0, 9.81) at rest |
| 64 | float[3] | angular velocity, body frame [rad/s] |
| 76 | float | speed [m/s] |
| 80 | float | engine speed [rpm] |
| 84 | int32 | gear (-1 R, 0 N, 1..n) |
| 88 | float[4] | steering wheel [deg], throttle, brake, clutch [0..1] |
| 104 | float | steering torque (FFB) [Nm], + = toward the left |
| 108 | float[4] | wheel slip ratio (FL, FR, RL, RR) |
| 124 | float[4] | wheel slip angle [rad] |
| 140 | float[4] | suspension compression [m] |
| 156 | float | current score |

For a motion platform, prefer `--motion CONFIG.json`: the station runs the washout cueing itself and sends a platform-ready pose (`IDSM` packet). See [MOTION.md](MOTION.md).

**Motion safety contract:** when bit 0 or 1 is set, the packet already carries neutral cues. If no packet arrives for 100 ms, receivers must wash out to neutral themselves (signal-loss behaviour, spec §2 and §4.6).

## 3. Vehicle profile schema (`data/vehicles/*.json`)

The main keys are listed below. See `toyota_hilux.json` for a full example.

* `id`, `name`, `category` (basic, intermediate, advanced, protected), `validation_status`, `notes`
* `dimensions`: `length`, `width`, `height`, `frame_height`
* `body_sections[]`: `x_from`, `x_to`, `top`, giving the silhouette (bonnet, cab, bed or box)
* `mass`: `curb`, `cg_height`, `cg_x` (forward of the body centre), `payload_max`, `payload_region [x_from, x_to]`
* `aero`: `cd`, `frontal_area`
* `tyre_default` and per-axle `tyre`: `radius`, `width`, `vertical_stiffness`, `vertical_damping`, `mu`, `load_sensitivity`, `nominal_load`, `peak_slip_ratio`, `peak_slip_angle_deg`, `shape_c`, `shape_e`, `relax_long`, `relax_lat`, `pneumatic_trail`, `dual`
* `axles[]`: `x`, `track`, `steer`, `driven`, `ride_frequency_hz`, `damping_ratio`, `bump_travel`, `droop_travel`, `unsprung_mass`, `arm_length`, `spring_length`, `wheel_inertia`, `brake_torque`. Any number of axles is supported.
* `steering`: `lock_to_lock_deg`, `max_road_wheel_deg`, `ackermann`, `assist`, `caster_trail`, `rate_deg_per_sec`
* `engine`: `torque_curve [[rpm, Nm], ...]`, `idle_rpm`, `stall_rpm`, `redline_rpm`, `limiter_rpm`, `inertia`, `friction_torque`, `friction_per_rpm`, `engine_brake_torque`, `starter_torque`, `diesel`
* `gearbox`: `type` (manual or automatic), `ratios[]`, `reverse`, `final_drive`, `efficiency`, `clutch_max_torque`, `upshift_rpm`, `downshift_rpm`, `converter_k`, `converter_stall_ratio`
* `brakes`: `abs`, `air_brakes`, `lag_time`, `handbrake_torque`
* `driver`: `eye [x, y, z]`, `mirrors [[x, y, z] left, right, centre]`
* `reference`: `kerb_to_kerb_m` (outer tyre path diameter), `wall_to_wall_m` (outer body clearance diameter), `stopping_distance_50kph_m`, `turning_note`, used by `--validate-vehicle`. A reference value of 0 means not yet recorded. The legacy key `turning_circle_m` is still read as kerb-to-kerb.

## 4. Lesson schema (`data/lessons/*.json`)

* `id`, `title`, `level`, `description`, `map`, `vehicle`, `payload_kg`, `wet`, `time_limit_s`, `pass_mark`
* `start`: `position [x, y]`, `heading_deg`, `engine_running`
* `rules[]`: see ARCHITECTURE.md §4. Common fields are `type`, `name`, `penalty` and `critical`. Rects use `center`, `length`, `width` and `heading_deg`. Any rule can set `ends_lesson: true`.
* `events[]`: `id`, `command` (any instructor command), and either `at_time` or `area`
* `finish`: a rect, plus `handbrake: true|false`
* `autodriver[]`: reference-driver legs: `path`, optional `arc` with `path_before`, `cruise_kph`, `stop_point`, `stop_hold_s`, `reverse`, `procedure`, `brake_decel`, `hazard_when_stopped`
* `environment`, `conditions`: time of day, rain, fog and haze, and the scoring of lights, wipers and speed for the conditions (see [WEATHER.md](WEATHER.md) §4)
* `traffic`, `interaction`: optional AI traffic, pedestrians and interaction scoring (see [MULTIDRIVER.md](MULTIDRIVER.md))
* Shared lessons replace `map`/`vehicle`/`start`/`rules` with `drivers[]` (`lesson`, `label`, optional `vehicle`), one per slot; every driver lesson must use the same map

## 5. Map schema (`data/maps/*.json`)

`extent`, `base_surface`, `wet`, `surface_zones[]` (rect, `surface`, `wet`), `ramps[]` (rect, `grade_percent`, `up_length`, `top_length`, `down_length`), `lanes[]` (`id`, `width`, `speed_limit_kph`, `points`), `obstacles[]` (`kind` cone or box), `cone_rows[]`, `street_lights[]` (`[x, y]` or `[x, y, height]`, from OpenStreetMap `highway=street_lamp`), roads may carry `"lit": true` (OpenStreetMap `lit=yes`), and `markings[]` (visual only: stop_line, bay, box, brake_marker).

## 6. Calibration profiles (`data/devices/*.json`)

There is one file per station hardware combination. The easy way to make it is the guided calibration: `ids_viewer --devices data/devices/station.json --calibrate` (or Shift+F1 while driving). It learns the rest position of every axis, asks for full left and right lock, each pedal, the handbrake (axis or switch), each gear position and a few buttons, and saves the file (the previous one is kept as `.bak`). Pedals that rest at the top of their range get `raw_min` greater than `raw_max`, which reverses them. Settings it does not measure (`wheel_rotation_deg`, force feedback, `gamma`, deadzones) are kept from the old file, and bindings with an empty `device` are dropped because "the first device" is wrong on a rig with several USB devices. To edit by hand instead, run `ids_viewer --list-devices` to see each device's stable GUID, its axes and buttons, and live raw values while you move each control.

* `wheel_rotation_deg`: the physical rotation configured on the wheelbase. Set it to the vehicle's lock-to-lock where the wheelbase supports soft lock.
* `axes.{steering, throttle, brake, clutch, handbrake}`: `device` (GUID, or empty for the first device), `axis`, `raw_min`, `raw_max` (swap them to invert), `deadzone_low`, `deadzone_high`, `gamma`, `invert`
* `buttons.{gear1..gear8, gearR, shift_up, shift_down, auto_P/R/N/D, starter, indicator_left, indicator_right, horn, handbrake_button}`: `device`, `button` (each hat adds four virtual buttons after the physical buttons)
* `force_feedback`: `max_torque_nm` (wheelbase torque at 100 %), `gain`, `invert`

If a mapped pedal device disconnects, the station flags an input fault and brings the vehicle to a controlled stop. SDL2 reconnects the device automatically when it is plugged back in.
