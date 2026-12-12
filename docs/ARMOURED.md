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

Second set:

| | | |
|---|---|---|
| ![Ezugwu](images/armoured_ezugwu.png) | ![Proforce Ara](images/armoured_ara.png) | ![Proforce Ara 2](images/armoured_ara2.png) |
| ![CS/VP3 Bigfoot](images/armoured_bigfoot.png) | ![Proforce Hulk](images/armoured_hulk.png) | ![STREIT Spartan](images/armoured_spartan.png) |
| ![DICON Vanquisher](images/armoured_vanquisher.png) | ![Proforce Viper](images/armoured_viper.png) | ![Arquus Dagger](images/armoured_dagger.png) |
| ![MOWAG Piranha](images/armoured_piranha.png) | ![VT-4](images/tracked_vt4.png) | ![Vickers Mk 3](images/tracked_vickers.png) |
| ![Camel (Dongfeng Mengshi CSK141)](images/armoured_camel.png) | | |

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

## Second set: the rest of the Army's list

Thirteen more types (plus a second Dagger profile for the 7.6 t Dagger HD), as data profiles on the same four models. Public data on several of them is thin.
Each profile lists what the sources do **not** give under `reference.not_published`, and those
values are class estimates, not facts. Where sources disagree, the profile's `notes` say which
figure was used.

Driver eye positions (`driver.eye_status`) and the gear ratios of every military type (`gearbox.ratios_status`) are
**engineering estimates**, adopted at the user's instruction on 12 Dec 2026. Each status names the basis: the
transmission family (Allison 3000, Ford 6R140 and so on) or the seated-eye geometry used. Replace them with handbook or
measured values when available. Two Dagger profiles are offered; pick the one that matches the fleet vehicle.

| Profile | Class | Public figures used | Not published (estimated) | Simulated check |
|---|---|---|---|---|
| `dicon_ezugwu_mrap_4x4` | MRAP 4x4 | 6.07 x 2.38 x 2.63 m (brochure), WD615 diesel, 4x4 independent suspension | mass (12 t kerb est.), power (300 hp est.), gearbox, top speed (90 km/h est.), wheelbase | 91 km/h; 15.9 m kerb-to-kerb (16 m RG-31 Mk3 class standard) |
| `proforce_ara_mrap_4x4` | MRAP 4x4 | 6.8 x 2.5 x 2.5 m, 3.5 m wheelbase, 2.07 m track, 19 t gross, 3 t payload, Cummins 300 hp, Allison 6-speed auto, 96 km/h | kerb mass, ratios, turning circle. Engine reports conflict (218 to 400 hp) | 97 km/h; 15.9 m (16 m class standard) |
| `proforce_ara2_mrap_4x4` | MRAP 4x4 | 7.1 m long, 3.3 m high, 15 t gross, 442 mm clearance | width, engine, gearbox, top speed (Ara figures assumed), wheelbase | 97 km/h; 17.8 m (18 m class standard) |
| `cs_vp3_bigfoot_4x4` | MRAP 4x4 | 7.58 x 2.48 x 2.90 m, 15 t, 260 hp, 1,100 Nm, 92 km/h (100 and 110 also reported) | gearbox, wheelbase, kerb mass | 92 km/h; 17.6 m |
| `proforce_hulk_4x4` | MRAP 4x4 | 6.5 x 2.55 x 2.8 m, 14.5 t gross, YaMZ-536 360 hp, 5-speed manual, 100 km/h (Spartak figure) | kerb mass, ratios, wheelbase | 100 km/h; 17.8 m (18 m class standard) |
| `streit_spartan_4x4` | Protected 4x4 (F-550) | 6.02 x 2.44 x 2.38 m, 5,200 kg curb, 6,000 kg combat, Ford 6.7 V8 400 hp / 1,085 Nm, automatic, 110 km/h | wheelbase, turning circle | 109 km/h; 15.8 m |
| `dicon_vanquisher_4x4` | Light APC 4x4 | **Nothing published for the Vanquisher.** Press reports say it appears to be an armoured Land Cruiser 70-series, so the LC79 double-cab chassis is used (3.18 m wheelbase, 1VD-FTV 151 kW / 430 Nm, 5-speed manual) | everything specific to the vehicle; 3.9 t kerb is an estimate. LC79 standard adopted: 3.909 final drive, 12.6 m turning circle | 141 km/h; 12.7 m |
| `proforce_viper_4x4` | Light APC 4x4 (F-550) | 6.48 x 2.45 m, 7,000 kg curb, 1,500 kg payload, 6.7 V8 330 hp, 6-speed auto, 120 km/h (garbled source) | height, wheelbase. Janes reports a different 4.5 L / 9 t version: confirm which is in service | 119 km/h; 16.3 m |
| `arquus_dagger_4x4` | Light armoured 4x4 | 5.5 t gross, 170 hp, automatic, 105 km/h (110 also reported), about 4.6 x 2.3 x 2.2 m | kerb mass, wheelbase, exact dimensions | 104 km/h; 12.3 m |
| `arquus_dagger_hd_4x4` | Light armoured 4x4 (Dagger HD) | 7.6 t gross, 2 t payload, 5-door (Nigerian Army delivery report) | everything else: scaled from the 5.5 t Dagger (4.9 m long, 2.9 m wheelbase, 5,600 kg kerb, same 170 hp driveline, lower final drive) | 99 km/h; 13.0 m |
| `mowag_piranha_8x8` | Wheeled APC 8x8 | first-generation 8x8: Detroit Diesel 6V-53T 275 hp, Allison MT-653, 100 km/h, family mass from 9.3 t | Nigerian variant figures, mass (11.5 t est.), axle positions | 100 km/h; front two axles steer |
| `vt4_mbt` | Main battle tank | 52 t, 1,200 hp at 2,300 rpm, Ch1000B 6-speed automatic, 70 km/h, 3.44 m wide, 10.1 m with gun | hull length, track width and contact length, whether it pivots in neutral (set to **no**) | 72 km/h; 92 kPa ground pressure |
| `vickers_mk3_mbt` | Main battle tank | 40 t, 12V-71T 720 hp, TN12 automatic, 50 km/h (60 also reported), hull 7.56 x 3.24 m, track 2.53 m, 0.79 to 0.89 kg/cm² | track width and contact length (set to give the published ground pressure) | 51 km/h; 88 kPa; neutral pivot 154° in 9 s |
| `dongfeng_mengshi_csk141_4x4` | Protected 4x4 ("Camel") | 5.8 x 2.4 x 2.0 m, 6,300 kg gross, 1,200 kg payload; 200 hp turbodiesel and 135 km/h from one database entry only | kerb mass (sources conflict: 4,000 or 6,300 kg; 5,100 kg used), gearbox, top speed (120 km/h used), wheelbase (4.0 m reported belief) | 119 km/h; 16.4 m |

The **Camel** on the Army's list is the Dongfeng Mengshi CSK141, as identified by the Army
(11 Dec 2026). Public sources call it a light protected vehicle (export name CS/VN11).

The off-road lessons stay on their first-set vehicles. To run a course in another type, copy the
lesson and change its `"vehicle"` line.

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
- **Blackout lights and night vision** (`'` and `/`): light discipline, goggles head out and the night
  periscope hatch down. See [BLACKOUT.md](BLACKOUT.md).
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

## Adding or correcting a type

Each type is one JSON file in `data/vehicles/` on the model of its class. Copy the nearest
profile, put in the type's figures, list the sources, keep `validation_status` PROVISIONAL until
the figures come from the fleet's own documentation, and run `ids_headless --validate-vehicle`
until the top speed and turning match the reference figures. When the Army's own data arrives,
replace the estimates named in `reference.not_published` first.

| Class | Model profiles |
|---|---|
| MRAP / protected 4x4 | `streit_typhoon_4x4`, `otokar_cobra_4x4` |
| Wheeled APC 8x8 | `btr_3u_8x8` |
| Tracked APC | `vp1_type89_tracked` |
| Main battle tank | `t72_mbt` |

### Body shape options

The viewer builds each body from the profile: `dimensions`, `body_sections` (cab and bonnet
heights), axles, tyres and the driver's vision blocks. These optional `render` keys give each type
its own outline. All shapes are original and generic, with no markings.

| Key | Values | Effect |
|---|---|---|
| `hull` | `mrap`, `light`, `apc`, `tracked_apc`, `mbt` | base shape |
| `nose_length` | metres | length of the sloped nose or bow plate |
| `windscreen_rake` | metres | how far the cab roof edge sits behind the windscreen base |
| `side_taper` | metres | how far the upper side walls lean in |
| `roof` | `none`, `hatch`, `ring`, `enclosed`, `twin`, `turret` | roof equipment: hatches, an open ring with shield plates, one or two enclosed cupolas, or the APC turret housing. No weapons are drawn on the new ones. |
| `turret_scale` | number | size of the APC turret housing |
| `side_windows` | count | armoured windows along each side of the troop compartment |
| `spare_wheel`, `grille` | true / false | rear spare wheel; radiator grille on commercial-chassis bonnets |
| `turret` (MBT) | `round`, `angular`, `cast` | generic turret shape (visual only) |

Not modelled yet: soft-soil sinkage and bulldozing (soil strength is there, sinkage is not), track
throwing, wading and swimming, the exact steering units of individual tanks, central tyre
inflation, and real Army training-area layouts.
