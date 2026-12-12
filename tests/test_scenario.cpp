// IDS Engine - tests for instructor scenarios (docs/SCENARIOS.md): the item catalogue, template
// filling, scenario round trip, compilation into a lesson (free drive and route drive), checks and
// warnings, the lesson "map_additions" block, scripted triggers firing in a running session, and
// replay of a scenario run.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>
#include "ids/autodriver.h"
#include "ids/roadnet.h"
#include "ids/scenario.h"
#include "ids/session.h"

using namespace ids;
namespace fs = std::filesystem;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, ...) do { if (cond) { ++g_pass; } else { ++g_fail; std::printf("  FAIL %s:%d: %s  ", __FILE__, __LINE__, #cond); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static const std::string D = IDS_DATA_DIR;
static std::string tmpDir() {
    fs::path p = fs::temp_directory_path() / "ids_scenario_tests";
    fs::create_directories(p);
    return p.string();
}
static const Json& C(const Json& j) { return j; }
static bool hasWarning(const ScenarioCompile& c, const std::string& part) {
    for (auto& w : c.warnings) if (w.find(part) != std::string::npos) return true;
    return false;
}
static bool hasError(const ScenarioCompile& c, const std::string& part) {
    for (auto& w : c.errors) if (w.find(part) != std::string::npos) return true;
    return false;
}
static bool logHas(const Session& s, const std::string& part) {
    for (auto& l : s.log) if (l.find(part) != std::string::npos) return true;
    return false;
}

static void testCatalogue() {
    std::printf("catalogue: loads, every entry fills completely\n");
    ScenarioCatalog cat = ScenarioCatalog::load(D + "/scenario/catalog.json");
    CHECK(cat.types().size() >= 30, "%zu types", cat.types().size());
    auto cats = cat.categories();
    CHECK(cats.size() >= 5 && cats[0] == "Obstacles", "%zu categories", cats.size());
    for (const char* t : {"cone_row", "barrier", "mud_patch", "pedestrian", "goats", "pothole", "checkpoint", "water_crossing",
                          "fault_brake_fade", "fault_puncture", "fault_blowout", "weather_change", "signal_failure", "penalty_zone"})
        CHECK(cat.find(t) != nullptr, "type %s listed", t);
    // every entry, placed with its defaults, compiles without an unfilled {value}
    Json map = loadMapFile(D + "/maps/training_ground.json", D);
    for (auto& t : cat.types()) {
        Scenario s; s.id = "cat_" + t.type; s.startX = -120; s.startY = -1.75;
        s.items.push_back(makeScenarioItem(s, t, 40, -1.75, 0));
        ScenarioCompile c = compileScenario(s, cat, map, D);
        CHECK(c.ok, "%s compiles (%s)", t.type.c_str(), c.errors.empty() ? "" : c.errors[0].c_str());
        std::string dump = c.lesson.dump();
        bool unfilled = false;
        for (auto& v : {"{x}", "{y}", "{id}", "{event}", "{heading}"}) unfilled = unfilled || dump.find(v) != std::string::npos;
        for (auto& p : t.params) unfilled = unfilled || dump.find("{" + p.name + "}") != std::string::npos;
        CHECK(!unfilled && !hasWarning(c, "unfilled"), "%s: every {value} is filled", t.type.c_str());
        CHECK(t.needs.empty() || hasWarning(c, "needs the"), "%s: needs-update warning", t.type.c_str());
    }
    // malformed catalogues are refused with a reason
    auto bad = [](const char* text) { try { ScenarioCatalog::fromJson(Json::parse(text)); return false; } catch (const std::exception&) { return true; } };
    CHECK(bad(R"({"items":[{"label":"x","command":"note"}]})"), "missing type");
    CHECK(bad(R"({"items":[{"type":"a","command":"note"},{"type":"a","command":"note"}]})"), "duplicate type");
    CHECK(bad(R"({"items":[{"type":"a"}]})"), "no template");
    CHECK(bad(R"({"items":[{"type":"a","command":"x","trigger":"later"}]})"), "bad trigger");
    CHECK(bad(R"({"items":[{"type":"a","command":"x","params":[{"name":"c","kind":"choice"}]}]})"), "choice without options");
}

static void testTemplates() {
    std::printf("templates: whole-value and in-text substitution\n");
    Json vars = Json::object(); vars["x"] = 12.5; vars["n"] = 3.0; vars["s"] = "rain"; vars["t"] = "hi there";
    Json tpl = Json::parse(R"({"center": ["{x}", 4], "count": "{n}", "label": "n={n} {s}", "keep": "{unknown}", "nested": [{"w": "{s}"}]})");
    const Json out = fillScenarioTemplate(tpl, vars);
    CHECK(out["center"][0].isNumber() && out["center"][0].num() == 12.5, "number stays a number");
    CHECK(out["count"].isNumber() && out["count"].num() == 3, "count");
    CHECK(out["label"].str() == "n=3 rain", "text '%s'", out["label"].str().c_str());
    CHECK(out["keep"].str() == "{unknown}", "unknown names left alone");
    CHECK(out["nested"][0]["w"].str() == "rain", "nested");
    CHECK(fillScenarioText("penalty {n} {t}", vars) == "penalty 3 hi there", "command text");
    vars["f"] = 0.35;
    CHECK(fillScenarioText("fault brake_fade {f}", vars) == "fault brake_fade 0.35", "%s", fillScenarioText("fault brake_fade {f}", vars).c_str());
}

// Free drive on the training ground: cones, a barrier, mud, a brake-fade fault on a trigger box,
// a weather change at a time, and a log note.
static Scenario freeDrive(const ScenarioCatalog& cat) {
    Scenario s;
    s.id = "test free drive"; s.title = "Test: free drive with brake fade";
    s.vehicle = "vehicles/tata_lpt1618.json"; s.payloadKg = 4000;
    s.startX = -120; s.startY = -1.75; s.startHeading = 0; s.engineRunning = true;
    s.speedLimitKph = 40; s.timeLimit = 300;
    s.weather = "clear"; s.timeOfDay = "16:30";
    s.hasFinish = true; s.finish.center = {150, -1.75, 0}; s.finish.length = 14; s.finish.width = 4;
    ScenarioItem cones = makeScenarioItem(s, *cat.find("cone_row"), -60, -4.0, 0);
    cones.x2 = -30; cones.y2 = -4.0; cones.params["spacing"] = 3.0;
    s.items.push_back(cones);
    s.items.push_back(makeScenarioItem(s, *cat.find("barrier"), 0, 30, deg2rad(90)));
    ScenarioItem mud = makeScenarioItem(s, *cat.find("mud_patch"), -100, 40, 0);
    s.items.push_back(mud);
    ScenarioItem fade = makeScenarioItem(s, *cat.find("fault_brake_fade"), 20, -1.75, 0);
    fade.params["severity"] = 0.4;
    s.items.push_back(fade);
    ScenarioItem rain = makeScenarioItem(s, *cat.find("weather_change"), 0, 0, 0);
    rain.trigger.kind = "time"; rain.trigger.atTime = 5; rain.params["weather"] = "rain";
    s.items.push_back(rain);
    ScenarioItem note = makeScenarioItem(s, *cat.find("instructor_note"), -50, -1.75, 0);
    note.params["text"] = "passed the cones";
    s.items.push_back(note);
    return s;
}

static void testFreeDrive() {
    std::printf("free drive: compile, load, triggers fire, replay\n");
    ScenarioCatalog cat = ScenarioCatalog::load(D + "/scenario/catalog.json");
    Json map = loadMapFile(D + "/maps/training_ground.json", D);
    Scenario s = freeDrive(cat);
    ScenarioCompile c = compileScenario(s, cat, map, D);
    CHECK(c.ok, "compiles: %s", c.errors.empty() ? "" : c.errors[0].c_str());
    const Json& L = c.lesson;
    CHECK(L["id"].str() == "scenario_test_free_drive", "id %s", L["id"].str().c_str());
    CHECK(L["map_additions"]["cone_rows"].size() == 1 && L["map_additions"]["obstacles"].size() == 1 && L["map_additions"]["surface_zones"].size() == 1, "map additions");
    CHECK(L["map_additions"]["obstacles"][0]["heading_deg"].num() == 90, "barrier heading");
    CHECK(L["events"].size() == 3, "%zu events", L["events"].size());
    CHECK(L["events"][0]["command"].str() == "fault brake_fade 0.4" && L["events"][0].has("area"), "fault event %s", L["events"][0]["command"].str().c_str());
    CHECK(L["events"][1]["command"].str() == "weather rain" && L["events"][1]["at_time"].num() == 5, "weather event");
    CHECK(L["events"][2]["command"].str() == "note passed the cones", "note event");
    bool response = false;
    for (auto& r : L["rules"].items()) response = response || (r.get("type", "") == "fault_response" && r.get("event", "") == "fault_brake_fade_1");
    CHECK(response, "fault response rule added for the fault");
    CHECK(L["environment"]["time"].str() == "16:30" && L["payload_kg"].num() == 4000 && L["start"]["engine_running"].boolean(), "settings");
    CHECK(L["scenario"]["format"].str() == "ids-scenario-1", "editable copy kept");

    std::string path = tmpDir() + "/scenario_test_free_drive.json";
    L.saveFile(path, 2);
    // reopen for editing
    Scenario back; std::string err;
    CHECK(loadScenarioFromLesson(path, back, &err), "reopen: %s", err.c_str());
    ScenarioCompile c2 = compileScenario(back, cat, map, D);
    CHECK(c2.ok && c2.lesson.dump() == L.dump(), "round trip compiles to the same lesson");

    Session sess;
    CHECK(sess.load(path, D, &err), "session loads: %s", err.c_str());
    Session plain; plain.load(D + "/lessons/intermediate_fault_response.json", D, &err);
    std::size_t extra = sess.world.terrain.obstacles().size() - plain.world.terrain.obstacles().size();
    CHECK(extra == 12, "11 cones + 1 barrier added to the map (%zu)", extra);
    CHECK(sess.world.terrain.surface(-100, 40) == Surface::Mud, "mud patch on the ground");
    CHECK(sess.world.terrain.surface(-100, 80) != Surface::Mud, "only there");
    // the shared map file is unchanged
    CHECK(!Json::loadFile(D + "/maps/training_ground.json").has("map_additions"), "map file untouched");

    // drive east at 30 km/h through the trigger box
    Json legs = Json::parse(R"([{"path": [[-120, -1.75], [300, -1.75]], "cruise_kph": 30, "stop_point": [120, -1.75], "stop_hold_s": 1000, "procedure": false, "hazard_when_stopped": true}])");
    AutoDriver d; d.setPlan(AutoDriverPlan::fromLessonJson(legs)[0]);
    for (long t = 0; t < 8000 && !sess.finished(); ++t) sess.tick(d.update(*sess.world.vehicles[0], World::kControlDt));
    CHECK(sess.world.vehicles[0]->faults().brakeFade < 0.99, "brake fade injected (%.2f)", sess.world.vehicles[0]->faults().brakeFade);
    CHECK(logHas(sess, "scripted event 'fault_brake_fade_1'"), "fault logged");
    CHECK(logHas(sess, "note passed the cones"), "note logged");
    CHECK(sess.env.rain > 0.3, "rain started (%.2f)", sess.env.rain);
    Json rec = sess.recording();
    std::uint64_t h = 0;
    Json rep = Session::replay(rec, D, &h);
    CHECK(rep["final_state_hash"].str() == rec["final_state_hash"].str(), "replay hash %s vs %s", rep["final_state_hash"].str().c_str(), rec["final_state_hash"].str().c_str());
}

static void testRouteWithTraffic() {
    std::printf("route drive on real Kaduna roads with traffic\n");
    ScenarioCatalog cat = ScenarioCatalog::load(D + "/scenario/catalog.json");
    Json map = loadMapFile(D + "/maps/kaduna_unguwar_sarki.json", D);
    const Json ref = Json::loadFile(D + "/lessons/route_kaduna_unguwar_sarki.json");
    const Json& path = ref["autodriver"][0]["path"];
    Scenario s;
    s.id = "test_route"; s.title = "Test: Kaduna route at dusk with traffic";
    s.map = "maps/kaduna_unguwar_sarki.json";
    s.route = {{path[0][0].num(), path[0][1].num(), 0}, {path[path.size() - 1][0].num(), path[path.size() - 1][1].num(), 0}};
    s.weather = "drizzle"; s.timeOfDay = "18:10";
    s.traffic = true; s.trafficVehicles = 12; s.trafficPedestrians = 10; s.trafficSeed = 5;
    s.timeLimit = 0;
    std::size_t mid = path.size() / 2;
    ScenarioItem note = makeScenarioItem(s, *cat.find("instructor_note"), path[mid][0].num(), path[mid][1].num(), 0);
    note.trigger.area.center = {path[mid][0].num(), path[mid][1].num(), 0}; note.trigger.area.length = 12; note.trigger.area.width = 12;
    note.params["text"] = "half way";
    s.items.push_back(note);
    ScenarioCompile c = compileScenario(s, cat, map, D);
    CHECK(c.ok, "compiles: %s", c.errors.empty() ? "" : c.errors[0].c_str());
    CHECK(C(c.lesson)["traffic"]["vehicles"].num() == 12 && c.lesson.has("finish") && C(c.lesson)["autodriver"].size() == 1, "route lesson with traffic");
    Json auto_ = makeRouteLesson(planRoute(map, s.route), "x", "x", s.map, s.vehicle);
    CHECK(C(c.lesson)["time_limit_s"].num() == auto_["time_limit_s"].num(), "automatic time limit %.0f", C(c.lesson)["time_limit_s"].num());
    std::string p = tmpDir() + "/scenario_test_route.json";
    c.lesson.saveFile(p, 2);
    Session sess; std::string err;
    CHECK(sess.load(p, D, &err), "loads: %s", err.c_str());
    CHECK(sess.traffic.enabled() && sess.traffic.vehicles().size() >= 10, "traffic running");
    auto legs = AutoDriverPlan::fromLessonJson(C(c.lesson)["autodriver"]);
    AutoDriver d; d.setPlan(legs[0]);
    for (long t = 0; t < 30000 && !sess.finished(); ++t) {
        bool u = false; d.setSpeedCap(sess.advisorySpeed(0, d.plan().path, d.targetIndex(), &u), u);
        DriverConditions dc = sess.driverConditions(0);
        d.setConditions(dc.headlights, dc.fogLights, dc.wipers, dc.maxKph, dc.blackout, dc.nightVision);
        sess.tick(d.update(*sess.world.vehicles[0], World::kControlDt));
    }
    CHECK(logHas(sess, "note half way"), "trigger on the route fired");
    CHECK(sess.finished() && sess.assessor.finishReason().find("time") == std::string::npos, "reference driver finished (%s)", sess.assessor.finishReason().c_str());
}

static void testChecks() {
    std::printf("checks: errors and warnings an instructor sees\n");
    ScenarioCatalog cat = ScenarioCatalog::load(D + "/scenario/catalog.json");
    Json ground = loadMapFile(D + "/maps/training_ground.json", D);
    Scenario s; s.id = "checks"; s.startX = -120; s.startY = -1.75;

    Scenario a = s; ScenarioItem it; it.id = "x"; it.type = "flying_saucer"; a.items.push_back(it);
    CHECK(hasError(compileScenario(a, cat, ground, D), "unknown item type"), "unknown type");
    Scenario b = s; b.items.push_back(makeScenarioItem(b, *cat.find("cone"), 0, 0, 0)); b.items.push_back(b.items[0]);
    CHECK(hasError(compileScenario(b, cat, ground, D), "own name"), "duplicate names");
    Scenario r1 = s; r1.route = {{0, 0, 0}};
    CHECK(hasError(compileScenario(r1, cat, ground, D), "start and an end"), "one route point");
    Scenario r2 = s; r2.route = {{-150, -1.75, 0}, {-150, 1.75, 0}};   // against the lane direction
    CHECK(hasError(compileScenario(r2, cat, ground, D), "No legal route"), "illegal route");
    Scenario w = s; w.weather = "snow";
    CHECK(hasError(compileScenario(w, cat, ground, D), "Weather"), "unknown weather");
    Scenario v = s; v.vehicle = "vehicles/none.json";
    CHECK(hasError(compileScenario(v, cat, ground, D), "Vehicle file"), "missing vehicle");
    Scenario n = s; n.id = "";
    CHECK(hasError(compileScenario(n, cat, ground, D), "name"), "no name");

    Scenario t = s; ScenarioItem f = makeScenarioItem(t, *cat.find("fault_engine_stall"), -118, -1.75, 0); t.items.push_back(f);
    CHECK(hasWarning(compileScenario(t, cat, ground, D), "covers the start"), "trigger on the start");
    Scenario o = s; o.items.push_back(makeScenarioItem(o, *cat.find("cone"), 5000, 5000, 0));
    CHECK(hasWarning(compileScenario(o, cat, ground, D), "off the map"), "off the map");
    Scenario pr = s; ScenarioItem bf = makeScenarioItem(pr, *cat.find("fault_brake_fade"), 50, -1.75, 0); bf.params["severity"] = 3.0; pr.items.push_back(bf);
    ScenarioCompile pc = compileScenario(pr, cat, ground, D);
    CHECK(hasWarning(pc, "must be") && C(pc.lesson)["events"][0]["command"].str() == "fault brake_fade 1", "out of range clamped: %s", C(pc.lesson)["events"][0]["command"].str().c_str());
    Scenario ch = s; ScenarioItem wc = makeScenarioItem(ch, *cat.find("weather_change"), 50, -1.75, 0); wc.params["weather"] = "snow"; ch.items.push_back(wc);
    ScenarioCompile cc = compileScenario(ch, cat, ground, D);
    CHECK(hasWarning(cc, "not one of the choices") && C(cc.lesson)["events"][0]["command"].str() == "weather rain", "bad choice replaced");
    Scenario fd = s;
    CHECK(hasWarning(compileScenario(fd, cat, ground, D), "without a finish"), "no finish box");
    Json offroad = loadMapFile(D + "/maps/offroad_training_area.json", D);
    Scenario tr = s; tr.map = "maps/offroad_training_area.json"; tr.traffic = true;
    ScenarioCompile tc = compileScenario(tr, cat, offroad, D);
    CHECK(offroad["lanes"].size() > 0 || hasWarning(tc, "no AI traffic"), "traffic on a map without lanes");
    Scenario ob = s; ob.traffic = true; ob.items.push_back(makeScenarioItem(ob, *cat.find("barrier"), 40, -1.75, 0));
    ob.items.push_back(makeScenarioItem(ob, *cat.find("cone"), 40, -30, 0));
    ScenarioCompile oc = compileScenario(ob, cat, ground, D);
    CHECK(hasWarning(oc, "'barrier_1' is on a lane") && !hasWarning(oc, "'cone_1' is on a lane"), "obstacle on a lane with traffic");
    // hazards from the road-hazards update go into the lesson's "hazards" block
    Scenario hz = s; hz.items.push_back(makeScenarioItem(hz, *cat.find("goats"), 60, -1.75, 0));
    ScenarioCompile hc = compileScenario(hz, cat, ground, D);
    CHECK(hc.ok && C(hc.lesson)["hazards"].size() == 1 && C(hc.lesson)["hazards"][0]["count"].num() == 4 && C(hc.lesson)["hazards"][0]["position"][0].num() == 60, "hazards block");
}

static void testMapAdditionsBlock() {
    std::printf("lesson map_additions block\n");
    Json L = Json::loadFile(D + "/lessons/basic_moveoff_stop.json");
    Json add = Json::parse(R"({"obstacles": [{"id": "drum", "kind": "box", "center": [10, 10], "length": 1, "width": 1}], "surface_zones": [{"surface": "mud", "center": [0, 20], "length": 10, "width": 10}]})");
    L["map_additions"] = add;
    std::string p = tmpDir() + "/map_additions.json";
    L.saveFile(p, 2);
    Lesson base = Lesson::loadFile(D + "/lessons/basic_moveoff_stop.json", D);
    Lesson with = Lesson::loadFile(p, D);
    CHECK(with.map["obstacles"].size() == base.map["obstacles"].size() + 1, "obstacle appended");
    CHECK(with.map["surface_zones"].size() == base.map["surface_zones"].size() + 1, "zone appended");
    L["map_additions"] = Json::parse(R"({"extent": [1]})");
    L.saveFile(p, 2);
    bool threw = false;
    try { Lesson::loadFile(p, D); } catch (const std::exception&) { threw = true; }
    CHECK(threw, "adding to a non-list map value is refused");
}

int main() {
    std::printf("IDS scenario editor tests\n");
    testCatalogue();
    testTemplates();
    testFreeDrive();
    testRouteWithTraffic();
    testChecks();
    testMapAdditionsBlock();
    std::printf("%d checks passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
