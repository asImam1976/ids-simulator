# First Parade (pre-drive vehicle checks) and fuel

First Parade is the driver's inspection of a vehicle before its first use of the day: the driver checks that the vehicle is safe to move, finds defects and reports anything that makes it unserviceable. The instructor, a lesson or a Scenario Editor item plants defects for the trainee to find. The trainee works through six stages on the driver screen, inspects each item, marks it serviceable or defective, tops up what a driver may top up and reports the rest. The check is scored when the trainee says it is complete or moves off, whichever comes first. A defect left in the vehicle then has its real effect on the road: an engine run without oil seizes, a cut tyre bursts, a dry tank stops the engine, a weak parking brake lets the vehicle creep.

> **SOURCE AND STATUS.** The six stages follow the First Parade procedure supplied by the project lead (12 Dec 2026). It draws on Federal Road Safety Corps (FRSC) guidance, including the FRSC memory aid **WOFT** (Water, Oil, Fuel, Tyres), and military transport standing orders. **No publicly available Nigerian Army checklist was found.** For formal Army use, follow the unit's Motor Transport (MT) standing orders and the checklist for the specific vehicle, and replace the items in `data/predrive/first_parade.json` (no code change is needed for new items or new reportable states). The wording, times, penalties and every figure below are PROVISIONAL training values.

![Walk-round on the driver screen: checking a tyre](images/predrive_walkround.png)

## The six stages

| Stage | What the trainee does | Items |
|---|---|---|
| 1. Before starting | Read the previous defect entry in the vehicle logbook and confirm any fault affecting safe movement has been cleared. Apply the parking brake | Logbook |
| 2. Walk around | Look beneath the vehicle for fresh leaks; tyres for pressure, cuts and bulges; wheels for missing or loose nuts; spare tyre, mirrors, windscreen, doors, body and security of the load | Fresh leaks, every tyre (or track), wheel nuts, spare tyre, mirrors, windscreen, doors/body/load |
| 3. Fluids and fuel | On level ground, engine **off and cold**: engine oil, coolant reservoir, brake fluid, washer fluid, fan belt; fuel for the journey (ignition on) | Engine oil, coolant, brake fluid, washer, fan belt, fuel |
| 4. Cab | Adjust the seat and mirrors, fasten the seat belt; horn, wipers and washers, indicators, lights; brake lights with a second person or a reflection | Seat/mirrors/belt, horn, wipers and washers, indicators, lights, brake lights |
| 5. Start the engine | The oil-pressure and charging lamps go out after starting; gauges normal, no unusual noise; on a truck with air brakes, wait for operating pressure and the low-pressure warning to clear | Starting and warning lamps, gauges and noise, air pressure (air-braked vehicles only) |
| 6. Test before departure | When the path is clear, move at walking pace in a safe area and brake gently: the vehicle must stop promptly and evenly. Check the steering response and that the parking brake holds | Footbrake test, steering, parking brake |

Then record and report any defect. **If the brakes or steering are defective, keep the vehicle parked and report it to MT staff**: those defects are "unfit", and driving off with one reported is critical.

WOFT covers the basic pre-start items (coolant, oil, fuel, tyres); the walk-around, the warning-lamp checks and the brake test complete the inspection.

## On the driver screen

Press **-** (minus) to open the check. The title shows the stage of the chosen item ("FIRST PARADE   stage 3 of 6: fluids and fuel"). While it is open the keyboard works the check, not the vehicle:

| Key | Action |
|---|---|
| Up / Down | choose an item; the camera walks round to it (items in the cab use the driver's view). The list scrolls |
| Enter | inspect it. It takes a few seconds (2 to 12, by item). The reading appears when the inspection is complete |
| O | mark it serviceable |
| D | mark it as a defect (report it) |
| T | top up or inflate an item marked as a defect, when a driver may do so |
| F | declare the check complete |
| Space, I, V, H, G, B | handbrake, ignition, lamps, hazards, horn and seat belt still work, to test them |
| - | close the check (needed to start the engine and to drive the stage 6 tests) |

The check teaches the right order of work, so an inspection is refused (with the reason on screen) when:

* the vehicle is moving (except the stage 6 tests);
* the parking brake is off and the item is outside the cab;
* the engine is running and the item needs it cold and off (engine oil, coolant, fan belt);
* the ignition is off and the item needs it (fuel gauge, horn, wipers, indicators, lights, brake lights);
* the seat belt is not fastened, for the seat/mirrors/belt item;
* the engine is not running, for stage 5 and the parking brake (a flat battery is the exception: it is found by trying to start, with the ignition on);
* for the footbrake and steering tests, the engine is not running or the vehicle is faster than walking pace. These tests are inspected *while driving*: press Enter, close the panel, move off at walking pace (about 1.5 to 12 km/h) for a few seconds, then brake to a stop. Going faster than walking pace cancels the test.

Starting the engine before the cold-engine checks of stage 3 (oil, coolant, fan belt) is scored once ("engine started before the cold-engine checks").

Leaks show as puddles under the vehicle (black oil, green coolant, brown brake fluid, fuel with a sheen). The "fresh leaks" item of stage 2 reads any leak: a fuel leak is a defect of that item; an oil, coolant or brake-fluid leak reads "fresh fluid under the engine: trace it at the fluids stage" and is scored on the fluid item, so spotting it is never a false report and missing it is not penalised twice. When a lesson needs a check, a banner says so until it has been done. With the ignition on and the engine stopped, the oil-pressure and **CHARGE** lamps light, as on the real dashboard; a charging defect keeps CHARGE lit with the engine running. The fuel gauge sits under the gear indicator, and the **FUEL** lamp lights below an eighth of a tank.

The check runs at the station that simulates the vehicle (a single station or driver slot 1 of a hosted session). A station joined to a shared session (`ids_viewer --join`) cannot do it yet.

## Items

| Stage | Item | Defects that can be planted (severity) |
|---|---|---|
| 1 | `logbook` Logbook: last defect entry cleared | open_defect: not cleared by MT (unfit) |
| 2 | `fuel_leak` Under the vehicle: fresh leaks | leak: fuel dripping from a line (unfit) |
| 2 | `tyre_0`, `tyre_1` ... Tyre on every wheel station (front left, front right, rear left ...) | low (inflate), cut: cut or bulge (unfit), worn (unfit) |
| 2 | `track_left`, `track_right` (tracked vehicles, instead of tyres) | slack (unfit), damaged (unfit) |
| 2 | `wheel_nuts` Wheel nuts | loose: missing or loose (unfit) |
| 2 | `spare_tyre` Spare tyre | flat (report) |
| 2 | `mirrors` Mirrors | broken (unfit) |
| 2 | `windscreen` Windscreen | cracked (report) |
| 2 | `body` Doors, body and security of the load | damaged (report) |
| 3 | `engine_oil` Engine oil | low (top up), leak (unfit) |
| 3 | `coolant` Coolant reservoir (engine cold) | low (top up), leak (unfit) |
| 3 | `brake_fluid` Brake fluid | low (top up), leak (unfit) |
| 3 | `washer` Washer fluid | empty (top up) |
| 3 | `fan_belt` Fan belt and hoses | slack (unfit) |
| 3 | `fuel_level` Fuel for the journey | low: below a quarter tank (top up) |
| 4 | `seat_belt` Seat and mirrors adjusted, seat belt | damaged (unfit) |
| 4 | `horn` Horn | failed (report) |
| 4 | `wipers` Wipers and washers | failed (report) |
| 4 | `indicators` Indicators and hazard lamps | failed (unfit) |
| 4 | `lights` Head, side and tail lamps | failed (unfit) |
| 4 | `brake_lights` Brake lights | failed (unfit) |
| 5 | `battery` Starting: oil-pressure and charging lamps go out | flat (unfit), charging: charging lamp stays on (unfit) |
| 5 | `gauges` Gauges and engine noise | noise (unfit) |
| 5 | `air_pressure` Air pressure and low-pressure warning (air-braked vehicles only) | slow: does not build (unfit) |
| 6 | `brake_test` Footbrake at walking pace | pulls: pulls to one side, stops slowly (unfit) |
| 6 | `steering_test` Steering response | heavy: heavy with excessive free play (unfit) |
| 6 | `parking_brake` Parking brake holds | weak: the vehicle creeps (unfit) |

Severity: **top up** = the driver puts it right; **report** = report it, the vehicle may still be driven; **unfit** = report it and keep the vehicle parked until MT staff repair it (`predrive repair ITEM` from the instructor). A twin-tyred axle end is one item ("Twin tyres"). A Hilux has 28 items; the TATA LPT 1618 adds air pressure.

The fuel item reads the real tank: it is a defect whenever there is less than a quarter of a tank (PROVISIONAL standing order), however it got there.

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
| Charging fault | The CHARGE lamp stays on with the engine running |
| Footbrake pulls | At most 60 % of the braking |
| Steering heavy | Power steering assist lost |
| Parking brake weak | 25 % of its holding force: the vehicle creeps on a slope |
| Logbook defect, loose wheel nuts, seat belt, brake lights, spare tyre, gauges, air pressure | Scored only for now (no simulated effect yet) |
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

The check is scored once, when the trainee declares it complete or moves off. Moving off means faster than 12 km/h or more than 25 m from the start, so the stage 6 walking-pace tests do not count as moving off. It is scored at move-off when the lesson requires a check, the instructor started one, the trainee began one, or any defect is planted.

| Event | Penalty (PROVISIONAL) |
|---|---|
| A defect not reported (marked serviceable or not checked) | 10 |
| An unfit defect not reported | 15, critical |
| Reported a defect that is not there | 3 |
| Reported a top-up item but did not top it up | 5 |
| Required check: moved off without checking anything | 30 |
| Required check: items not checked | 2 each, at most 20 |
| Drove off in a vehicle reported unfit (still unrepaired) | 25, critical |
| Started the engine before the cold-engine checks (oil, coolant, fan belt) | 5 |

A critical event ends the lesson. A lesson that wants the trainee to feel the consequence of a missed defect sets `"missed_unfit_critical": false`. All values can be changed per lesson in the `"scoring"` block, or for every lesson in `data/predrive/first_parade.json`.

The events are ordinary scored events under the rule name **predrive**, so they appear in the event log, the session record, the debrief (numbered faults), the trainee's dashboards and the course reports. The assessment report also carries a `predrive` metric: items checked, defects found and missed, false reports, and how long the check took.

## Lessons

```json
"predrive": {
  "required": true,                 // the trainee must check before moving off
  "finish_on_done": true,           // the lesson ends when the check is declared complete
  "defects": [{"item": "engine_oil", "state": "low"}, {"item": "tyre_1", "state": "cut"}],
  "skip": ["washer"],               // items left out ("tyre" leaves out every tyre), or "only": [...]
  "scoring": {"missed": 10, "missed_unfit_critical": false}
},
"fuel": {"fraction": 0.1, "rate": 40}
```

Shipped lessons:

| Lesson | Vehicle | What it teaches |
|---|---|---|
| `predrive_first_parade_hilux` | Hilux | The full six-stage First Parade. Oil below MIN, an under-inflated tyre and failed brake lights. Ends when the check is declared complete |
| `predrive_first_parade_truck` | TATA LPT 1618 | A vehicle that is unfit to drive: an uncleared logbook defect, a coolant leak, a cut tyre and fuel below a quarter tank. Report, keep it parked |
| `predrive_check_and_drive_hilux` | Hilux | Check, refuel, top up and inflate, then drive the main road to the finish. Fuel use is 120 times faster, so a trainee who skips the fuel finds out on the road |

Every other lesson also offers the check: the instructor can plant defects and start it at any time.

## On the instructor station

![First parade box on the instructor's LIVE view](images/predrive_instructor.png)

The **Checks** button on the map turns on the FIRST PARADE (6 stages) box: every item, the defect planted on it (amber), and what the trainee has marked; a wrong mark shows in red. Below the list: choose an item and one of its defects and **Plant** it; **Repair item** / **Repair all** (the fitter); **Start check** (required) or **Stop check**; and the fuel (per cent of the tank, how many times faster than real it is used, and **Bleed**). Flat battery, failed lamps, low fuel and running dry also show on the *Active* line under the score.

## Scenario Editor

The catalogue (`data/scenario/catalog.json`) has a **Pre-drive checks** category: *First Parade required*, *Plant a vehicle defect* (item and defect), *Fuel in the tank* (per cent and fuel use) and *Fuel runs out here* (a trigger box that empties the tank, with a scored safe stop).

## Commands

```
predrive start [required] | stop | status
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

* The unit MT standing orders and the per-vehicle First Parade checklists: items, order and wording, and whether the driver records it on a form (a work ticket or vehicle log book) that the simulator should reproduce.
* Which defects a driver may put right, which go to the MT fitter, and the standing order for minimum fuel before a detail.
* Penalties and which misses fail the lesson.
* Fuel tank sizes and consumption of the armoured fleet.
