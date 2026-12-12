# Pre-drive vehicle checks (first parade) and fuel

Before driving, the trainee checks the vehicle: fuel, oil, water, damage, electrics and rubber. The instructor, a lesson or a Scenario Editor item plants defects for them to find. The trainee walks round the vehicle on the driver screen, inspects each item, marks it serviceable or defective, tops up what a driver may top up and reports the rest. The check is scored when the trainee says it is complete or moves off, whichever comes first. A defect left in the vehicle then has its real effect on the road: an engine run without oil seizes, a cut tyre bursts, a dry tank stops the engine.

> **PROVISIONAL.** The drill (POWDER / FLOWER), the item list, the wording, the times and every figure below are a generic daily check written from common road-safety practice (POWDER: Petrol, Oil, Water, Damage, Electrics, Rubber) and the "before operation" checks of military preventive maintenance. They are **not confirmed by the Nigerian Army**. Replace them with the Army's own first-parade procedure in `data/predrive/first_parade.json` when it is available; no code change is needed for new items or new reportable states.

![Walk-round on the driver screen: checking a tyre](images/predrive_walkround.png)

## On the driver screen

Press **-** (minus) to open the check. While it is open the keyboard works the check, not the vehicle:

| Key | Action |
|---|---|
| Up / Down | choose an item; the camera walks round to it (items in the cab use the driver's view) |
| Enter | inspect it. It takes a few seconds (2 to 12, by item). The reading appears when the inspection is complete |
| O | mark it serviceable |
| D | mark it as a defect (report it) |
| T | top up or inflate an item marked as a defect, when a driver may do so |
| F | declare the check complete |
| Space, I, V, H, G | handbrake, ignition, lamps, hazards and horn still work, to test them |
| - | close the check |

The check teaches the right order of work, so an inspection is refused (with the reason on screen) when:

* the vehicle is moving;
* the handbrake is off and the item is outside the cab;
* the engine is running and the item is in the engine bay with "engine off" (engine oil, coolant, fan belt);
* the ignition is off and the item needs it (fuel gauge, lamps, indicators, battery and warning lamps, horn, wipers).

Leaks show as puddles under the vehicle (black oil, green coolant, brown brake fluid, fuel with a sheen), so an attentive trainee sees them even before opening the check. When a lesson needs a check, a banner says so until it has been done. The fuel gauge sits under the gear indicator, and the **FUEL** lamp lights below an eighth of a tank.

The check runs at the station that simulates the vehicle (a single station or driver slot 1 of a hosted session). A station joined to a shared session (`ids_viewer --join`) cannot do it yet.

## Items

| Letter (POWDER) | Item | Defects that can be planted (severity) |
|---|---|---|
| P | Fuel level | low: below a quarter tank (top up) |
| P | Fuel tank, cap and lines | leak (unfit) |
| O | Engine oil | low (top up), leak (unfit) |
| O | Brake and clutch fluid | low (top up), leak (unfit) |
| W | Coolant (radiator) | low (top up), leak (unfit) |
| W | Screen washer | empty (top up) |
| D | Body, doors and load | damaged (report) |
| D | Windscreen and windows | cracked (report) |
| D | Mirrors | broken (unfit) |
| E | Head, side and tail lamps | failed (unfit) |
| E | Indicators and hazard lamps | failed (unfit) |
| E | Battery and warning lamps | flat (unfit) |
| E | Horn | failed (report) |
| E | Wipers | failed (report) |
| R | Fan belt and hoses | slack (unfit) |
| R | Tyre on every wheel station (`tyre_0` front left, `tyre_1` front right, `tyre_2` rear left ...) | low (inflate), cut sidewall (unfit), worn tread (unfit) |
| R | Track, pins and tension, left and right (tracked vehicles, instead of tyres) | slack (unfit), damaged (unfit) |

Severity: **top up** = the driver puts it right; **report** = report it, the vehicle may still be driven; **unfit** = report it and do not drive the vehicle until a fitter repairs it (`predrive repair ITEM` from the instructor). With the FLOWER drill the same items are grouped F (fuel), L (lights), O, W, E, R, then D. A twin-tyred axle end is one item ("Twin tyres").

The fuel level item reads the real tank: it is a defect whenever there is less than a quarter of a tank (PROVISIONAL standing order), however it got there.

## What a defect left in the vehicle does

All times and figures are PROVISIONAL training values (`core/src/predrive.cpp`).

| Defect | Effect |
|---|---|
| Engine oil low | Oil pressure lamp after 4 minutes of running, the engine seizes after 10 (a leak: 1.5 times faster). A seized engine will not restart until repaired |
| Coolant low / fan belt slack | Temperature lamp after 5 minutes, limp mode (half power) after 8, engine failure after 15 (a leak: twice as fast; a slack belt a little slower) |
| Brake fluid low | Spongy pedal: 85 % of the braking |
| Brake fluid leak | 80 % at once, falling to 25 % over 5 minutes of driving |
| Fuel leak | Loses 0.5 litre a minute |
| Battery flat | The starter does not turn |
| Lamps failed | Head lamps and main beam stay dark whatever the switch says (night lessons score this as driving without lights) |
| Indicators failed | Indicators and hazard lamps do not flash |
| Horn / wipers failed | Silent / do not move |
| Tyre low | 55 % of its pressure: softer, squirms in corners |
| Tyre cut | Bursts after about 600 m, or about 150 m above 50 km/h (a blowout, docs/FAULTS.md) |
| Tyre worn | 75 % of the grip |

Engine seizure, overheating failure, a cut tyre bursting and running out of fuel are logged and raise a fault event, so a `fault_response` rule with `"event": "any"` scores the stop that should follow.

## Fuel

Every vehicle now carries fuel. It is used in proportion to the work the engine does (PROVISIONAL specific consumption: 0.245 kg/kWh petrol, 0.205 kg/kWh diesel, on the engine's gross power; this gives about 8 L/100 km for the Hilux at a steady 60 km/h). In the last litre the engine surges as the pick-up draws air, then it stops and will not restart. A petrol engine restarts once there is fuel; a **diesel that ran dry also needs its fuel system bled** (`fuel bleed`) before it will start.

Tank sizes are in the vehicle profiles (`"fuel": {"tank_l": ..., "status": ...}`):

| Vehicle | Tank | Source |
|---|---|---|
| Toyota Hilux | 80 L | Toyota published figure (PROVISIONAL) |
| Toyota Prado 2.7 | 87 L | Toyota published figure, main tank (PROVISIONAL) |
| Toyota Hiace | 70 L | Toyota published figure (PROVISIONAL) |
| Toyota Coaster | 95 L | Toyota spec sheet (PROVISIONAL) |
| TATA LPT 1618 | 350 L | Tata Motors spec sheet (PROVISIONAL) |
| TATA LPT 1613 | 160 L | comparable vehicle, not an LPT 1613 figure |
| TATA LPS 4018 | 365 L | comparable vehicle, not an LPS 4018 figure |
| Others (armoured, trailers) | about 4 % of the kerb mass in litres | PLACEHOLDER until the Army's figures are known |

A lesson sets the fuel at the start with `"fuel": {"fraction": 0.5}` or `{"litres": 20}`, and `"rate": 40` makes the engine use fuel 40 times faster than real, so a running-dry drill fits on a training ground.

## Scoring

The check is scored once, when the trainee declares it complete or moves off (more than 1 m/s, or 2 m from the start). It is scored at move-off when the lesson requires a check, the instructor started one, the trainee began one, or any defect is planted.

| Event | Penalty (PROVISIONAL) |
|---|---|
| A defect not reported (marked serviceable or not checked) | 10 |
| An unfit defect not reported | 15, critical |
| Reported a defect that is not there | 3 |
| Reported a top-up item but did not top it up | 5 |
| Required check: moved off without checking anything | 30 |
| Required check: items not checked | 2 each, at most 20 |
| Drove off in a vehicle reported unfit (still unrepaired) | 25, critical |

A critical event ends the lesson. A lesson that wants the trainee to feel the consequence of a missed defect sets `"missed_unfit_critical": false`. All values can be changed per lesson in the `"scoring"` block, or for every lesson in `data/predrive/first_parade.json`.

The events are ordinary scored events under the rule name **predrive**, so they appear in the event log, the session record, the debrief (numbered faults), the trainee's dashboards and the course reports. The assessment report also carries a `predrive` metric: items checked, defects found and missed, false reports, and how long the check took.

## Lessons

```json
"predrive": {
  "required": true,                 // the trainee must check before moving off
  "finish_on_done": true,           // the lesson ends when the check is declared complete
  "drill": "POWDER",                // or "FLOWER"
  "defects": [{"item": "engine_oil", "state": "low"}, {"item": "tyre_1", "state": "cut"}],
  "skip": ["washer"],               // items left out ("tyre" leaves out every tyre), or "only": [...]
  "scoring": {"missed": 10, "missed_unfit_critical": false}
},
"fuel": {"fraction": 0.1, "rate": 40}
```

Shipped lessons:

| Lesson | Vehicle | What it teaches |
|---|---|---|
| `predrive_first_parade_hilux` | Hilux | The full POWDER check. Oil below MIN, an under-inflated tyre and failed head lamps. Ends when the check is declared complete |
| `predrive_first_parade_truck` | TATA LPT 1618 | A vehicle that is unfit to drive: a coolant leak and a cut tyre, and fuel below a quarter tank. Report, do not drive |
| `predrive_check_and_drive_hilux` | Hilux | Check, refuel, top up and inflate, then drive the main road to the finish. Fuel use is 120 times faster, so a trainee who skips the fuel finds out on the road |

Every other lesson also offers the check: the instructor can plant defects and start it at any time.

## On the instructor station

![First parade box on the instructor's LIVE view](images/predrive_instructor.png)

The **Checks** button on the map turns on the FIRST PARADE CHECK box: every item, the defect planted on it (amber), and what the trainee has marked; a wrong mark shows in red. Below the list: choose an item and one of its defects and **Plant** it; **Repair item** / **Repair all** (the fitter); **Start check** (required) or **Stop check**; the drill; and the fuel (per cent of the tank, how many times faster than real it is used, and **Bleed**). Flat battery, failed lamps, low fuel and running dry also show on the *Active* line under the score.

## Scenario Editor

The catalogue (`data/scenario/catalog.json`) has a **Pre-drive checks** category: *First parade check required* (with the drill), *Plant a vehicle defect* (item and defect), *Fuel in the tank* (per cent and fuel use) and *Fuel runs out here* (a trigger box that empties the tank, with a scored safe stop).

## Commands

```
predrive start [required] | stop | status | drill POWDER|FLOWER
predrive defect ITEM [STATE] | repair ITEM|all
check inspect ITEM | ok ITEM | defect ITEM | topup ITEM | done | status
fuel LITRES | N% | full | rate K | bleed
```

They are recorded with the session, so a replay reproduces the check exactly.

## Screen languages

The check's screen text is in `data/lang/*.json` under `check.*` (item names, readings, refusals, keys). The Hausa, Yoruba and Igbo text is a DRAFT written without a native speaker, like the rest of those files; a native speaker who knows the vehicle terms should check it.

## Code and tests

* `core/include/ids/predrive.h`, `core/src/predrive.cpp`: items, commands, effects, scoring. Fuel is in `Vehicle` (`core/src/vehicle.cpp`).
* `apps/viewer/main.cpp`: the check panel, walk-round camera, puddles and fuel gauge. `apps/instructor/main.cpp`: the box over the map.
* `tests/test_predrive.cpp` (`ids_predrive_tests`): item lists per vehicle, inspection conditions, a thorough, a careless, a skipped and a partial check, the unfit truck, every defect's effect, fuel use and running dry (petrol, and diesel with bleeding), the check-and-drive lesson with replay, and the catalogue.

## Open questions for the Army

* The Army's own first-parade drill: its name, items, order and wording, and whether the driver records it on a form (a work ticket or vehicle log book) that the simulator should reproduce.
* Which defects a driver may put right, which go to the MT fitter, and the standing order for minimum fuel before a detail.
* Penalties and which misses fail the lesson.
* Fuel tank sizes and consumption of the armoured fleet.
