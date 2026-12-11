// IDS Engine - instructor scenarios (docs/SCENARIOS.md).
//
// A scenario is what an instructor builds in the Scenario Editor (ids_scenario) without writing
// code: a map, a vehicle, a start or a route, weather and time of day, AI traffic, and items placed
// on the map (cones, barriers, mud or water, faults, hazards, weather changes, instructor
// penalties) with the trigger that sets each one off. Saving compiles the scenario into an ordinary
// lesson file (data/lessons/scenario_<id>.json) that every station and the instructor station can
// run, with the editable scenario kept inside it under "scenario" so it can be opened again.
//
// What can be placed comes from a data catalogue (data/scenario/catalog.json), not from code. Each
// catalogue entry says how a placed item becomes lesson data:
//   "command": instructor command(s) fired as scripted lesson events (on entering a trigger box,
//              at a time, or at the start), e.g. "fault brake_fade {severity}";
//   "map":     objects appended to the map's arrays through the lesson's "map_additions" block,
//              e.g. {"cone_rows": {"from": ["{x}", "{y}"], ...}};
//   "lesson":  objects appended to the lesson's own arrays, e.g. {"hazards": {...}} or
//              {"rules": {"type": "fault_response", "event": "{event}", ...}}.
// Templates substitute {id}, {event}, {x}, {y}, {heading}, {x2}, {y2}, {length} and every
// parameter name. A string that is exactly "{name}" becomes the value itself (a number stays a
// number); anywhere else the value is written into the text. New hazards, faults and commands
// therefore plug in by adding catalogue entries.
#pragma once
#include <string>
#include <vector>
#include "ids/json.h"
#include "ids/math.h"
#include "ids/terrain.h"

namespace ids {

struct ScenarioParam {
    std::string name, label;
    std::string kind = "number";       // number | choice | text
    double def = 0, min = -1e9, max = 1e9, step = 0;   // number (step 0: free)
    std::vector<std::string> options;  // choice
    std::string defText;               // choice / text default
};

struct ScenarioItemType {
    std::string type, label, category, help;
    std::string shape = "point";       // point (position + heading) | line (from, to) | none (trigger only)
    std::string trigger = "none";      // default trigger of a new item: none | area | time | start
    double triggerAhead = 0;           // new area trigger: centred this far before the item along its heading [m]
    double defaultLength = 0;          // line items: default length [m]
    std::string needs;                 // engine feature this entry needs (shown in the editor), "" = built in
    std::vector<ScenarioParam> params;
    std::vector<std::string> commands; // "command" (string or array)
    Json mapTpl, lessonTpl;            // "map" / "lesson" templates (objects of key -> object or array of objects)
};

class ScenarioCatalog {
public:
    // Reads data/scenario/catalog.json (throws on a malformed file).
    static ScenarioCatalog load(const std::string& path);
    static ScenarioCatalog fromJson(const Json& j);
    const ScenarioItemType* find(const std::string& type) const;
    const std::vector<ScenarioItemType>& types() const { return types_; }
    std::vector<std::string> categories() const;   // in catalogue order
private:
    std::vector<ScenarioItemType> types_;
};

struct ScenarioTrigger {
    std::string kind = "none";         // none (static, always there) | area | time | start
    OrientedRect area;                 // area: fires once when the trainee vehicle enters it
    double atTime = 0;                 // time: seconds after the lesson starts
};

struct ScenarioItem {
    std::string id, type;
    double x = 0, y = 0, heading = 0;  // heading in radians (map frame, x east, y north)
    double x2 = 0, y2 = 0;             // line items: other end
    Json params = Json::object();      // parameter name -> value
    ScenarioTrigger trigger;
};

struct Scenario {
    std::string id = "untitled", title = "Untitled scenario", level = "intermediate", description;
    std::string map = "maps/training_ground.json";   // relative to the data folder
    std::string vehicle = "vehicles/toyota_hilux.json";
    double payloadKg = 0;
    double startX = 0, startY = 0, startHeading = 0;  // free drive start (route scenarios start on the route)
    bool engineRunning = false;
    std::vector<Vec3> route;           // route waypoints (2 or more: route drive with finish box), else free drive
    double cruiseKph = 0;              // demo driver speed on the route (0 = automatic)
    bool hasFinish = false;            // free drive: optional finish box
    OrientedRect finish;
    bool finishHandbrake = true;
    double timeLimit = 600, passMark = 70;
    double speedLimitKph = 50;         // free drive: speed limit rule (route drives use the posted limits)
    // weather and time of day (Environment "environment" block)
    std::string weather = "clear";     // preset words, e.g. "rain", "night fog"
    std::string timeOfDay = "12:00";
    bool traffic = false;
    int trafficVehicles = 20, trafficPedestrians = 20, trafficSeed = 1;
    double carelessShare = 0.12;
    std::vector<ScenarioItem> items;

    Json toJson() const;
    static Scenario fromJson(const Json& j);
    std::string newItemId(const std::string& type) const;
};

struct ScenarioCompile {
    bool ok = false;
    Json lesson;
    std::vector<std::string> errors;   // the lesson cannot be built
    std::vector<std::string> warnings; // the lesson builds but something looks wrong
};

// Builds the lesson. `map` is the resolved map JSON (for route planning and checks); `dataDir`
// is only used to check that the vehicle file exists (empty: not checked).
ScenarioCompile compileScenario(const Scenario& s, const ScenarioCatalog& cat, const Json& map, const std::string& dataDir = "");

// Default parameters and trigger for a new item of `type` placed at (x, y) facing `heading`.
ScenarioItem makeScenarioItem(const Scenario& s, const ScenarioItemType& t, double x, double y, double heading);

// Template substitution (exposed for tests): {name} -> vars[name].
Json fillScenarioTemplate(const Json& tpl, const Json& vars);
std::string fillScenarioText(const std::string& text, const Json& vars);

// Scenario stored in a lesson file written by the editor (the lesson's "scenario" block).
bool loadScenarioFromLesson(const std::string& lessonPath, Scenario& out, std::string* err = nullptr);

}  // namespace ids
