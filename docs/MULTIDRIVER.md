# Shared driving: several trainees, AI traffic and pedestrians

Several driver stations can now drive in one world at the same time, on real roads, among AI traffic and pedestrians. Each trainee drives their own route lesson and is scored on it, plus on how they deal with other road users: following distance, giving way at junctions, giving way to pedestrians, and collisions. Everything stays deterministic, so every shared session replays exactly and the replay is verified against the recorded state hash.

## What you get

* **Shared lessons** (`data/lessons/shared_*.json`): a list of driver slots, each one an ordinary route lesson with its own vehicle, start, finish and rules. All slots must use the same map.
* **AI traffic** on the imported road network: cars, minibuses (danfo/korope style), tricycles (keke) and trucks. They keep right, stay in lane, follow the posted limits (anything from 5 to 200 km/h), slow for bends, keep a time gap to the vehicle in front, stop at give-way lines and take turns at junctions. On multi-lane roads they turn right only from the right-hand lane and left only from the left-hand lane.
* **Pedestrians** on footways beside the roads. They cross at random points, look for a gap, and some (12 % by default) accept gaps that are too short. They stop for a vehicle that is about to hit them if they can.
* **Interaction scoring** for each trainee, on top of their route lesson's own rules (see below).
* **One host, several stations.** The host PC runs the whole world (every trainee's soft-body vehicle, the traffic and the scoring) and records it. Each driver station sends its wheel and pedals and draws the world from the host's updates. The instructor station connects to each slot exactly as it connects to a single station today.
* **Single-PC mode.** Any shared lesson also runs on one PC: you drive one slot, and the other slots get reference drivers (or stay parked).

## Shipped lessons (real Kaduna roads only)

All on the central Kaduna map built from the OpenStreetMap export (see [ROADS.md](ROADS.md)).

| Lesson | What it is |
|---|---|
| `shared_kaduna_traffic` | Four stations: Station 1 `route_kaduna_unguwar_sarki` (Hilux), Station 2 `route_kaduna_ali_akilu` (Hiace), Station 3 `route_kaduna_waziri_pategi` (Coaster), Station 4 `route_kaduna_ali_akilu_north` (TATA LPT 1618). 28 AI vehicles and 36 pedestrians, traffic seed 2026. Stations 2 and 4 share the Ali Akilu Road dual carriageway. |
| `traffic_kaduna_unguwar_sarki` | One driver (route 1, Hilux) in traffic: 24 vehicles and 30 pedestrians. Use it on a single station. |
| `route_kaduna_waziri_pategi` | New route lesson: Waziri Rd to Ahman Pategi Rd, about 620 m, Coaster. |
| `route_kaduna_ali_akilu_north` | New route lesson: Alkali Rd to the north end of Ali Akilu Rd, about 710 m, TATA LPT 1618. |

Both new route lessons were made with `ids_roadimport route` on the shipped map, as for the first two.

## How to run

Run every command from the folder that holds `data/`. All PCs must have the same `data/` folder (same lessons, map and vehicles).

**One PC (try it out):**
```bash
# watch all four reference drivers in traffic, scores printed at the end
ids_headless --lesson data/lessons/shared_kaduna_traffic.json --auto --log --report shared.json --record shared_rec.json
ids_headless --replay shared_rec.json          # re-simulates the whole shared world and checks the state hash

# drive Station 1 yourself; the other three slots get reference drivers
ids_viewer --lesson data/lessons/shared_kaduna_traffic.json
ids_viewer --lesson data/lessons/shared_kaduna_traffic.json --others-parked   # the other vehicles stay parked
ids_viewer --lesson data/lessons/traffic_kaduna_unguwar_sarki.json            # one trainee, traffic only
```

**Several PCs on the training network:**
```bash
# host PC (no screen needed). Slots without a joined station keep their vehicle parked;
# add --auto to give those slots reference drivers instead.
ids_headless --lesson data/lessons/shared_kaduna_traffic.json --serve

# each driver station: its own slot. Use the host's numeric IPv4 address.
ids_viewer --join 192.168.1.10 --slot 0 --devices data/devices/station.json    # Station 1
ids_viewer --join 192.168.1.10 --slot 1 --devices data/devices/station.json    # Station 2
ids_viewer --join 192.168.1.10 --slot 2 --devices data/devices/station.json    # Station 3
ids_viewer --join 192.168.1.10 --slot 3 --devices data/devices/station.json    # Station 4

# instructor station: one tab per slot (ports 9100 + slot)
ids_instructor --station 192.168.1.10:9100 --station 192.168.1.10:9101 --station 192.168.1.10:9102 --station 192.168.1.10:9103
```

Slots count from 0, so `--slot 0` is Station 1. Each slot uses UDP port 9100 + slot on the host (change the base with `--instructor-port`), for both its driver station and its instructor tab. Open UDP 9100–9103 inbound on the host firewall (one port per slot).

On a joined station the dashboard, mirrors and force feedback work as usual. The lesson panel shows that slot's score and the host's event log. If the host stops answering, the panel says **NO CONNECTION TO HOST**. Pause, e-stop, restart and lesson changes come from the instructor station (F3 and F4 are disabled on a joined station). When the instructor loads another lesson, the stations follow automatically.

If a station stops sending (cable pulled, PC crashed), the host treats it like a lost pedal set: after 0.5 s that vehicle makes a controlled stop and the log says so. After 10 s the slot counts as left and another station can join it. If the wheel or pedals of a joined station fail, it stops sending, so the same controlled stop happens.

**Instructor station.** Every tab of a shared session shows that slot's trainee, telemetry, log and controls, exactly as for a single station. The tabs are labelled with the slot names from the lesson. The map also shows the AI traffic (blue-grey, red when crashed), pedestrians (white, orange while crossing, red when hit) and the other trainees (green, labelled). Commands such as faults, penalties, payload and trainee apply to that tab's slot only. Pause, resume, e-stop and wet apply to the whole shared session. Saving a tab's run to records keeps that trainee's report together with the full shared recording, so the replay shows everything that happened around them.

## Scoring

Each slot is scored by its own route lesson (lane position, speed, signals, finish and so on), plus these interaction rules from the shared lesson's `interaction` block:

| Rule | Default | Meaning |
|---|---|---|
| `following_distance` | -3 | Time gap to the vehicle ahead in the same lane under 2 s (3 s for vehicles over 3.5 t, such as the Coaster and the TATA) for 3 s or more, above 25 km/h. Scored again only after 3 s with a safe gap. |
| `give_way` | -10 | The trainee pulled out or cut in so that an AI vehicle had to brake hard (more than 3.5 m/s²), or entered a junction when the AI vehicle had priority. An AI driver who misjudged a trainee who had priority does not count against the trainee. |
| `pedestrian_give_way` | -10 | Passing a crossing pedestrian with less than 1.5 m clearance at 8 km/h or more. |
| `collision` | lesson's rule | Contact with an AI vehicle or a pedestrian, through the route lesson's own `collision` rule. It is critical by default (`critical_collision`), and in all the shipped routes. |

Reports gain the metrics `min_headway_s`, `time_too_close_s`, `give_way_faults` and `pedestrian_faults`. The headless report of a shared run lists one report per slot under `drivers`.

## Shared lesson format

```json
{
  "id": "shared_kaduna_traffic",
  "title": "Shared drive: central Kaduna with traffic (4 stations)",
  "level": "intermediate",
  "drivers": [
    {"lesson": "route_kaduna_unguwar_sarki", "label": "Station 1"},
    {"lesson": "route_kaduna_ali_akilu", "label": "Station 2", "vehicle": "toyota_hiace"}
  ],
  "traffic": {
    "seed": 2026, "vehicles": 28, "pedestrians": 36,
    "active_radius_m": 650, "careless_pedestrian_share": 0.12,
    "mix": {"car": 0.55, "minibus": 0.25, "tricycle": 0.12, "truck": 0.08}
  },
  "interaction": {
    "following": {"min_headway_s": 2.0, "heavy_headway_s": 3.0, "min_speed_kph": 25, "min_duration_s": 3, "penalty": 3},
    "give_way": {"penalty": 10, "critical": false},
    "pedestrians": {"clearance_m": 1.5, "min_speed_kph": 8, "penalty": 10, "critical": false}
  }
}
```

* `drivers[]`: one entry per slot. `lesson` is the id of a lesson in `data/lessons`, `label` is the name shown everywhere, and the optional `vehicle` swaps the vehicle profile. Up to 16 slots. All the lessons must use the same map.
* `traffic`: optional. Other keys, with their defaults: `spawn_min_distance_m` 90, `initial_min_distance_m` 35, `speed_factor_min` 0.85 and `speed_factor_max` 1.02 (the share of the posted limit each AI driver aims for), `time_headway_s` 1.6, `min_gap_m` 2.5, `max_accel` 1.6, `comfort_decel` 2.2, `corner_lat_accel` 2.2, `crossing_interval_min_s` 25, `crossing_interval_max_s` 120, `join_tolerance_m` 12. Up to 120 vehicles and 120 pedestrians. Traffic lives within `active_radius_m` of any trainee. Vehicles that drive out of that area come back at least `spawn_min_distance_m` from every trainee, never on the road straight ahead of one.
* `interaction`: optional; the defaults are as above.
* Any ordinary lesson can also take `traffic` and `interaction` blocks to get traffic with one driver, like `traffic_kaduna_unguwar_sarki` does (it then only needs `drivers` with one entry).

Change `seed` to get a different (but repeatable) traffic pattern. The same seed and the same driver inputs always give the same session.

## How the traffic works (short version)

The traffic system builds a lane graph from the map's imported lanes, using the same join rule as the route planner (lane ends within 12 m, no turn sharper than 120°). Where lanes meet, it groups the lane ends into junctions, joins them with smooth connector paths, and works out which paths cross. Each approach gets a give-way line far enough back that a waiting vehicle does not block crossing traffic. Priority at a junction goes to the road with the higher limit, then to traffic going straight on, then to traffic from the right.

AI vehicles use a car-following model (IDM) for the vehicle ahead, whether it is AI or a trainee, and a gap-acceptance check at every junction. For trainees they also predict the path from the trainee's speed and yaw rate, and use the indicators to guess the turn. They give way to a trainee who is about to enter the junction, and they will not stop in the middle of a junction if they are already committed. If a trainee stops across an AI vehicle's path in a tight junction for 12 s, the AI vehicle leaves the scene instead of waiting forever.

AI vehicles and pedestrians are kinematic (they follow their paths exactly), but they collide physically with the trainees' soft-body vehicles: a trainee vehicle that hits an AI vehicle is pushed back and deforms, and the AI vehicle stops. A pedestrian who is hit falls and stays down.

The reference driver (`--auto`, and the other slots in single-PC mode) gets speed advice from the traffic: it follows the vehicle ahead, stops for crossing pedestrians, and waits at junctions for gaps. It is a demonstration driver, not a model trainee. In the test runs it sometimes forces an AI vehicle to brake, and that is scored as a give-way fault, which is what the scoring is meant to catch.

## Replay and records

The host records every slot's inputs, every instructor command (with its slot), and the traffic seed. A replay of any slot's recording re-simulates the whole shared world and checks the final state hash, so it is exact whatever the network timing was. `ids_headless --replay`, the instructor station's replay view and `ids_records` all work as before. The replay follows the slot that the recording was fetched from.

## Network protocol (for integrators)

Each slot N has a UDP port on the host (base + N, default 9100 + N). On that port:

* **Text commands** are exactly the instructor commands in [INTERFACES.md](INTERFACES.md). They apply to slot N. In a recording they appear as `@N <command>` for slots above 0. A host also accepts `@N <command>` on any port.
* `join` (from a driver station) claims the slot and replies with the `info` JSON plus `lesson_id` (the shared lesson to load). A slot held by another station that was active in the last 2 s is refused. `leave` frees it.
* `traffic` replies with `vehicles[]` (`[id, kind, x, y, yaw, speed_kph, crashed]`), `pedestrians[]` (`[id, state, x, y]`, state 0 walk, 1 wait, 2 cross, 3 down) and `trainees[]` (`[slot, x, y, yaw, length, width, label, trainee_id]`).
* **Station → host, binary `IDSI` (36 bytes)**, sent every frame: steering, throttle, brake, clutch, handbrake, gear, automatic selector and a button bitfield. The host applies the latest one at its next 10 ms tick and records it.
* **Host → station, every tick:** `IDSW`, a world snapshot (time, status, then 24 bytes per AI vehicle and 20 bytes per pedestrian), and one `IDSB` per trainee vehicle (status flags, score, the 160-byte telemetry packet, then node positions and wheel states, so the soft body and any damage are drawn exactly).

The packet layouts are in `core/include/ids/station_net.h`. All are packed little-endian.

## Performance

On the build PC the host runs the four-driver session (four soft-body vehicles at 2 kHz, 28 AI vehicles, 36 pedestrians) at about 3.5 times real time on one core. A station PC only draws. Each station receives about 5 KB per tick with four trainees and this traffic (about 500 KB/s, or 4 Mbit/s), which is fine on a wired LAN. Wi-Fi is not recommended for driver stations.

## Limits and next steps

* Tested on Linux here with the host and stations on one PC over loopback. It has not yet been run across real PCs or on Windows. Do a LAN trial before a course.
* Traffic signals, STOP and GIVE WAY signs, NO ENTRY and speed-limit signs are obeyed where the map has them ([SIGNALS.md](SIGNALS.md)). The Kaduna export has none tagged, so on the shipped lessons priority is decided by the rules above until the real ones are added in the Road Studio. No roundabout rules yet, and pedestrians do not yet use zebra crossings.
* AI vehicles do not overtake or change lanes between junctions.
* The host must be given as a numeric IPv4 address (no host names yet).
* Joined stations show the host's state about one network delay late. On a LAN this cannot be seen.
