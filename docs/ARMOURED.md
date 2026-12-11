# Protected and tracked vehicles

Driver-training modules for the Nigerian Army's protected (armoured wheeled) and tracked vehicles.
They cover driving only: mobility, vision from the driver's position and off-road technique. No
weapons are modelled.

All vehicle figures are **PROVISIONAL**. They come from public open sources (listed in each
profile under `reference.sources`) plus engineering estimates where nothing is published. They are
not manufacturer data and must be checked against the fleet's own vehicle documentation before they
are used for assessment.

| | |
|---|---|
| ![STREIT Typhoon](images/armoured_typhoon.png) | ![Otokar Cobra](images/armoured_cobra.png) |
| ![BTR-3U](images/armoured_btr3u.png) | ![VP1 Type 89](images/tracked_vp1.png) |
| ![T-72](images/tracked_t72.png) | ![Typhoon driver's view](images/vision_typhoon.png) |
| ![VP1 hatch down: periscopes](images/vision_vp1_hatch_down.png) | ![VP1 hatch up](images/vision_vp1_hatch_up.png) |

## Vehicles in this first set

The Army's list has 18 types. They fall into four driving classes. This first set has one or two
types per class. The remaining types are data files on the same models (see "Adding the other types").

| Profile | Class | Public figures used (see `reference` in the profile) | Simulated check |
|---|---|---|---|
| `otokar_cobra_4x4` | Light armoured 4x4 | 6.2 t kerb, 6.7 t gross, 142 kW, 115 km/h, 7.7 m turning radius | 117 km/h; 15.3 m kerb-to-kerb (ref. 15.4 m) |
| `streit_typhoon_4x4` | MRAP 4x4 | 16 t gross, 298 kW, 100 km/h, 9.1 m turning radius (source mixes 4x4 and 6x6 data), 60 % gradient, 30 % side slope | 100 km/h; 17.3 m kerb-to-kerb (ref. 18.2 m) |
| `btr_3u_8x8` | Wheeled APC 8x8 | 16.4 t, 240 kW, 85 km/h | 85 km/h; front two axles steer |
| `vp1_type89_tracked` | Tracked APC | 14.3 t (14.5 t combat), 239 kW, 65 km/h | 65 km/h; neutral pivot 238° in 9 s with 0.24 m drift; 51 kPa ground pressure |
| `t72_mbt` | Main battle tank | 41.5 t combat, 574 kW, 60 km/h, published ground pressure 81.4 kPa | 60 km/h; 82.6 kPa ground pressure |

Estimated in every profile: kerb/combat mass split and centre of gravity, suspension, gear and
final-drive ratios (chosen to give the published top speed), tyre and sprocket radii, track gauge
and road-wheel positions, and the gradient and side-slope limits where the sources give none
(`limits.limits_status` says which). `ids_headless --validate-vehicle FILE` prints the checks above
for any profile.

## How the vehicles are simulated

**Protected wheeled vehicles** use the existing soft-body wheeled model. The differences come from
the data: high mass and centre of gravity (the Typhoon's static stability factor is about 0.7,
against about 1.0 for the Hilux), all-wheel drive, large off-road tyres, air brakes on the heavy
types, and run-flat tyres (`"run_flat": true`: a puncture costs little radius or grip).

**Tracked vehicles** (`core/src/tracks.cpp`, `tracks.h`) keep the soft-body hull and the road-wheel
suspension. Each road wheel carries one segment of the track's ground contact:

- **Track and soil.** Each segment's thrust follows the Bekker and Janosi-Hanamoto shear law
  τ = (c + p·tan φ)(1 − e^(−j/K)), using the soil cohesion, friction angle and shear modulus of the
  surface under it (`surfaceSoil()`: asphalt and concrete with rubber pads, gravel, dirt, grass,
  mud; wet surfaces reduce the friction angle). A lateral counterpart resists side-slip, and the
  combined shear is capped, so turning resistance comes from the front and rear of the track
  sliding sideways during a turn. Nobody fitted it as a constant. Low ground pressure and soil
  cohesion are why a tracked APC climbs a 20 % mud slope that a two-wheel-drive pickup cannot (a
  test checks this).
- **Drive and steering.** One sprocket per side drives the belt. The engine and gearbox drive both
  sprockets through the main differential. A geared (double-differential) steering unit sets the
  sprocket speed difference from the steering input. On the move the input sets the turn radius.
  With the gearbox in neutral it counter-rotates the tracks for a **pivot turn**, at a rate set by
  engine speed (rev the engine to pivot faster). The steering unit's power comes from the engine,
  so a hard turn at low revs can stall it. The T-72 profile has `pivot_in_neutral: false`: it turns
  on the move only. Its real planetary and brake steering units are not modelled one for one.
- The hull ends outside the road wheels slide over the ground, the way the track run up to the
  idler and sprocket climbs a bank, instead of digging in.

## Driving them

- Steering wheel or yoke: the same input as the wheeled vehicles. Tracked profiles use 540°
  lock-to-lock, so a wheel rig works like a yoke.
- **Pivot turn (VP1):** select neutral (`N`, or `F7` on automatics), raise the revs, and steer.
- **`U`: driver's hatch up or down.** Hatch down shows the driver's closed compartment: the outside
  world is visible only through the vision blocks or periscopes in the profile's `driver.vision`
  list. Hatch up moves the eye to `driver.eye_hatch_up` (head out) and opens the hatch lid.
  `ids_viewer --hatch-up` starts with the hatch open.
- Mirrors: the wheeled types have them. The tracked types have none, as in service.

## Off-road training area and lessons

`data/maps/offroad_training_area.json` is a **generic** layout: a concrete hardstand, a gravel
track, a 40 % climb (wheeled course) and a 60 % climb (tracked course), both on concrete like test
slopes, side slopes of 25 % and 35 %, mud sections and a dirt pivot pad. It is not a real Army
training area. Send the real training area's layout and it can be rebuilt to match.

| Lesson | Vehicle | Exercises |
|---|---|---|
| `offroad_protected_mrap` | STREIT Typhoon | 40 % climb and descent in gear, 25 % side slope, mud, finish with handbrake |
| `offroad_otokar_cobra` | Otokar Cobra | the same course |
| `offroad_btr_3u` | BTR-3U | the same course |
| `offroad_tracked_apc` | VP1 Type 89 | 60 % climb and descent, 35 % side slope, mud, **required 180° pivot turn on the dirt pad**, no pivoting on concrete |
| `offroad_mbt` | T-72 | 60 % climb and descent, 35 % side slope, mud (turns on the move only) |

The reference driver (`--auto`) completes all five. It does not do pivot turns, so it loses the 10
points for the pivot exercise on the VP1 course.

## Assessment rules

New rule types in lesson files (`core/src/assessment.cpp`):

| Rule | Scores |
|---|---|
| `rollover` | Rollover risk: the lateral load-transfer ratio \|Fz left − Fz right\| / Fz total above `max_ltr` (default 0.9: the wheels or track on one side nearly unloaded) for `min_duration_s`. A roll past `angle_deg` (default 50°) is a rollover and a critical fault. Reports the highest load transfer seen. |
| `slope_limit` | Ground side slope or gradient under the vehicle above the profile's `limits` (or the rule's own `side_slope_percent` / `gradient_percent`). Suspension roll is not counted against the trainee. |
| `descent_control` | On descents steeper than `min_grade_percent`: faster than `kph`, or coasting (neutral, or clutch held down on manual gearboxes). |
| `pivot_turn` | Tracked vehicles: pivot turns on `forbidden_surfaces` (default asphalt and concrete). With an `area`, a pivot of at least `min_turn_deg` inside it completes the exercise. With `"required": true`, finishing without it costs `penalty_missed`. |

Instructor stations need no change: the new events and metrics show in the live log, reports and
records like the other rules.

## Adding the other types

Each remaining type is one JSON file in `data/vehicles/` on the model of its class. Copy the nearest
profile, put in the type's public figures, list the sources, keep `validation_status` PROVISIONAL,
and run `ids_headless --validate-vehicle` until the top speed and turning match the published
figures.

| Class | Model profile | Types still to add |
|---|---|---|
| MRAP / protected 4x4 | `streit_typhoon_4x4`, `otokar_cobra_4x4` | Ezugwu, Proforce ARA, ARA 2, Camel, CS/VP3 Bigfoot, Proforce Hulk, STREIT Spartan, DICON Vanquisher, Proforce Viper, Arquus Dagger |
| Wheeled APC 8x8 | `btr_3u_8x8` | MOWAG Piranha |
| Main battle tank | `t72_mbt` | VT-4, Vickers Mk 3 |

Not modelled yet: soft-soil sinkage and bulldozing (soil strength is there, sinkage is not), track
throwing, wading and swimming, the exact steering units of individual tanks, central tyre
inflation, and real Army training-area layouts.
