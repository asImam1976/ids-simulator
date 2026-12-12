# Scenario Editor: build training scenarios without code

The Scenario Editor (`ids_scenario`) lets an instructor build a training scenario on any map: choose the vehicle and load, where the trainee starts or which route they drive, the weather and time of day, AI traffic and pedestrians, and then place obstacles, ground conditions, hazards, vehicle faults and events on the map. Faults and events fire when the trainee drives into a trigger box, at a set time, or at the start.

**Save** writes an ordinary lesson file, `data/lessons/scenario_<name>.json`. Driver stations and the instructor station list it straight away and score it like any other lesson. Nothing needs to be rebuilt, and the shared map files are never changed: the scenario's own objects travel inside the lesson.

![Scenario Editor on the training ground](images/scenario_editor.png)

## Start it

* **Windows:** Start menu, **IDS Simulator > IDS Scenario Editor** (installed with the instructor station).
* **Ubuntu:** **IDS Scenario Editor** in the applications menu, or `ids_scenario` (package `ids-simulator-instructor`).
* From a terminal in the folder that holds `data/`: `ids_scenario`, or `ids_scenario --open scenario_kaduna_dusk_brake_fade` to open a saved scenario.

## Build a scenario, step by step

1. **Lesson tab.** Give the scenario a name (it becomes the file name) and a title. Pick the map and the vehicle, and the load in kg if it carries one.
2. **Start, route and finish.**
   * **Free drive:** press **Set start** and click where the trainee starts. Clicking on a lane faces the vehicle along it. Add a **Finish box** if the lesson should end when the trainee stops there with the handbrake on; without one, it ends at the time limit or when the instructor stops it. A free drive is scored on the speed limit you set (or the posted limits), stalls, gear changes, harsh braking and collisions.
   * **Route drive:** press **Draw route** and click the route start, any via points and the end on the lanes, in the direction of travel (keep right). The route is planned along legal lanes, as in the Road Studio. The trainee starts at the route start and finishes in a box at its end, and is scored like the route lessons (move-off procedure, posted limits, lane position, keeping right, stalls, gears, braking and collisions).
   * **Time limit** 0 means automatic (from the route length, or 10 minutes for a free drive). **Pass mark** is 70 unless you change it.
3. **Conditions tab.** Weather (clear, drizzle, rain, storm, fog, dense fog, harmattan, dense harmattan, wet road) and time of day (24-hour clock, or the Dawn, Noon, Dusk and Night buttons). Tick **Traffic on the roads** for AI vehicles and pedestrians, and set how many. The **traffic pattern** number makes the traffic the same on every run, so trainees can be compared fairly. Traffic needs a map with lanes (all the real-road maps have them).
4. **Place tab.** Choose a group, then the item, then click on the map. A new item faces along the nearest lane. Shift+click keeps placing the same item.
5. **Items tab.** Change the selected item: its name, position and heading, its settings, and for faults and events when it fires:
   * **Trigger box:** the dashed box. It fires once, when the trainee's vehicle enters it. Drag the box on the map, or set its size here.
   * **At a time:** seconds after the lesson starts.
   * **At start:** as soon as the lesson starts.
6. Check the line under the map. **Ready** means the scenario builds. A red line says what stops it from being saved, and an amber line gives warnings; hover over the line to see them all.
7. **Save** (Ctrl+S). **Drive it** opens the saved lesson in `ids_viewer` on this PC; **Watch demo** opens it with the demo driver (route drives). Instructors run it on the rigs from the instructor station's lesson list as usual.

On the map: drag items, the ends of cone rows, trigger boxes, the start, the finish box and route points. The mouse wheel zooms and right-drag pans. **Q** and **E** turn the selected item left or right by 15 degrees (its trigger box turns with it), **Delete** removes it, **Ctrl+Z** undoes and **Esc** cancels a tool.

![A route drive on the real Kaduna roads with traffic, rain and a brake-fade fault](images/scenario_editor_kaduna.png)

## What can be placed

| Group | Items | How it works |
|---|---|---|
| Obstacles | Row of cones, single cone, barrier / road block, parked car, broken-down truck | Solid objects added to the map for this lesson. Hitting one is scored by the collision rule (cones -5, other objects -30 and critical). |
| Ground | Mud patch, gravel / loose surface, wet / slippery patch, sand\*, water crossing (ford)\* | Changes the ground over the area for this lesson. |
| Hazards | Pedestrian steps out\*, goats on the road\*, cattle crossing\*, pothole\*, police / military checkpoint\* | Placed where the hazard happens, arrow in the trainee's direction of travel. Each one sets itself off as the trainee approaches (its own seconds-before / metres-before settings). |
| Faults | Brake fade, engine stall, puncture, power steering failure, ABS failure, oil pressure warning, overheating warning, tyre blowout\*, engine failure\*, stuck throttle\*, power loss (limp mode)\*, brake failure\*, clear all faults | Fires on its trigger. Each fault adds a scored response: the trainee must stop safely with the hazard lights on within the response time you set (default 30 to 60 s), or lose 30 points (critical). |
| Pre-drive checks | First parade check required (POWDER or FLOWER), plant a vehicle defect, fuel in the tank and fuel use, fuel runs out here | Fire at the start (the last on its trigger). See [PREDRIVE.md](PREDRIVE.md). A defect the item does not have is refused and logged. |
| Weather and events | Weather changes, time of day jumps, traffic signals fail, note in the log, penalty if entered | Instructor commands that fire on their trigger: rain or fog setting in, a jump to dusk, every signal going dark or flashing, a marker line in the session log for the debrief, or a penalty for driving into a no-go area. |

\* Comes with the simulator updates for road hazards and terrain, and for vehicle faults and recovery. The editor shows these items with a star and warns when you save; a station without that update ignores them (the rest of the scenario still runs).

**Obstacles on busy lanes.** AI traffic and the demo driver follow their lanes and do not steer round placed obstacles, so the editor warns when you put a cone, barrier or vehicle on a lane in a scenario with traffic or a route. Put them beside the road, on a closed section, or in a free drive without traffic.

## The example scenario

`scenario_kaduna_dusk_brake_fade` (shipped) is the `route_kaduna_unguwar_sarki` drive on the real central Kaduna roads, in a Hilux at 18:10 in drizzle, with 20 AI vehicles and 24 pedestrians. Heavy rain sets in half way (with a note in the log), and the brakes fade at about three quarters of the way. Open it in the editor to see how it is built, or run it:

```bash
ids_headless --lesson data/lessons/scenario_kaduna_dusk_brake_fade.json --auto --log
```

## Checking a saved scenario

```bash
ids_scenario --check data/lessons/scenario_kaduna_dusk_brake_fade.json
```

rebuilds the scenario from its saved copy and prints any errors and warnings (exit code 1 on errors). Use it after copying scenarios between PCs or after a software update.

## Sharing scenarios between PCs

A scenario is one file. Copy `data/lessons/scenario_<name>.json` into the same folder on every driver station and the instructor PC, as for any lesson. Every PC needs the same map and vehicle files (they ship with the simulator; maps made in the Road Studio must be copied too).

## For developers: the file format and the catalogue

### Lesson file

A saved scenario is a lesson (see [ARCHITECTURE.md](ARCHITECTURE.md)) with three additions:

* `"map_additions"`: objects appended to the map's lists for this lesson only, for example `{"obstacles": [...], "cone_rows": [...], "surface_zones": [...]}`. `Lesson::loadFile` merges them into the loaded map. Any lesson may use this block.
* `"events"` (existing): the faults and events, as `{"id", "command", "area" | "at_time"}`. They run instructor commands at a tick boundary, so a scenario run replays exactly.
* `"scenario"`: the editable scenario (`"format": "ids-scenario-1"`), which the editor opens again. Stations ignore it.

Lesson ids are `scenario_<name>`, so a scenario never replaces a shipped lesson.

### The catalogue: adding items without code

What the editor offers comes from `data/scenario/catalog.json`. Each entry:

```json
{
  "type": "fault_brake_fade", "label": "Brake fade", "category": "Faults",
  "shape": "point",              // point | line (from, to) | none (not drawn; only its trigger)
  "trigger": "area",             // default trigger of a new item: none | area | time | start
  "trigger_ahead_m": 0,          // new trigger box centred this far before the item
  "requires": "",                // update this entry needs on the stations (shown as a warning)
  "help": "Shown in the editor.",
  "params": [
    {"name": "severity", "label": "Brake loss (0 to 1)", "default": 0.35, "min": 0.05, "max": 1, "step": 0.05},
    {"name": "mode", "label": "Signals", "kind": "choice", "options": ["off", "flashing"], "default": "off"},
    {"name": "text", "label": "Note", "kind": "text", "default": "Checkpoint reached"}
  ],
  "command": "fault brake_fade {severity}",                     // string or list: scripted events
  "map": {"obstacles": {"kind": "box", "center": ["{x}", "{y}"], "...": "..."}},   // map_additions
  "lesson": {"rules": {"type": "fault_response", "event": "{event}", "max_s": 45}} // appended to lesson lists
}
```

An entry needs at least one of `command`, `map` and `lesson`. Templates substitute `{id}`, `{event}` (the id of the item's first event), `{x}`, `{y}`, `{heading}` (degrees), `{x2}`, `{y2}`, `{length}` (line items) and every parameter name. A string that is exactly `"{name}"` becomes the value itself, so numbers stay numbers; anywhere else the value is written into the text. So a new hazard, fault or command plugs in by adding an entry, as long as the engine understands the command or lesson block it produces. The editor draws an item's footprint from its first `map` or `lesson` object (`length` and `width`, `radius_m`, or a cone line).

### Code

* `core/include/ids/scenario.h`, `core/src/scenario.cpp`: catalogue, scenario file, compilation into a lesson and the checks.
* `apps/scenario/main.cpp`: the editor (raylib + raygui).
* `tests/test_scenario.cpp` (`ids_scenario_tests`): the catalogue (every entry builds and fills completely), templates, the round trip, a free drive with cones, a barrier, mud, a brake-fade trigger, a timed weather change and a note (loaded and driven, triggers checked, replay hash checked), a route drive with traffic on the Kaduna map driven to the finish, every error and warning, and the `map_additions` block.

## Limits and open points

* AI traffic and the demo driver do not avoid placed obstacles (see above).
* A trigger box fires for the trainee's own vehicle; in a shared lesson each driver's lesson has its own triggers.
* The hazard and new fault items need the matching simulator updates on every station.
* There is no free-text rule editor yet: scoring comes from the free-drive or route rule set plus the fault responses and penalty boxes.
