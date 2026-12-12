# Off-road terrain: sand, mud, water crossings and slopes

This adds the ground that armoured and tactical vehicles meet off the road: soft sand, deep mud, fords and steep slopes. It changes the tyre and track physics, and it adds scoring rules for crossing water and for bogging down.

![MRAP wading through the 0.6 m ford, sand dune ahead](images/offroad_ford.png)

All figures are generic **PLACEHOLDERS** or **PROVISIONAL** values for training. They are not measured data of any vehicle or training area.

## 1. Surfaces

The surface names are `asphalt`, `concrete`, `gravel`, `dirt`, `grass`, `mud` and the new **`sand`**. Use them in a map's `surface_zones`, on road strips, and as `base_surface`. OpenStreetMap roads tagged `surface=sand` now import as sand.

| Surface | Grip (dry) | Wet grip | Rolling resistance | Soft-ground sinkage at 200 kPa |
|---|---|---|---|---|
| dirt | 0.60 | x0.65 | 0.040 | 0.010 (x3 when wet: soft earth) |
| grass | 0.50 | x0.70 | 0.060 | 0.010 |
| mud | 0.35 | x0.90 | 0.100 | 0.060 (x1.3 when wet) |
| sand | 0.55 | x1.10 (damp sand is firmer) | 0.080 | 0.100 (x0.5 when wet) |

**Sinkage.** On soft ground the tyres sink in and push a bow of soil ahead, which adds rolling resistance. The added coefficient grows with the square root of tyre pressure, so a lower pressure (a longer, wider footprint) sinks less. A Hilux at 250 kPa on dry sand meets about 0.19 in total, and a truck on 690 kPa duals about 0.27, which is why trucks bog in sand.

**Tracks.** Tracked vehicles use the Bekker / Janosi-Hanamoto shear model (docs/ARMOURED.md). Sand has cohesion 1 kPa and a friction angle of 30°. Damp sand gains apparent cohesion (x1.7).

## 2. Tyre pressure (central tyre inflation)

The instructor (or a lesson event) sets the pressure of every tyre with `tyres <kPa>`. It is limited to 40 to 130 % of the profile pressure (`pressure_kpa` in the tyre data; 250 kPa for car tyres and 690 kPa for duals if not given). Lower pressure means less sinkage on sand and mud and a softer tyre. It also lowers the speed at which the tyre aquaplanes on a wet road. `info` reports `tyre_kpa`.

## 3. Water crossings (fords)

A map's `water` list describes fords dug into the ground:

```json
"water": [{"id": "ford_0_6", "center": [165, 70], "heading_deg": 0, "length": 30, "width": 12,
           "depth_m": 0.6, "bank_m": 8, "bed": "gravel"}]
```

The ground under the rectangle is dug down to `depth_m` in the middle. The entry and exit banks are `bank_m` long (along `heading_deg`), and the sides are steeper on a narrow crossing. The water surface is level with the surrounding ground. The bed has the surface given in `bed` and is always wet.

While a vehicle is in the water:

* **Buoyancy.** The hull below the water line displaces water (density x g x length x width x immersion x displacement factor). This takes weight off the tyres, so grip falls as the water gets deeper. The vehicle never floats (amphibious operation is not simulated).
* **Drag.** Water resistance is 0.5 x density x 1.0 x immersed area x v². At 10 km/h in 0.6 m of water this is several kN, so fords are crossed at walking pace.
* **Bow wave.** At speed, water piles up at the front, v² / 4g higher than the still water.
* **Air intake.** If the still water plus the bow wave rises above the intake height, water gets into the engine. The engine stops and will not restart (hydrolock) until the instructor sends `clear_faults`.
* **Wet brakes.** Brakes that were under water work at half effect until they are dried by light braking on the move (they also dry very slowly on their own).

`info` reports `water` (`depth_m`, `hydrolocked`, `brakes_wet`) while any of these applies.

### Fording depth per vehicle

Vehicle profiles may carry:

```json
"fording": {"depth_m": 0.7, "intake_height_m": 0.91, "displacement_factor": 0.3, "status": "PROVISIONAL - ..."}
```

| Value | Default when not given (PLACEHOLDER) |
|---|---|
| `depth_m` (safe wading depth) | 1.0 m tracked, 0.8 m protected, 0.6 m trucks and buses, 0.5 m cars |
| `intake_height_m` | 1.3 x `depth_m` |
| `displacement_factor` | 0.6 armoured hulls, 0.3 others (they fill with water) |

Given so far: Toyota Hilux and Prado 0.7 m (Toyota's published wading depth), T-72 1.2 m unprepared (widely published). Every other vehicle uses the class default until its figure is confirmed.

## 4. Steep slopes

The off-road training area already has 40 % and 60 % climbs and 25 % and 35 % side slopes, scored by the `slope_limit`, `descent_control` and `rollover` rules (docs/ARMOURED.md). This adds a 20 % sand dune on the water and sand course. Climbing loose sand needs momentum and a low gear.

## 5. Scoring rules

```json
{"type": "water_crossing", "name": "water_crossing", "max_kph": 8, "min_duration_s": 1.0, "penalty": 5,
 "depth_penalty": 25, "critical_depth": true, "max_stop_s": 5, "stop_penalty": 5,
 "hydrolock_penalty": 30, "critical_hydrolock": true, "dry_within_m": 100, "dry_brake_s": 1.5, "dry_penalty": 3},
{"type": "soft_ground", "name": "soft_ground", "spin_mps": 2.0, "min_duration_s": 3.0, "penalty": 5}
```

| Fault | When |
|---|---|
| crossing water too fast | above `max_kph` (8 km/h) in the water for more than 1 s |
| water beyond the fording depth | deeper than the vehicle's `depth_m` (or the rule's `max_depth_m`); critical by default |
| stopped in the water | standing still in the water for more than 5 s |
| engine drowned | water reached the air intake; critical by default |
| brakes not dried | less than 1.5 s of light braking above 3 km/h within 100 m of leaving the water |
| bogged down | on sand or mud, wheels or tracks spinning above 2 m/s with the vehicle standing still for 3 s |

The report carries `water_crossing_crossings`, `water_crossing_max_depth_m`, `water_crossing_brakes_dried` and `soft_ground_bogged`.

## 6. Map and lesson

The generic off-road training area (`maps/offroad_training_area.json`) gains a water and sand course along y = 70: soft sand (x 45 to 115), a 0.6 m ford (x 150 to 180) and a 20 % sand dune (x 230 to 270). An armoured lane along y = 100 has a 1.0 m ford. The layout is representative only: replace it with the Army training area's real crossings when they are known.

Lesson **`offroad_water_sand`** (DICON Ezugwu MRAP) drives the course: keep a steady speed through the sand, take the ford at walking pace, dry the brakes, climb and descend the dune in gear, and stop in the finish box.

## 7. Limits and open points

* The water surface is drawn flat and opaque. There is no splash or wake effect.
* Buoyancy acts on the whole hull evenly: a vehicle does not tip in a current, and there is no current.
* Sinkage is a rolling-resistance term: wheels do not dig visible ruts or sink deeper while spinning.
* Fording depths, intake heights and every threshold above should be confirmed by the school and from each vehicle's handbook.
