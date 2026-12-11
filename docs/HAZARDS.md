# Road hazards and hazard perception

Trainees meet the hazards of Nigerian roads: a pedestrian stepping out, goats wandering across, cattle standing in the road, potholes and police or military checkpoints. Hazards come from a lesson or from the instructor during a drive, and the trainee is scored on how quickly they respond.

![Checkpoint with drums, barrier pole and officer, cattle at the roadside](images/hazards_checkpoint.png)

![Goats crossing, a pothole and a checkpoint ahead](images/hazards_goats_chase.png)

All thresholds below are **PLACEHOLDERS** for the driving school to set. They are not taken from Army or FRSC standing orders.

## 1. Hazard types

| Type | What happens | Scored |
|---|---|---|
| `pedestrian` | Someone stands at the kerb and steps out across the road when the trainee is `trigger_s` seconds (default 3) or `trigger_m` metres (default 30) away. | Response time, no response, striking them (critical). |
| `goats` | A small herd (`count`, default 4) grazes at the roadside, then wanders across one after another; one goat stops in the middle for `hold_s` (default 2 s). | Response time, no response, striking a goat (critical). |
| `cattle` | White zebu cattle (`count`, default 2) cross slowly and stand in the road for `hold_s` (default 6 s) before moving on. Cattle are heavy: hitting one is a real collision. | As above. |
| `pothole` | A hole in the road surface (`radius_m` 0.45, `depth_m` 0.12). Only the tyres see it, and a small wheel drops further into it than a big one. | Hitting it above 30 km/h; above 50 km/h a hole 8 cm or deeper punctures the tyre (run-flat inserts and tracks are not punctured). |
| `checkpoint` | A stop line with a red and white barrier pole, an officer, lead-in drums and a drum chicane after the pole. | See section 3. |

People and animals are obstacles in the world, so the vehicle really collides with them. They are drawn with original procedural shapes.

## 2. Response time

A crossing hazard "starts" when the person or animals begin to move. From then on, the trainee's response is the first moment they release the accelerator or apply the brakes. The hazard is scored once, when the trainee passes the crossing point, stops, or the hazard ends:

* **No response** (`hazard_no_reaction`, 10 points): they passed the crossing point above 10 km/h without releasing the accelerator or braking.
* **Late response** (`hazard_late_reaction`, 5 points): the response came more than 1.5 s after the start.
* **Struck** (`hazard_struck`, 25 points, critical): they hit the person or an animal. If the lesson also has a `collision` rule, that rule scores the contact as well.
* A trainee already below 10 km/h when the hazard starts is not scored on response.

The report carries `hazard_responses`, `hazard_mean_reaction_s`, `hazard_late`, `hazard_missed`, `hazard_struck` and `potholes_hit`.

## 3. Checkpoint drill

1. **Approach** at no more than `approach_kph` (default 20 km/h) over the last 30 m. Faster is `checkpoint_approach_speed` (5 points). The trainee display shows *Checkpoint ahead: slow to 20 km/h, dip headlights, stop at the line*.
2. **No main beam** within 60 m (`checkpoint_main_beam`, 3 points): main beam dazzles the officers.
3. **Stop** with the front bumper no more than 10 m short of the line. Passing the line without stopping is `checkpoint_no_stop` (25 points, critical).
4. **Wait to be waved through.** The officer waves after `hold_s` (default 5 s), or when the instructor sends `hazard wave`. Moving off earlier is `checkpoint_moved_early` (10 points). The pole then rises.
5. **Pass at walking pace**: no faster than `through_kph` (default 10 km/h) through the chicane. Faster for more than 1 s is `checkpoint_through_speed` (5 points).

## 4. In a lesson

```json
"hazards": [
  {"type": "pedestrian", "id": "ped1", "position": [203.8, 137.9], "heading_deg": -60.5, "side": "right", "trigger_s": 3.0},
  {"type": "goats", "id": "goats", "position": [288.8, -20.7], "heading_deg": -62.5, "count": 5, "side": "left"},
  {"type": "pothole", "id": "hole", "position": [232.0, -110.1], "radius_m": 0.5, "depth_m": 0.12},
  {"type": "checkpoint", "id": "cp", "position": [100.3, -182.0], "heading_deg": -151.6, "approach_kph": 20, "through_kph": 10, "hold_s": 6},
  {"type": "cattle", "id": "cows", "position": [-102.1, -183.6], "heading_deg": 139.0, "count": 3, "hold_s": 6}
],
"hazard_scoring": {"reaction_ok_s": 1.5, "late_penalty": 5, "no_reaction_penalty": 10, "struck_penalty": 25, "struck_critical": true,
                   "slow_kph": 10, "pothole_kph": 30, "pothole_penalty": 3, "puncture_kph": 50, "checkpoint_zone_m": 60,
                   "checkpoint_approach_penalty": 5, "checkpoint_no_stop_penalty": 25, "checkpoint_no_stop_critical": true,
                   "checkpoint_moved_early_penalty": 10, "checkpoint_through_penalty": 5, "checkpoint_main_beam_penalty": 3}
```

* `position` is the crossing point (on the trainee's lane), the pothole centre or the checkpoint stop line. `heading_deg` is the direction of travel there.
* `side` is the kerb people and animals come from: `right` (the nearside, the default) or `left`.
* Other keys: `trigger_s`, `trigger_m`, `speed_mps` (walking speed), `from_m` (how far from the crossing point they start, default 4.5 m), `count`, `hold_s`, `radius_m`, `depth_m`, `approach_kph`, `through_kph`, `lane_width_m` (checkpoint gap, default 3.5 m).
* Each hazard belongs to the driver whose lesson lists it (shared sessions give each driver their own).

The shipped lesson **`hazards_kaduna_unguwar_sarki`** is the Route 1 town loop on real Kaduna roads with one of each hazard. The hazard positions are training placements, not real locations.

## 5. From the instructor

| Command | Effect |
|---|---|
| `hazard pedestrian [dist] [left\|right]` | a pedestrian `dist` metres ahead of the trainee (default 40) |
| `hazard goats [dist]`, `hazard cattle [dist]` | animals ahead |
| `hazard pothole [dist] [left\|right]` | a pothole in the path of the trainee's right (or left) wheels |
| `hazard checkpoint [dist]` | a checkpoint ahead (default 100 m) |
| `hazard <type> at X Y HEADING` | at a map point |
| `hazard wave` | wave the trainee through the checkpoint they are held at |
| `hazard clear` | remove the hazards the instructor placed |
| `hazard` | list every hazard with its state (and response time) |

Instructor hazards are recorded, so replays reproduce them exactly. Use `@N hazard ...` for driver N of a shared session.

## 6. Reference driver

`ids_headless --auto` and `ids_viewer --auto` slow down for hazards: they ease off as soon as a hazard starts, stop well short of people and animals in the road, wait until they are clear, and follow the checkpoint drill. Both shipped lessons complete without faults this way.

## 7. Limits and open points

* Driver stations joined to a host (`ids_viewer --join`) do not draw hazard figures yet: hazards are simulated and scored on the host and shown on the host's own viewer. The instructor map does not draw them either.
* Hazards follow the heading given, not the road's curve: put crossings and checkpoints on straight sections.
* People and animals walk straight across. They do not react to the horn or to the vehicle.
* Reaction thresholds (1.5 s), speeds and penalties are placeholders.
