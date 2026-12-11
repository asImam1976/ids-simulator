# Convoy driving

Several trainees drive as one convoy on one route, mixed with AI vehicles. An AI lead vehicle sets the pace, makes halts and stops at the debus point. Each trainee is scored on keeping their spacing to the vehicle ahead, on staying under the convoy's maximum speed and on keeping their place in the line. Their own driving is scored too, by the driver lesson's usual rules. Convoy lessons are shared lessons (see [MULTIDRIVER.md](MULTIDRIVER.md)), so they run on one PC or on a host with one driver station per trainee, and they replay exactly.

**All spacings, speeds, halts and penalties in the shipped lessons are PLACEHOLDERS.** They are reasonable training values, not the Nigerian Army's convoy standing orders. Replace them once the school confirms its figures (see "Open questions").

## What happens in a convoy lesson

1. **Forming up.** Every vehicle starts in its place in the line on the route, `start_gap_m` (12 m) apart. Trainees do their move-off checks. Nobody is scored on spacing yet.
2. **Moving off.** After `start_delay_s` (25 s), or when the instructor presses **Move off**, the lead pulls away gently at the convoy speed. Each vehicle moves off as the one ahead opens the gap.
3. **On the move.** The lead keeps to the convoy speed and slows for bends. AI followers keep about a third of the way into the spacing band. If any gap opens beyond the band, the lead eases off. At the lost-contact distance it stops and waits, as a convoy commander would.
4. **Halts.** At each `halts` point, the lead stops for `hold_s` seconds. The instructor can also halt the convoy at any time and send it on again.
5. **Debus point.** At the end of the route the lead stops with its front bumper on the end point. A trainee's lesson ends (completed) when they are stopped in their place, within the band behind the vehicle ahead, with the handbrake on for 2 s.

AI convoy vehicles are kinematic, like AI traffic. They are drawn, sent to joined driver stations and treated as solid obstacles. Other AI traffic follows behind them and they stop for traffic, pedestrians and trainee vehicles in their path. A collision with one is scored by the lesson's collision rule.

## Scoring (per trainee)

| Rule | When | Default penalty |
|---|---|---|
| `convoy_spacing` closed up | gap to the vehicle ahead below `min_m` for `close_s` (3 s) while moving | 3 |
| `convoy_spacing` closed up at a halt | stopped less than `halt_min_m` behind the vehicle ahead | 3 |
| `convoy_spacing` dropped back | gap above `max_m` for `far_s` (8 s) | 2 |
| `convoy_contact` lost contact | gap above `lost_m` for `lost_s` (5 s); `lost_critical: true` makes it a fail | 10 |
| `convoy_speed` | above `max_kph` for `speed_s` (3 s) | 3 |
| `convoy_order` | overtook the vehicle ahead | 10 |
| `convoy_debus` | not stopped in place at the debus point by the time limit | 20 |

Each fault is scored once and re-armed when the trainee is back inside the band. The gap is measured along the route, bumper to bumper, so it stays correct on bends. A trainee whose lesson ends early (a critical fault) leaves the convoy, and the vehicle behind closes on the next one ahead.

The report also gets these metrics: `convoy_position`, `convoy_mean_gap_m`, `convoy_time_in_band_pct`, `convoy_min_gap_m`, `convoy_max_gap_m`, `convoy_time_over_speed_s`, `convoy_spacing_faults`, `convoy_lost_contact`.

The shared session's `interaction` rules (two-second following gap, giving way, pedestrians) still apply.

## Shipped lessons (real Kaduna roads only)

| Lesson | What it is |
|---|---|
| `convoy_kaduna_town_loop` | Three stations in TATA LPT 1618 trucks in a six-vehicle convoy: AI lead car, Station 1, AI truck, Station 2, Station 3, AI tail car. Route 1 (Kaduna town loop, 1.08 km), 30 km/h, maximum 40 km/h, spacing 25-60 m, lost contact at 120 m, one 25 s halt at 560 m. |
| `convoy_kaduna_single` | One station as the second vehicle of four (AI lead, trainee, AI truck, AI tail) with AI traffic and pedestrians. Same route and figures, 20 s halt. |
| `convoy_kaduna_driver` | The driver lesson both use: TATA LPT 1618, route 1 rules (move-off procedure, posted limits, lane position, keep right, stall, smooth braking, collision), no finish box. |

The route is the shipped Kaduna town loop, which is short for a convoy. When longer real routes are imported, point `route_lesson` at them.

## How to run

```bash
# watch it: three reference drivers in the convoy, scores and convoy events in the log
ids_headless --lesson data/lessons/convoy_kaduna_town_loop.json --auto --log --report convoy.json --record convoy_rec.json
ids_headless --replay convoy_rec.json

# drive Station 1 yourself on one PC (the other stations get reference drivers)
ids_viewer --lesson data/lessons/convoy_kaduna_single.json
ids_viewer --lesson data/lessons/convoy_kaduna_town_loop.json

# classroom: host plus one driver station per trainee (UDP 9100 + slot), as for any shared lesson
ids_headless --lesson data/lessons/convoy_kaduna_town_loop.json --serve --auto
ids_viewer --join 192.168.1.10 --slot 0      # Station 1; --slot 1, --slot 2 for the others
ids_instructor --station 192.168.1.10:9100 --station 192.168.1.10:9101 --station 192.168.1.10:9102
```

The driver station panel shows a convoy line when the session runs on that PC: place in the line, gap to the vehicle ahead and the band to keep (orange when outside it). A joined station sees the convoy faults in its event log.

## Instructor controls

The instructor station shows a **CONVOY** box on the right of the live view for any convoy lesson. It shows the convoy state, where the lead is on the route, every member's gap, and these controls:

* **Move off / Move**: start the convoy before the start delay, leave a halt early, or move on after a halt order.
* **Halt**: the lead stops at a comfortable rate and the convoy closes to halt spacing.
* **Set km/h**: change the convoy speed (the maximum is raised to match if needed).
* **Set gaps**: change the spacing band.

The same commands work over UDP or from scripts: `convoy` (status), `convoy go`, `convoy halt`, `convoy speed KPH`, `convoy max KPH`, `convoy spacing MIN MAX`. They are logged and recorded, so replays include them. `info` replies carry a `convoy` status object.

## Writing a convoy lesson

A convoy lesson is a shared lesson with a `convoy` block. Every driver slot must be a member, and members are listed front to back.

```json
"convoy": {
  "route_lesson": "convoy_kaduna_driver",
  "speed_kph": 30, "max_kph": 40,
  "start_gap_m": 12, "start_delay_s": 25,
  "corner_lat_accel": 1.5,
  "spacing": {"min_m": 25, "max_m": 60, "lost_m": 120, "halt_min_m": 8},
  "members": [
    {"ai": "car", "label": "Lead (AI)"},
    {"slot": 0, "label": "Station 1"},
    {"ai": "truck", "label": "AI truck"},
    {"slot": 1, "label": "Station 2"}
  ],
  "halts": [{"at_m": 560, "hold_s": 25}],
  "scoring": {"close_penalty": 3, "far_penalty": 2, "lost_penalty": 10, "lost_critical": false,
              "speed_penalty": 3, "order_penalty": 10, "close_s": 3, "far_s": 8, "lost_s": 5, "speed_s": 3}
}
```

* The route is the first `autodriver` leg of `route_lesson` (default: the first driver's lesson), or an inline `"path": [[x, y], ...]`.
* AI kinds: `car`, `minibus`, `truck`, `artic`. A trainee may lead (`{"slot": 0}` first): they then set the pace and are scored on speed only.
* The driver lesson should have no finish box. The convoy ends it at the debus point. Give its `autodriver` leg `"join_nearest": true` (each slot starts part-way along the route) and `"hold_handbrake_s": 4` (the reference driver sets the handbrake at long halts), and a `cruise_kph` a little above the convoy speed so that it can catch up.

## Tests

`ids_convoy_tests` (77 checks): load errors, line-up and forming up, a full three-station reference run (halt, debus point, no collisions, every station completed with no convoy faults), the lead waiting for a trainee who does not move, closed-up scoring for a driver who follows at a normal road gap, instructor commands, and exact replay.

## Open questions for the Army

* Convoy spacing on the move (by day, by night, in towns, on open roads), at halts, and the lost-contact distance.
* Convoy speed, catch-up limit and the penalty for exceeding it.
* Halt drill: what drivers must do at a halt (handbrake, engine, dispersal, dismount), and whether that should be scored.
* Which faults should fail a convoy lesson outright (lost contact, overtaking, collision with a convoy vehicle).
* A longer real route for convoy training, and whether convoys should start from a marshalling area.

Not done yet: blackout or night-vision convoy drills (separate work), convoys on maps without imported lanes (they run, but AI traffic does not), and the convoy line on joined driver stations.
