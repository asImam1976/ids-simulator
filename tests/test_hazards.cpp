// IDS Engine - tests for off-road surfaces (sand, soft-soil sinkage, tyre pressure), water
// crossings (buoyancy, drag, air intake, wet brakes), potholes and hazard perception (pedestrian
// stepping out, goats, cattle, checkpoint) with their scoring, instructor commands and exact replay.
// See docs/OFFROAD.md and docs/HAZARDS.md.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <vector>
#include "ids/autodriver.h"
#include "ids/session.h"

using namespace ids;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, ...) do { if (cond) { ++g_pass; } else { ++g_fail; std::printf("  FAIL %s:%d: %s  ", __FILE__, __LINE__, #cond); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static const std::string D = IDS_DATA_DIR;
// temp folder resolved at run time (not during static initialisation)
static std::filesystem::path tmpDir() { static const std::filesystem::path p = std::filesystem::temp_directory_path() / "ids_hazard_tests"; return p; }

static int countEvents(const Assessor& a, const std::string& rule) {
    int n = 0;
    for (auto& e : a.events()) if (e.rule == rule) ++n;
    return n;
}
static bool hasCritical(const Assessor& a) { for (auto& e : a.events()) if (e.critical) return true; return false; }

static std::string writeFile(const std::string& name, const Json& j) {
    std::filesystem::create_directories(tmpDir());
    std::string p = (tmpDir() / name).generic_string();   // forward slashes: the path goes inside JSON text
    std::ofstream(p) << j.dump();
    return p;
}

// Flat test strip: base surface `base`, optional extra map keys.
static Json flatMap(const std::string& base, const std::string& extra = "") {
    return Json::parse("{\"name\": \"hazard test strip\", \"extent\": 800, \"base_surface\": \"" + base + "\"" + (extra.empty() ? "" : ", " + extra) + "}");
}

static std::string lessonFile(const std::string& name, const Json& map, const std::string& vehicle, const std::string& hazards, double startX = -100) {
    std::string mp = writeFile(name + "_map.json", map);
    Json l = Json::parse("{\"id\": \"" + name + "\", \"title\": \"test\", \"map\": \"" + mp + "\", \"vehicle\": \"vehicles/" + vehicle + ".json\","
                         " \"start\": {\"position\": [" + std::to_string(startX) + ", -1.75], \"heading_deg\": 0, \"engine_running\": true},"
                         " \"time_limit_s\": 400, \"rules\": [{\"type\": \"collision\", \"name\": \"collision\"}]" +
                         (hazards.empty() ? std::string() : ", \"hazards\": " + hazards) + "}");
    return writeFile(name + ".json", l);
}

// Drives along y = -1.75 at `kph`; with `advice` the driver follows the session's speed advice
// (hazards, checkpoints) like ids_headless --auto. `each` runs after every tick.
static void drive(Session& s, double kph, bool advice, double seconds, double toX = 700, const std::function<void()>& each = {}) {
    AutoDriver d; AutoDriverPlan pl;
    Vec3 p = s.world.vehicles[0]->position();
    pl.path = {{p.x, -1.75, 0}, {toX, -1.75, 0}}; pl.cruiseKph = kph; pl.stopAtEnd = true; pl.doProcedure = false;
    d.setPlan(pl);
    int n = static_cast<int>(seconds * 100);
    for (int i = 0; i < n && !s.finished(); ++i) {
        if (advice) { bool urgent = false; double cap = s.advisorySpeed(0, d.plan().path, d.targetIndex(), &urgent); d.setSpeedCap(cap, urgent); }
        DriverInputs in = d.update(*s.world.vehicles[0], World::kControlDt);
        s.tick(in);
        if (each) each();
    }
}

// --------------------------------------------------------------------------- terrain

static void testTerrain() {
    std::printf("terrain: sand, water, potholes\n");
    CHECK(surfaceFromName("sand") == Surface::Sand, "sand parses");
    CHECK(std::string(surfaceName(Surface::Sand)) == "sand", "sand name");
    CHECK(static_cast<int>(Surface::Mud) == 5 && static_cast<int>(Surface::Sand) == 6, "older surface numbers unchanged");
    double sDry = softSoilRolling(Surface::Sand, false, 250), sLow = softSoilRolling(Surface::Sand, false, 120), sWet = softSoilRolling(Surface::Sand, true, 250);
    CHECK(sDry > 0.05 && sLow < sDry && sWet < sDry, "sand sinkage %.3f, low pressure %.3f, wet %.3f", sDry, sLow, sWet);
    CHECK(softSoilRolling(Surface::Asphalt, false, 250) == 0, "no sinkage on asphalt");
    CHECK(softSoilRolling(Surface::Mud, true, 690) > softSoilRolling(Surface::Mud, true, 250), "truck pressure sinks more in mud");
    CHECK(surfaceSoil(Surface::Sand, true).cohesion > surfaceSoil(Surface::Sand, false).cohesion, "damp sand firmer for tracks");

    Terrain t;
    t.load(Json::parse(R"({"base_surface": "dirt", "extent": 300,
        "water": [{"id": "ford", "center": [50, 0], "heading_deg": 0, "length": 24, "width": 10, "depth_m": 0.6, "bank_m": 4, "bed": "gravel"}],
        "potholes": [{"id": "p1", "center": [-20, 0], "radius_m": 0.5, "depth_m": 0.15}]})"));
    CHECK(std::fabs(t.waterDepth(50, 0) - 0.6) < 1e-9, "ford depth in the middle %.3f", t.waterDepth(50, 0));
    CHECK(t.waterDepth(30, 0) == 0 && t.waterDepth(50, 6) == 0, "dry outside the ford");
    double bank = t.waterDepth(39, 0);
    CHECK(bank > 0 && bank < 0.6, "bank depth %.3f", bank);
    CHECK(t.height(50, 0) < t.height(30, 0) - 0.55, "ground dug down under the water");
    CHECK(t.surface(50, 0) == Surface::Gravel && t.isWet(50, 0), "ford bed is wet gravel");
    double small = t.potholeDip(-19.7, 0, 0.30), big = t.potholeDip(-19.7, 0, 0.60);
    CHECK(small > big && big > 0 && small <= 0.15, "small wheel drops further (%.3f vs %.3f)", small, big);
    CHECK(t.potholeDip(-20, 0.6, 0.3) == 0, "no dip outside the hole");
    t.addPothole({"hz_i1", {0, 0, 0}, 0.4, 0.1});
    t.removePotholes("hz_");
    CHECK(t.potholes().size() == 1, "removePotholes keeps map potholes");
}

// --------------------------------------------------------------------------- soft ground

static double coastDistance(const std::string& base, double kpa) {
    Session s; std::string err;
    if (!s.load(lessonFile("coast_" + base, flatMap(base), "toyota_hilux", ""), D, &err)) { std::printf("  load: %s\n", err.c_str()); return -1; }
    if (kpa > 0) s.command("tyres " + std::to_string(kpa));
    drive(s, 30, false, 25);
    // declutch and coast
    double x0 = s.world.vehicles[0]->position().x;
    DriverInputs in; in.clutch = 1; in.gear = 0;
    for (int i = 0; i < 6000 && s.world.vehicles[0]->telemetry().speed > 0.3; ++i) s.tick(in);
    return s.world.vehicles[0]->position().x - x0;
}

static void testSoftGround() {
    std::printf("soft ground: sand and tyre pressure\n");
    double dirt = coastDistance("dirt", 0), sand = coastDistance("sand", 0), sandLow = coastDistance("sand", 120);
    CHECK(dirt > 0 && sand > 0 && sand < dirt * 0.75, "coasts %.1f m on sand vs %.1f m on dirt", sand, dirt);
    CHECK(sandLow > sand * 1.05, "lower tyre pressure coasts further on sand (%.1f vs %.1f m)", sandLow, sand);
    Session s; std::string err;
    CHECK(s.load(lessonFile("press", flatMap("sand"), "toyota_hilux", ""), D, &err), "%s", err.c_str());
    Json r = s.command("tyres 50");
    CHECK(r["ok"].boolean() && std::fabs(r["tyre_kpa"].num() - 100) < 1, "pressure clamped to 40%% of 250 kPa (%.0f)", r["tyre_kpa"].num());
    CHECK(!s.command("tyres").operator[]("ok").boolean(), "tyres needs a value");
}

// --------------------------------------------------------------------------- water

struct FordResult { bool hydrolocked = false; double maxDepth = 0, maxBuoy = 0, brakeWet = 0, exitX = 0; bool running = true; };

static FordResult ford(const std::string& vehicle, double depth, double kph, double toX = 120) {
    FordResult fr;
    char extra[300]; std::snprintf(extra, sizeof extra, "\"water\": [{\"id\": \"ford\", \"center\": [40, -1.75], \"heading_deg\": 0, \"length\": 30, \"width\": 14, \"depth_m\": %.2f, \"bank_m\": 8, \"bed\": \"gravel\"}]", depth);
    Session s; std::string err;
    if (!s.load(lessonFile("ford_" + vehicle, flatMap("dirt", extra), vehicle, "", -20), D, &err)) { std::printf("  load: %s\n", err.c_str()); return fr; }
    drive(s, kph, false, 90, toX, [&]() {
        const WaterState& w = s.world.vehicles[0]->water();
        fr.maxDepth = std::max(fr.maxDepth, w.depth); fr.maxBuoy = std::max(fr.maxBuoy, w.buoyancy);
    });
    const Vehicle& v = *s.world.vehicles[0];
    fr.hydrolocked = v.water().hydrolocked; fr.brakeWet = v.water().brakeWet; fr.exitX = v.position().x;
    fr.running = v.powertrain().state().running;
    return fr;
}

static void testWater() {
    std::printf("water crossings\n");
    VehicleProfile hilux = VehicleProfile::loadFile(D + "/vehicles/toyota_hilux.json");
    CHECK(hilux.fordingDepth > 0.6 && hilux.fordingDepth < 0.8, "Hilux fording depth %.2f m", hilux.fordingDepth);
    VehicleProfile mrap = VehicleProfile::loadFile(D + "/vehicles/dicon_ezugwu_mrap_4x4.json");
    CHECK(mrap.fordingDepth >= 0.8 && mrap.displacementFactor > hilux.displacementFactor, "MRAP class default %.2f m", mrap.fordingDepth);

    FordResult slow = ford("toyota_hilux", 0.5, 10);
    CHECK(slow.maxDepth > 0.45, "Hilux reached the deep water (%.2f m)", slow.maxDepth);
    CHECK(!slow.hydrolocked && slow.running, "Hilux at walking pace through 0.5 m: engine fine");
    CHECK(slow.exitX > 70, "Hilux crossed (x %.1f)", slow.exitX);
    CHECK(slow.brakeWet > 0, "brakes wet after the crossing (%.2f)", slow.brakeWet);

    FordResult deep = ford("toyota_hilux", 1.2, 10);
    CHECK(deep.hydrolocked && !deep.running, "Hilux in 1.2 m of water: engine drowned");
    CHECK(deep.maxBuoy > 0, "buoyancy acted on the hull (%.0f N)", deep.maxBuoy);

    FordResult fast = ford("toyota_hilux", 0.5, 30);
    CHECK(fast.hydrolocked, "Hilux rushing a 0.5 m ford: bow wave floods the intake");

    FordResult armour = ford("dicon_ezugwu_mrap_4x4", 0.8, 10);
    CHECK(!armour.hydrolocked && armour.exitX > 70, "MRAP through 0.8 m at walking pace (x %.1f)", armour.exitX);

    // wet brakes stop longer until dried
    Session s; std::string err;
    CHECK(s.load(lessonFile("drum", flatMap("asphalt"), "toyota_hilux", ""), D, &err), "%s", err.c_str());
    s.command("clear_faults");
    CHECK(s.world.vehicles[0]->water().brakeFactor() == 1.0, "dry brakes full effect");
}

// --------------------------------------------------------------------------- hazards

static void testPedestrian() {
    std::printf("hazard: pedestrian stepping out\n");
    const std::string hz = R"([{"type": "pedestrian", "id": "ped1", "position": [100, -1.75], "heading_deg": 0, "side": "right", "trigger_s": 3.0}])";
    {
        Session s; std::string err;
        CHECK(s.load(lessonFile("ped_ok", flatMap("asphalt"), "toyota_hilux", hz), D, &err), "%s", err.c_str());
        CHECK(s.hazards.hazards().size() == 1 && s.hazards.hazards()[0].figures.size() == 1, "one pedestrian");
        drive(s, 40, true, 60, 200);
        const Hazard& h = s.hazards.hazards()[0];
        CHECK(h.state != Hazard::State::Waiting, "pedestrian stepped out");
        CHECK(!h.struck, "careful driver did not strike the pedestrian");
        CHECK(h.reaction >= 0 && h.reaction < 1.5, "reaction %.2f s", h.reaction);
        CHECK(countEvents(s.assessor, "hazard_no_reaction") == 0 && countEvents(s.assessor, "hazard_late_reaction") == 0, "no hazard faults");
        CHECK(s.assessor.metrics()["hazard_responses"].num() == 1, "metric recorded");
        CHECK(s.world.vehicles[0]->position().x > 150, "drove on after the crossing (x %.1f)", s.world.vehicles[0]->position().x);
    }
    {
        Session s; std::string err;
        CHECK(s.load(lessonFile("ped_bad", flatMap("asphalt"), "toyota_hilux", hz), D, &err), "%s", err.c_str());
        drive(s, 45, false, 30, 200);
        const Hazard& h = s.hazards.hazards()[0];
        bool faulted = countEvents(s.assessor, "hazard_struck") + countEvents(s.assessor, "hazard_no_reaction") + countEvents(s.assessor, "collision") > 0;
        CHECK(faulted, "driver who ignores the pedestrian is scored (struck %d)", h.struck ? 1 : 0);
        if (h.struck) CHECK(hasCritical(s.assessor), "striking a pedestrian is critical");
    }
}

static void testAnimals() {
    std::printf("hazard: goats and cattle\n");
    const std::string hz = R"([{"type": "goats", "id": "g", "position": [80, -1.75], "heading_deg": 0, "count": 5},
                               {"type": "cattle", "id": "c", "position": [200, -1.75], "heading_deg": 0, "count": 2, "hold_s": 4}])";
    Session s; std::string err;
    CHECK(s.load(lessonFile("animals", flatMap("dirt"), "toyota_hilux", hz), D, &err), "%s", err.c_str());
    CHECK(s.hazards.hazards()[0].figures.size() == 5 && s.hazards.hazards()[1].figures.size() == 2, "herd sizes");
    double minSpeedNearCows = 1e9;
    drive(s, 40, true, 120, 300, [&]() {
        const Vehicle& v = *s.world.vehicles[0];
        if (v.position().x > 150 && v.position().x < 200) minSpeedNearCows = std::min(minSpeedNearCows, v.telemetry().speed);
    });
    CHECK(!s.hazards.hazards()[0].struck && !s.hazards.hazards()[1].struck, "no animal struck");
    CHECK(minSpeedNearCows < 1.0, "waited for the cattle (min %.1f m/s)", minSpeedNearCows);
    CHECK(s.hazards.hazards()[1].state == Hazard::State::Done, "cattle moved on");
    CHECK(s.world.vehicles[0]->position().x > 240, "passed after the cattle (x %.1f)", s.world.vehicles[0]->position().x);
}

static void testPothole() {
    std::printf("hazard: potholes\n");
    // a pothole under the right-hand wheels
    const std::string hz = R"([{"type": "pothole", "id": "ph", "position": [60, -2.55], "heading_deg": 0, "radius_m": 0.5, "depth_m": 0.15}])";
    {
        Session s; std::string err;
        CHECK(s.load(lessonFile("ph_fast", flatMap("asphalt"), "toyota_hilux", hz), D, &err), "%s", err.c_str());
        CHECK(s.world.terrain.potholes().size() == 1, "pothole in the terrain");
        drive(s, 65, false, 20, 140);
        CHECK(countEvents(s.assessor, "pothole_strike") == 1, "fast pothole strike scored");
        bool punct = false; for (auto& w : s.world.vehicles[0]->wheels()) punct = punct || w.punctured;
        CHECK(punct, "fast strike punctured a tyre");
    }
    {
        Session s; std::string err;
        CHECK(s.load(lessonFile("ph_slow", flatMap("asphalt"), "toyota_hilux", hz), D, &err), "%s", err.c_str());
        drive(s, 15, false, 50, 140);
        CHECK(countEvents(s.assessor, "pothole_strike") == 0, "slow pass not a fault");
        CHECK(s.assessor.metrics()["potholes_hit"].num() == 1, "but counted as hit");
    }
}

static void testCheckpoint() {
    std::printf("hazard: checkpoint\n");
    const std::string hz = R"([{"type": "checkpoint", "id": "cp", "position": [150, -1.75], "heading_deg": 0, "hold_s": 4}])";
    {
        Session s; std::string err;
        CHECK(s.load(lessonFile("cp_ok", flatMap("asphalt"), "toyota_hilux", hz), D, &err), "%s", err.c_str());
        CHECK(s.hazards.hazards()[0].figures.size() == 10, "pole, officer and 8 drums");
        bool sawHud = false;
        drive(s, 40, true, 120, 260, [&]() { if (!s.hazards.hudLine(s.world, 0).empty()) sawHud = true; });
        const Hazard& h = s.hazards.hazards()[0];
        CHECK(h.cp == 3, "checkpoint drill completed (state %d)", h.cp);
        CHECK(sawHud, "trainee display told them about the checkpoint");
        int faults = countEvents(s.assessor, "checkpoint_approach_speed") + countEvents(s.assessor, "checkpoint_no_stop") +
                     countEvents(s.assessor, "checkpoint_moved_early") + countEvents(s.assessor, "checkpoint_through_speed") + countEvents(s.assessor, "collision");
        CHECK(faults == 0, "careful driver: no checkpoint faults (%d)", faults);
        for (auto& e : s.assessor.events()) std::printf("    %s: %s\n", e.rule.c_str(), e.message.c_str());
    }
    {
        Session s; std::string err;
        CHECK(s.load(lessonFile("cp_bad", flatMap("asphalt"), "toyota_hilux", hz), D, &err), "%s", err.c_str());
        drive(s, 40, false, 40, 260);
        CHECK(countEvents(s.assessor, "checkpoint_no_stop") == 1 && hasCritical(s.assessor), "running the checkpoint is critical");
        CHECK(countEvents(s.assessor, "checkpoint_approach_speed") == 1, "approach speed scored");
    }
}

static void testInstructorAndReplay() {
    std::printf("hazard: instructor commands and replay\n");
    Session s; std::string err;
    CHECK(s.load(lessonFile("instr", flatMap("asphalt"), "toyota_hilux", ""), D, &err), "%s", err.c_str());
    CHECK(s.hazards.empty(), "no hazards in the lesson");
    drive(s, 30, true, 8, 600);
    Json r = s.command("hazard pedestrian 35 left");
    CHECK(r["ok"].boolean() && s.hazards.hazards().size() == 1 && s.hazards.hazards()[0].spec.side == 1, "pedestrian placed ahead, from the left");
    CHECK(!s.command("hazard dragon").operator[]("ok").boolean(), "unknown hazard refused");
    CHECK(s.command("hazard pothole 60")["ok"].boolean() && s.world.terrain.potholes().size() == 1, "pothole placed");
    CHECK(s.command("hazard checkpoint at 400 -1.75 0")["ok"].boolean(), "checkpoint at a map point");
    CHECK(s.command("hazard")["hazards"].size() == 3, "list");
    drive(s, 30, true, 50, 600);
    std::uint64_t h1 = s.stateHash();
    Json rec = s.recording();
    std::uint64_t h2 = 0;
    Session::replay(rec, D, &h2);
    CHECK(h1 == h2, "replay with instructor hazards is exact (%llu vs %llu)", static_cast<unsigned long long>(h1), static_cast<unsigned long long>(h2));
    CHECK(s.command("hazard clear")["ok"].boolean() && s.hazards.empty() && s.world.terrain.potholes().empty(), "clear removes instructor hazards");
}

static void testLessons() {
    std::printf("shipped lessons load\n");
    for (const char* l : {"hazards_kaduna_unguwar_sarki", "offroad_water_sand"}) {
        Session s; std::string err;
        bool ok = s.load(D + "/lessons/" + l + ".json", D, &err);
        CHECK(ok, "%s: %s", l, err.c_str());
        if (!ok) continue;
        // the reference driver (as ids_headless --auto) completes it without faults
        auto legs = AutoDriverPlan::fromLessonJson(Json::loadFile(D + "/lessons/" + l + ".json")["autodriver"]);
        AutoDriver d; d.setPlan(legs[0]);
        for (int i = 0; i < 100 * 600 && !s.finished(); ++i) {
            bool urgent = false; double cap = s.advisorySpeed(0, d.plan().path, d.targetIndex(), &urgent); d.setSpeedCap(cap, urgent);
            DriverConditions dc = s.driverConditions(0);
            d.setConditions(dc.headlights, dc.fogLights, dc.wipers, dc.maxKph, dc.blackout, dc.nightVision);
            s.tick(d.update(*s.world.vehicles[0], World::kControlDt));
        }
        CHECK(s.assessor.finishReason() == "completed" && s.assessor.events().empty(), "%s: reference drive %s, %d faults, score %.0f",
              l, s.assessor.finishReason().c_str(), static_cast<int>(s.assessor.events().size()), s.assessor.score());
        for (auto& e : s.assessor.events()) std::printf("    %s: %s\n", e.rule.c_str(), e.message.c_str());
    }
}

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);   // keep progress visible if a check crashes
    testTerrain();
    testSoftGround();
    testWater();
    testPedestrian();
    testAnimals();
    testPothole();
    testCheckpoint();
    testInstructorAndReplay();
    testLessons();
    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
