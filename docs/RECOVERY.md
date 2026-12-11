# Recovery training: towing and winching

Two recovery drills, each with a lesson on a generic recovery training area (`data/maps/recovery_training_area.json`). The layout is representative only: replace it with the Army's training area when it is available. Every equipment figure here is **PROVISIONAL** until the Army's recovery equipment data is confirmed.

## Towing a broken-down vehicle

The lesson places a **casualty**: a vehicle that has broken down (engine failure by default, so it has no power steering and its brake servo runs out). A simulated crew member, the steersman, sits in it. The steersman steers the casualty after the towing vehicle, brakes about 0.6 s after the towing vehicle brakes, and also brakes to keep a rope taut when the casualty runs up on it.

The trainee:

1. Reverses up to the casualty until the towing eyes are close enough: within the rope length for a rope, within 0.5 m of the bar length for a rigid bar.
2. Stops and has the crew attach the tow: **Tab** in the viewer, **Attach tow** on the instructor station, or the command `tow attach`.
3. Switches the hazard lights on, takes up the slack gently and tows at no more than the towing speed.
4. Brakes early and gently, so the casualty does not run into the towing vehicle.
5. Stops with the casualty in the delivery area, applies the handbrake and has the tow removed (`tow detach`, again **Tab**).

How it is simulated: the rope is a spring that only pulls, with its stiffness set by its breaking load and its stretch at break (12 % by default). A bar pushes and pulls at the length it was pinned at. The line acts on the chassis nodes at the rear towing eye of the trainee's vehicle and the front eye of the casualty. A rope that goes slack lets the casualty run into the towing vehicle (contact at 0.4 m between the eyes).

The `towing` rule scores:

| Fault | Default penalty |
|---|---|
| Snatch: a take-up above half the rope's breaking load | 10 |
| Rope or bar failure (above the breaking load) | 30, critical |
| Casualty ran into the towing vehicle | 15 |
| Towing faster than `max_kph` (default 25 km/h), once per time | 5 |
| Towing without hazard lights (after 10 s) | 5 |

With `delivered_area` and `ends_lesson`, the lesson completes when the casualty stands in the area, the tow is off and the handbrake is on.

Lessons: `recovery_tow_rope` (Hilux tows a Hilux on a 4.5 m rope, 5,000 kg breaking load) and `recovery_tow_bar` (Hilux tows a Hiace on a 3 m rigid bar).

## Winch self-recovery

The lesson gives the trainee's vehicle a winch and puts anchor points on the map: trees, and ground anchors (pickets) that give way above their rated pull. In `recovery_winch_mud_bank` the Hilux starts stuck in mud at the foot of a 55 % muddy bank it cannot climb.

The trainee:

1. Stops trying to drive out, keeps the engine running and applies the handbrake.
2. Has the crew run the cable to an anchor and attach it: **Insert** (nearest anchor in reach), the instructor's **Attach nearest**, or `winch attach tree_1`. With **Shift+Insert** or `winch attach tree_2 block` the cable goes out to a snatch block on the anchor and back to the vehicle: twice the pull, half the speed and half the reach.
3. Lines the vehicle up with the anchor, releases the handbrake and winches in (**Page Up**, `winch in`), helping gently in first gear without overrunning the cable.
4. On top, stops, handbrake on, pays out a little to slacken the cable (**Page Down**, `winch out`, then **End** or `winch stop`) and unhooks it (**Delete**, `winch detach`).

How it is simulated: the cable is a steel spring that only pulls, from the fairlead at the front of the vehicle to the anchor. Winching in shortens it at the line speed, which falls from the no-load speed to the full-load speed as the pull rises. At the rated pull the winch stalls. Above twice the rated pull the cable breaks. With the engine off the winch runs at half speed on the battery. The crew cannot rig the cable while the vehicle moves, or unhook it while it carries more than 5 % of the rated pull.

The `winching` rule scores:

| Fault | Default penalty |
|---|---|
| Winch stalled at its rated pull (use a snatch block) | 10 |
| Winching more than 15 degrees off the vehicle's line (`max_fleet_angle_deg`) | 5 |
| Vehicle driven ahead of the winch: slack cable that will snatch | 10 |
| Winching with the engine off | 5 |
| Paying out past the last five wraps on the drum (`reserve_m`) | 10 |
| Cable broke | 30, critical |
| Anchor gave way | 20 |

With `recovered_area` and `ends_lesson`, the lesson completes when the vehicle stands in the area with the cable unhooked.

## Lesson block

```json
"recovery": {
  "casualty": { "vehicle": "vehicles/toyota_hilux.json", "position": [40, 0], "heading_deg": 0,
                "faults": ["engine_failure"], "steersman_reaction_s": 0.6 },
  "tow": { "type": "rope", "length_m": 4.5, "breaking_kg": 5000, "snatch_fraction": 0.5,
           "stretch_at_break": 0.12, "attached": false },
  "winch": { "rated_kg": 4300, "cable_m": 28, "line_speed_no_load_mps": 0.12,
             "line_speed_full_load_mps": 0.017, "height": 0.55, "reserve_m": 1.5,
             "break_factor": 2.0, "max_fleet_angle_deg": 15 },
  "anchors": [ { "id": "tree_1", "kind": "tree", "position": [92, 60], "height": 0.6 },
               { "id": "picket_1", "kind": "ground_anchor", "position": [89, 65], "height": 0.2, "rated_kg": 2500 } ]
}
```

Casualty faults can be `engine_failure`, `brake_failure`, `assist_loss` and `punctureN`. A vehicle profile can carry its own `"winch"` block (same keys); the lesson's block overrides it. The Hilux winch figures are those of a typical 9,500 lb (4.3 t) electric winch with 28 m of wire rope. Armoured vehicles need their real winch figures (rated pull, cable length, line speed, fairlead height) before a winch lesson is written for them.

## Instructor station

When the lesson has a recovery block, a **RECOVERY** panel shows the winch (anchor, mode, cable out, pull against rated) and the tow (type, gap, tension) with buttons for the crew's actions. A refused action (anchor out of reach, eyes too far apart, cable under load) shows its reason at the bottom of the screen.

## Limits

* One trainee per lesson (driver slot 1). Not in shared sessions or under the BeamNG.tech bridge.
* The casualty does not collide with cones, walls or AI traffic; only the tow line and the run-in contact act between it and the towing vehicle.
* The rope, cable and bar have no mass: a slack rope is drawn sagging but does not catch on anything.
* No towing from a semi-trailer, no towing in reverse, no suspended tow (lifting the casualty's front axle).
* Recovery with a second vehicle as the winch anchor, and recovery vehicles (wreckers), are not in this version.
