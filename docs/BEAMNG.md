# BeamNG.tech bridge (optional)

The specification names BeamNG.tech as the main integration option for vehicle physics. IDS can
now use a running BeamNG.tech as its vehicle physics. IDS still owns everything else: the lessons,
scoring, instructor station, telemetry, recordings, trainee records and wheel input.

**This is optional.** IDS builds and runs exactly as before without BeamNG.tech. The bridge is used
only when a program is started with `--beamng`.

## Licence: you need your own BeamNG.tech licence

BeamNG.tech is a commercial product of BeamNG GmbH. It is **not** part of IDS, and nothing from it
is in this repository: no BeamNG code, BeamNGpy code, vehicles, levels or other assets. The bridge
is IDS's own code, which talks to BeamNG.tech over its documented network API.

To use it, the training organisation must get a BeamNG.tech licence from BeamNG GmbH (https://beamng.tech), for
research or commercial use as it applies, and install BeamNG.tech on each rig PC that will use it.
Check the licence terms for training-simulator use before you deploy. The BeamNG vehicle and level
names in `data/beamng/bridge.json` are only settings. They refer to content in your own licensed
install.

## How it works

```
 wheel / pedals / shifter ──► IDS (ids_viewer, ids_headless --serve, auto-driver)
                                 │  every 10 ms tick
                                 ├── "Control" steering/throttle/brake/clutch/handbrake/gear ──► BeamNG.tech vehicle
                                 ├── "SetLights" indicators, hazards, headlights            ──►
                                 ├── "Step" 1 frame (lockstep mode)                          ──► BeamNG.tech
                                 ◄── "SensorRequest" State + Electrics + Damage              ◄──
                                 ▼
          IDS vehicle pose, speed, engine rpm, gear, stalls, collisions
                                 ▼
          assessor · instructor station · UDP telemetry (motion) · recording · records
```

The bridge speaks the same protocol as BeamNGpy, BeamNG's own Python library. Each message is a
TCP frame with a 4-byte big-endian length, followed by a MessagePack map that holds a `type` and a
request id `_id`. The bridge uses one connection to the game and one per vehicle. The protocol
version is `v1.27`, which BeamNGpy 1.26 to 1.37 use. The current pair is BeamNG.tech 0.39 with
BeamNGpy 1.37. If BeamNG changes the version, set `protocol_version` in the config file. The
bridge reports a mismatch clearly and does not guess.

The bridge itself is IDS's own C++ code (`core/src/beamng.cpp`, `core/src/msgpack.cpp`), with no
Python and no extra libraries.

## Running it

1. Install your licensed BeamNG.tech. Start it with its research API listening:
   ```
   BeamNG.tech.x64.exe -tcom -tport 25252
   ```
   Then load a level, from the game menu or from your own BeamNGpy script. If IDS runs on a
   different PC, also add `-tcom-listen-ip 0.0.0.0` and allow TCP 25252 and the vehicle ports
   through the firewall.
2. Check the connection:
   ```
   ids_headless --beamng-check data/beamng/bridge.json
   ```
   This prints the protocol version and the vehicles in the running level.
3. Drive:
   ```
   ids_viewer   --lesson data/lessons/basic_moveoff_stop.json --devices my_rig.json --beamng data/beamng/bridge.json
   ids_headless --serve --beamng data/beamng/bridge.json          # network station for ids_instructor
   ids_headless --lesson data/lessons/basic_moveoff_stop.json --auto --beamng data/beamng/bridge.json
   ```
   The trainee watches the BeamNG.tech window. The IDS viewer can stay open on a second screen as
   the dashboard and HUD, or you can use `ids_headless --serve` with the instructor station.

When the instructor loads or restarts a lesson, the BeamNG vehicle moves back to the lesson start.
An instructor **puncture** fault deflates the same tyre in BeamNG.

## Settings (`data/beamng/bridge.json`)

| key | default | meaning |
|---|---|---|
| `host`, `port` | `127.0.0.1`, `25252` | where BeamNG.tech listens (`-tport`) |
| `protocol_version` | `v1.27` | must match the running BeamNG.tech |
| `mode` | `lockstep` | `lockstep`: BeamNG is paused and deterministic, and moves one 10 ms step per IDS tick, so a run can be repeated. `realtime`: BeamNG runs freely and IDS reads the latest state each tick. |
| `input_source` | `ids` | `ids`: IDS reads the wheel and pedals and drives the BeamNG vehicle. `beamng`: the devices are bound in BeamNG, which then also gives force feedback, and IDS reads the trainee's inputs back from the vehicle for scoring and recording. Use `realtime` mode with `beamng`. |
| `vehicle_mode` | `spawn` | `spawn`: the bridge spawns one vehicle per trainee slot, named `ids_slot0`, `ids_slot1` and so on. `attach`: it uses existing vehicles named in `attach_vids`. |
| `vehicles` | examples | IDS vehicle profile id (or `default`) → `{ "model": ..., "part_config": ... }` from your BeamNG install |
| `origin` | `[0,0,0]` | BeamNG level coordinates of the IDS map origin |
| `heading_offset_deg` | `90` | spawn rotation offset (BeamNG vehicles face −y at rest) |
| `ref_offset` | `[0,0,0]` | offset from the IDS vehicle origin (centre, ground) to the position BeamNG reports |
| `steering_sign` | `-1` | IDS steering is positive to the left. BeamNG's steering input is positive to the right. |
| `auto_gears` | P 0, R −1, N 0, D 1 | maps the automatic selector to BeamNG gears. `park_applies_parkingbrake` holds the parking brake in P. |
| `collision_damage` | `25` | rise in BeamNG damage within one tick that counts as a collision |

## What to check on the first licensed run

These values were set from the BeamNGpy 1.37 source and have not been tried against a real
BeamNG.tech install, because none is available here. Check each once on site and adjust the
config:

* **Steering direction.** Turn the wheel left. The BeamNG vehicle must turn left. If not, set
  `steering_sign` to `1`.
* **Spawn heading.** At lesson start the vehicle must face along the IDS start heading. If not,
  adjust `heading_offset_deg`.
* **Automatic gears (Prado).** Check that P, R, N and D select the right BeamNG gears under
  `auto_gears`.
* **Collision threshold.** A kerb touch must not count as a crash, and a real impact must. Tune
  `collision_damage`.
* **Puncture wheel numbers.** IDS wheel 0 may not be BeamNG wheel 0 on every model. Check
  which tyre goes down.
* **Vehicle models.** Choose the closest BeamNG vehicle for each IDS profile. BeamNG has no Hilux,
  Hiace, Coaster or TATA unless you license or build such content.

## Limits

* **Maps must match.** Scoring uses IDS positions on the IDS map (lane lines, stop lines, routes).
  The BeamNG level must have the same road layout at the same coordinates (`origin`). For the
  training-ground lessons, use a flat open area of any level. The Kaduna route lessons need a
  BeamNG level built from the same OpenStreetMap or OpenDRIVE data (BeamNG.tech has a road
  importer), aligned with `origin`.
* **Replays.** A recording made with BeamNG physics holds the inputs and the instructor commands,
  but IDS cannot re-simulate it. Such recordings are marked `"physics": "beamng.tech"`, and
  `ids_headless --replay` refuses them. Scores, reports and trainee records work as usual.
* **AI traffic** from IDS lessons is not mirrored into BeamNG. Interaction scoring (following
  distance, giving way, pedestrians) still runs on the IDS traffic positions, but the trainee does
  not see those vehicles in BeamNG yet.
* **Force feedback** comes from BeamNG only when BeamNG owns the wheel (`input_source: beamng`).
  With `input_source: ids` the IDS viewer sends no force feedback.
* **IDS-only faults** are not sent to BeamNG yet: brake fade, ABS failure, assist loss and engine
  stall. Only puncture is.
* **Ignition, starter and horn** are not sent. BeamNG manages its own engine start.

## Tests

`ids_beamng_tests` runs the bridge against a mock BeamNG.tech server that speaks the same protocol.
The tests cover MessagePack, the config file, input and state mapping, a full lesson driven by the
auto-driver through the mock (spawn, lockstep steps, lights, reset teleport, puncture, collision
from damage), the `input_source: beamng` mode, a protocol mismatch, BeamNG not running, and a
missing attach vehicle. CI runs them on Ubuntu and Windows. No BeamNG.tech is needed.
