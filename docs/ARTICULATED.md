# Articulated trucks (tractor + semi-trailer)

Heavy-vehicle training with a tractor unit coupled to a semi-trailer: coupling and uncoupling,
tight turns where the trailer cuts in, and reversing an articulated vehicle into a bay. All of it is
simulated by the IDS engine with original data and shapes (no third-party vehicle assets).

![Coupling lesson](images/articulated_coupling.png)
![Tight turns with a laden trailer](images/articulated_tight_turns.png)

## What you get

* **Two soft bodies joined at the fifth wheel.** The trailer is a full soft-body vehicle (frame
  lattice, three axles with dual tyres, air and spring brakes) towed by the tractor. The kingpin and
  the fifth wheel are joined by a stiff spring-damper ball joint, with roll coupling through the plate
  and a mechanical stop at the maximum articulation angle (the trailer's front corner reaches the cab).
* **Landing legs** that are wound up or down (3 s by default) and carry the trailer's front when it
  is uncoupled. An uncoupled trailer can also rest on the fifth-wheel plate.
* **Coupling** by reversing under the trailer: the plate ramps lift the trailer (it should stand a
  little lower than the fifth wheel), the throat guides the kingpin in within ±0.2 m, and the jaws lock
  automatically. A trailer standing too high lets the kingpin pass over the jaws (**high hitch**,
  a critical error). A trailer standing far too low is struck by the plate.
* **Trailer brakes** from the tractor's air system: service braking through the air lines, and spring
  brakes when the lines are disconnected, the trailer parking brake is applied or the air is low.
* **Faults and events**: coupled, uncoupled, high hitch, coupling strike, trailer dropped (released
  with the legs up), jack-knife (articulation past `jackknife_deg`, 75° by default). Collisions of
  the trailer with cones, obstacles, traffic and other trainees are scored as the trainee's own,
  labelled "(trailer)".
* **AI traffic**: traffic kind 4 is an articulated truck. The trailer follows the tractor through a
  kinematic yaw model and both bodies collide separately. It is off by default: add `"artic": 0.05`
  (share of spawned vehicles) to a lesson's `traffic.mix` to include them.
* **Replay and networking**: trailer commands are recorded with the inputs, so replays are exact.
  The driver-station protocol carries the trailer's nodes, wheels, landing legs and coupling flags, so
  a joined station draws the trailer, and the instructor `info` reply has a `trailer` block.

## Vehicle data (PROVISIONAL)

| File | What it is | Status |
|---|---|---|
| `data/vehicles/tata_lps4018_tractor.json` | TATA LPS 4018 4x2 tractor unit: 3.2 m wheelbase, Cummins 5.9 L 180 hp / 700 Nm, 6-speed, full air brakes, fifth wheel 1.3 m behind the body centre at 1.25 m | **PROVISIONAL** estimates from public dealer listings |
| `data/vehicles/semitrailer_flatbed_12m_triaxle.json` | Generic 40 ft (12.2 m) tri-axle flatbed container trailer: kingpin 1.2 m from the front, axle group 7.8 m behind the kingpin, landing legs, 6.5 t tare, 30 t payload | **GENERIC** representative values, no single manufacturer |

Before these profiles are used for assessment, the school should confirm: the exact tractor variant
(identification plate), tractor kerb mass and axle weights, fifth-wheel height and lead, gearbox and
final-drive ratios, and the school's own trailer data (kingpin setback, axle positions, tare mass,
landing-leg position). Profile fields:

```json
"coupling": {
  "fifth_wheel": { "x": -1.3, "height": 1.25, "mass": 150 },          // tractor
  "kingpin": { "x": 4.895, "height": 1.2, "mass": 150 },              // semi-trailer
  "landing_gear": { "x": 2.5, "track": 1.9, "mass": 60, "raise": 0.45, "wind_time_s": 3.0 },
  "max_articulation_deg": 85, "jackknife_deg": 75,
  "capture_lateral_m": 0.2, "high_hitch_m": 0.06, "low_hitch_m": 0.15
}
```

A flatbed profile may add `"render": {"container": true, "container_colour": [r, g, b]}`; the
container is drawn while the trailer carries a payload.

## Lessons (generic training yard, `data/maps/hgv_yard.json`)

| Lesson | What the trainee does | Key scoring |
|---|---|---|
| `hgv_couple_trailer` | Reverse under a trailer standing on its legs, tug test against the trailer brake, connect lines, legs up, trailer brake off, drive to the box | high hitch (critical), tug test, legs/lines/brake order, articulation |
| `hgv_uncouple_trailer` | Stop with the trailer in the drop bay, apply brakes, legs down, disconnect lines, release, drive out | trailer in bay, legs down before release (dropped trailer is critical), lines disconnected |
| `hgv_tight_turns` | Two 90° turns between cone lanes with a 15 t load: swing wide so the trailer clears the inner cones | trailer cone strikes (swept path), articulation swing at speed, jack-knife |
| `hgv_reverse_bay` | Reverse the combination round a curve into a loading bay against the dock | trailer in bay and heading, reverse articulation limit (55°), jack-knife |

The yard is a generic layout made for these exercises, not a real site. Every lesson passes with
the reference driver (`ids_headless --lesson data/lessons/hgv_reverse_bay.json --auto`), which
steers the trailer in reverse with a cascade controller (trailer path → articulation → tractor steer).

### Lesson format additions

```json
"trailer": { "vehicle": "vehicles/semitrailer_flatbed_12m_triaxle.json", "coupled": false,
             "position": [-30, -15], "heading_deg": 0, "kingpin_height": 1.17, "payload_kg": 0,
             "lines_connected": false, "trailer_brake": true, "legs_down": true },
"finish": { "coupled": true, "trailer": true, ... },
"rules": [
  { "type": "coupling", "name": "coupling_procedure", "penalty": 10, "tug_force_n": 6000 },
  { "type": "articulation", "name": "articulation", "penalty": 10, "jackknife_deg": 75,
    "swing_deg": 30, "swing_kph": 25, "reverse_max_deg": 55 },
  { "type": "park_bay", "trailer": true, ... }
]
```

`finish.trailer` judges the finish box by the trailer's position; `park_bay` with `"trailer": true`
does the same for a bay. Reference-driver legs (`autodriver`) may add `"commands": ["trailer legs up"]`,
`"until_coupled": true`, `"tug_test": true` and `"pause_s"`.

## Controls

| Key (viewer) | Instructor / headless command | Action |
|---|---|---|
| T | `trailer legs up` / `trailer legs down` | wind the landing legs |
| Y | `trailer lines connect` / `trailer lines disconnect` | air and electrical lines (only when coupled or within 1.5 m) |
| P | `trailer brake on` / `trailer brake off` | trailer parking brake valve |
| O | `trailer release` | pull the fifth-wheel release handle (vehicle stopped) |
| | `trailer payload KG` | load the trailer |

In a shared session, prefix the command with `@N` for slot N, as with other commands. The dashboard
shows COUPLED, LEGS, LINES and TRL BRAKE lamps and the articulation angle; the chase camera pulls back
to keep the trailer in view.

## Tests

`ids_articulated_tests` checks static axle loads (empty and 27 t laden), articulation in a steady
turn, jack-knife detection and the mechanical stop, coupling capture (low trailer, lateral offset,
high hitch), dropping a trailer released with the legs up, the four lessons with the reference driver,
exact replay of the coupling and uncoupling lessons, the driver-station mirror of a coupled trailer and
the AI articulated truck geometry.

## Limits and next steps

* Data is provisional (see above). Tune turning circle and swept path against the real combination.
* One trailer per tractor; no drawbar trailers, dollies or low-beds yet (the same joint supports them).
* The air lines are one switch (emergency and service together); there is no separate electrical
  line check or trailer ABS.
* AI articulated trucks use a kinematic trailer model, not the soft body.
* The physics lattice of the flatbed is 2.1 m tall (frame and deck); a container drawn on it is visual
  only, so collision height with a container is under-estimated.
