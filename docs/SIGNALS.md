# Traffic signals and road signs

IDS models traffic signals, STOP and GIVE WAY signs, NO ENTRY signs, speed-limit signs and zebra crossings on imported road networks. AI traffic obeys them, the reference driver obeys them, and lessons score a trainee who runs a red light or rolls through a STOP sign.

![Waiting at a red light](images/signals_driver.png)

*Screenshots use the synthetic test junction in `tests/roadnet/signals_test.osm`, not a real Kaduna junction.*

## Where the signals and signs come from

Only from real data. IDS never invents signals or signs.

1. **OpenStreetMap.** When the `.osm` file you import has them, they come in automatically: `highway=traffic_signals`, `highway=stop`, `highway=give_way`, `highway=crossing` with `crossing=zebra` (or `marked`, `uncontrolled`, `traffic_signals`), and `traffic_sign=*` nodes for NO ENTRY and speed limits (`traffic_sign=maxspeed` + `maxspeed=60`, or codes such as `DE:274[60]`). `direction=forward|backward` (also `traffic_signals:direction`, `traffic_sign:direction`) is honoured.
2. **OpenDRIVE.** `<signal>` records on roads and `<controller>` groups are read and written. Type codes follow the catalogue most tools use: `1000001` traffic light, `206` STOP, `205` GIVE WAY, `267` NO ENTRY, `274` speed limit (value in km/h), `350` pedestrian crossing.
3. **Road Studio.** An instructor who knows a junction places the real signals and signs on the map (see below). They are saved as the same OpenStreetMap tags, so the file stays standard and could even be contributed back to OpenStreetMap.

The shipped Kaduna export (`data/maps/osm/kaduna_unguwar_sarki.osm`) has no signals or signs in it, so the Kaduna maps and lessons have none until someone adds the real ones.

### How a control is applied

* **On a junction node** (where roads meet) a control governs every approach to that junction. A STOP or GIVE WAY sign there governs only the approaches from the lesser roads (by OSM road class), unless all roads are of the same class or the node has `stop=all`. The stop line is set back from the junction centre so it is clear of the crossing road.
* **Between junctions** a control governs the direction its `direction` tag names. Signals and crossings without a direction govern both directions; a STOP or GIVE WAY sign without one governs the traffic heading towards the nearer junction.
* **Signal groups.** Signals within 45 m of each other run as one junction. Approaches on the same axis share a phase, so opposite approaches go together and the crossing road waits. Each group runs a fixed-time plan: green, amber, all-red, then the next phase. OSM has no timings, so the defaults come from `data/roads/nigeria_defaults.json` (`"signals": { "green_s": 25, "amber_s": 3, "all_red_s": 2 }`). These are placeholders: set them to the real junction timings.
* **Speed-limit signs** set the limit of the lanes they stand on (that lane section, in that direction).

## Look (FRSC / Vienna Convention)

| Control | What the driver sees |
|---|---|
| Traffic signals | Three-lamp head (red, amber, green) with a black backplate and white border on a post at the kerb, and a solid white stop line |
| STOP | Red octagon with white STOP, solid white stop line |
| GIVE WAY | Inverted red-bordered triangle, double broken give-way line |
| NO ENTRY | Red disc with a white bar |
| Speed limit | White disc, red ring, black number |
| Pedestrian crossing | Blue square sign with a white triangle and pedestrian on both kerbs, zebra stripes across the road |

The sign art is drawn by the program (original artwork, no third-party images). Lamps glow with the lit shader, so they read clearly in the driver view and the mirrors.

![Road Studio signs tool](images/roadstudio_signs.png)

## Placing signals and signs in the Road Studio

1. Open the project (`ids_roadstudio --open <name>`) and press **Signs**.
2. Pick the control (Traffic signals, STOP sign, GIVE WAY sign, Zebra crossing, NO ENTRY sign, Speed limit sign) and the direction it applies to. The arrows on the map show each road's drawing direction: **Along road** = that way, **Against** = the other way, **Both ways** = both.
3. Optionally type a **Source** (survey date, photo reference, your name). It is kept with the sign as `ids:source` and travels into the built maps as the control's source.
4. Click the road where the signal or sign stands. Clicking a junction puts the control on the junction node. Clicking an icon selects it; **Delete** removes it.
5. Press **Save map**. The `.osm`, `.xodr` and `.json` maps are rebuilt, and lessons on that map pick the controls up at their next start.

Place only signals and signs that exist on the real road.

## Scoring

Every lesson scores controls on its map. Defaults (all optional, in the lesson's `"controls"` block):

```json
"controls": { "enabled": true,
              "red_light":   { "penalty": 25, "critical": true },
              "amber_light": { "penalty": 5,  "critical": false, "stop_decel": 3.0 },
              "stop_sign":   { "penalty": 15, "critical": false, "stop_kph": 2 },
              "no_entry":    { "penalty": 25, "critical": true } }
```

* **red_light**: the front of the vehicle crosses the stop line while the signal shows red. Critical by default (the lesson fails).
* **amber_light**: crossing on amber when, at the moment the amber came on, the driver could have stopped comfortably (1 s reaction plus braking at `stop_decel`). Crossing on amber when too close to stop is correct and not scored.
* **stop_sign**: passing the STOP line without coming to a complete stop (at or below `stop_kph`) within 20 m before it.
* **no_entry**: driving past a NO ENTRY sign.

The report's metrics include `red_light_faults`. A shared lesson's `"controls"` block applies to every driver.

## AI traffic and the reference driver

AI vehicles stop at red, stop at amber when they comfortably can, wait at a green that is about to change rather than pull out, make a full stop at STOP lines and then give way, treat a STOP or GIVE WAY approach as the minor road, and do not turn into a road past a NO ENTRY sign. At a signalised junction they ignore crossing traffic that is held by its own red light. Vehicles waiting at a red light are not counted as "impatient", so they do not push in when it turns green.

The reference driver (`--auto`) does the same through `Session::advisorySpeed`: it holds at red, decides once at the start of amber whether it can stop or must go, and stops fully at STOP lines.

## Instructor controls

The instructor map shows each signal head as a dot in its current colour. Under **CONDITIONS**, maps with signals get three buttons for signal-failure drills:

* **Normal**: fixed-time operation.
* **Failed**: all signals dark. Trainees must treat the junction as uncontrolled and give way. No red-light scoring.
* **Flashing**: flashing amber, proceed with caution and give way.

The same as a command: `signals auto|off|flashing`. It is recorded, so replays match, and joined driver stations follow the host.

## Files and interfaces

* Map JSON: `"controls"` and `"signal_groups"` arrays (see `core/include/ids/controls.h`).
* The instructor `traffic` command adds `"signals": [[x, y, heading, aspect], ...]` (aspect 0 green, 1 amber, 2 red, 3 dark, 4 flashing); `info` adds `signals`, `signs` and `signal_mode`.
* Driver-station snapshots carry the signal mode in status bits 3-4. Aspects are a pure function of simulation time, so stations need no extra data.
* Tests: `ids_controls_tests` (import, OpenDRIVE round trip, timing, scoring, reference driver, AI traffic, Road Studio) on the synthetic fixture `tests/roadnet/signals_test.osm`.

## Limits

* Fixed-time plans only (no vehicle-actuated or coordinated timing, no filter arrows, no pedestrian signal heads).
* One signal head per approach, at the near-side kerb.
* Pedestrians do not yet prefer zebra crossings or wait for the signals.
* Speed-limit signs change the limit for their lane section only.
