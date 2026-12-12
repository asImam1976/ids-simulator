// IDS Engine - four-wheel-drive selector tests (docs/FOURWD.md): transfer-case data, the
// selector rules (low range only when stopped with the clutch down), the physics (front axle
// drive, low range, locks), the scoring of 4WD on sealed roads, inputs on the wire, and the
// reference driver on sand and mud.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "ids/autodriver.h"
#include "ids/session.h"
#include "ids/station_net.h"

using namespace ids;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, ...) do { if (cond) { ++g_pass; } else { ++g_fail; std::printf("  FAIL %s:%d: %s  ", __FILE__, __LINE__, #cond); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static const std::string D = IDS_DATA_DIR;
static Json flatMap(const char* surface = "asphalt") { Json m = Json::object(); m["extent"] = 2000.0; m["base_surface"] = surface; return m; }
static VehicleProfile prof(const char* id) { return VehicleProfile::loadFile(D + "/vehicles/" + id + ".json"); }
static void startEngine(Vehicle& v) {
    auto& st = v.powertrain().state();
    st.running = true; st.ignition = true; st.engineOmega = v.profile().engine.idleRpm * 2 * kPi / 60;
}
static int drivenCount(const Vehicle& v) { int n = 0; for (auto& w : v.wheels()) n += w.driven ? 1 : 0; return n; }

static void testProfiles() {
    std::printf("profiles: transfer-case data\n");
    VehicleProfile h = prof("toyota_hilux");
    CHECK(h.transfer.present && !h.transfer.fullTime && std::fabs(h.transfer.lowRatio - 2.566) < 1e-9, "Hilux part-time, low 2.566");
    CHECK(std::string(h.transfer.modeName(0)) == "2H" && std::string(h.transfer.modeName(2)) == "4L" && h.transfer.modeFromName("4h") == 1, "Hilux mode names");
    CHECK(h.transfer.status.find("ENGINEERING ESTIMATE") == 0, "Hilux figures labelled as estimates");
    VehicleProfile p = prof("toyota_prado");
    CHECK(p.transfer.present && p.transfer.fullTime && std::string(p.transfer.modeName(1)) == "H4L" && p.transfer.modeFromName("4L") == 2, "Prado full-time H4/H4L/L4L");
    for (const char* f : {"dicon_vanquisher_4x4", "streit_spartan_4x4", "proforce_viper_4x4"}) {
        VehicleProfile a = prof(f);
        CHECK(a.transfer.present && !a.transfer.fullTime && a.transfer.lowRatio > 2.4 && a.axles[0].selectable, "%s: part-time with low range", f);
    }
    CHECK(prof("vt4_mbt").transfer.present == false && prof("toyota_hiace").transfer.present == false, "others unchanged");

    World w; w.terrain.load(flatMap());
    w.addVehicle(h, 0, 0, 0);
    Vehicle& v = *w.vehicles[0];
    CHECK(v.transfer().mode == 0 && drivenCount(v) == 2 && !v.transfer().frontDriven, "Hilux starts in 2H: rear wheels driven");
    v.setTransferMode(1);
    CHECK(drivenCount(v) == 4 && v.transfer().centreLocked && !v.transfer().low && v.powertrain().transferRatio() == 1.0, "4H: four wheels, centre locked");
    v.setTransferMode(2);
    CHECK(v.transfer().low && std::fabs(v.powertrain().transferRatio() - 2.566) < 1e-9, "4L: low ratio in the driveline");
    v.powertrain().state().gear = 1;
    CHECK(std::fabs(v.powertrain().totalRatio() - h.gearbox.forward[0] * h.gearbox.finalDrive * 2.566) < 1e-9, "total ratio includes low range");
    World w2; w2.terrain.load(flatMap());
    w2.addVehicle(p, 0, 0, 0);
    CHECK(drivenCount(*w2.vehicles[0]) == 4 && !w2.vehicles[0]->transfer().centreLocked, "Prado H4: four wheels, open centre");
}

// The selector rules: 2H<->4H on the move, high<->low range only stopped with the clutch down.
static void testSelectorRules() {
    std::printf("selector: shift rules and refusals\n");
    World w; w.terrain.load(flatMap());
    w.addVehicle(prof("toyota_hilux"), 0, 0, 0);
    Vehicle& v = *w.vehicles[0];
    startEngine(v);
    AutoDriver d; AutoDriverPlan pl; pl.path = {{0, 0, 0}, {5000, 0, 0}}; pl.cruiseKph = 40; pl.stopAtEnd = false; pl.doProcedure = false;
    d.setPlan(pl);
    for (int i = 0; i < 2500; ++i) w.tick({d.update(v, World::kControlDt)});
    CHECK(v.telemetry().speedKph > 25, "moving at %.0f km/h", v.telemetry().speedKph);
    DriverInputs in = d.update(v, World::kControlDt);
    in.transfer = 1;
    w.tick({in});
    CHECK(v.transfer().mode == 1 && drivenCount(v) == 4, "2H -> 4H on the move");
    w.drainEvents();
    in = d.update(v, World::kControlDt); in.transfer = 2;
    w.tick({in});
    bool refused = false; for (auto& e : w.drainEvents()) if (e.type == "transfer_refused") refused = true;
    CHECK(v.transfer().mode == 1 && v.transfer().pending && refused, "4L refused while moving (event sent)");
    // stop, clutch down: the pending 4L now engages
    for (int i = 0; i < 1500; ++i) { DriverInputs s; s.ignition = true; s.brake = 0.8; s.clutch = 1; s.gear = 0; s.transfer = 2; w.tick({s}); }
    CHECK(v.transfer().mode == 2 && !v.transfer().pending, "4L engages once stopped with the clutch down");
    // rear diff lock: not fitted on this Hilux grade
    DriverInputs s; s.ignition = true; s.brake = 0.8; s.clutch = 1; s.transfer = 2; s.diffLock = true;
    w.drainEvents(); w.tick({s});
    CHECK(!v.transfer().rearLocked, "no rear lock on the Low Grade Hilux");
    // Land Cruiser based Vanquisher: rear lock fitted, only in 4L
    World w3; w3.terrain.load(flatMap());
    w3.addVehicle(prof("dicon_vanquisher_4x4"), 0, 0, 0);
    Vehicle& lc = *w3.vehicles[0];
    DriverInputs q; q.ignition = true; q.brake = 0.8; q.clutch = 1; q.diffLock = true;
    w3.tick({q});
    CHECK(!lc.transfer().rearLocked && lc.transfer().rearLockRequested, "rear lock waits for 4L");
    q.transfer = 2; w3.tick({q});
    CHECK(lc.transfer().mode == 2 && lc.transfer().rearLocked, "rear lock in 4L");
    q.transfer = 0; w3.tick({q});
    CHECK(lc.transfer().mode == 0 && !lc.transfer().rearLocked, "back to 2H releases the rear lock");
}

// Physics: full throttle from rest on loose sand; four-wheel drive and low range pull harder.
static double sandRun(int mode, double* spin = nullptr) {
    Json m = flatMap("sand");
    World w; w.terrain.load(m);
    w.addVehicle(prof("toyota_hilux"), 0, 0, 0);
    Vehicle& v = *w.vehicles[0];
    startEngine(v);
    v.setTransferMode(mode);
    AutoDriver d; AutoDriverPlan pl; pl.path = {{0, 0, 0}, {5000, 0, 0}}; pl.cruiseKph = 25; pl.stopAtEnd = false; pl.doProcedure = false; pl.maxGear = 2;
    pl.transfer = v.profile().transfer.modeName(mode);
    d.setPlan(pl);
    double sp = 0; int n = 0;
    for (int i = 0; i < 1500; ++i) {
        w.tick({d.update(v, World::kControlDt)});
        for (auto& wh : v.wheels()) if (wh.driven) { sp += std::fabs(wh.omega * wh.tyre.radius - v.telemetry().forwardSpeed); ++n; }
    }
    if (spin) *spin = n ? sp / n : 0;
    return v.position().x;
}

static void testSandTraction() {
    std::printf("physics: Hilux on loose sand in 2H, 4H and 4L\n");
    double s2 = 0, s4 = 0;
    double d2 = sandRun(0, &s2), d4 = sandRun(1, &s4), dl = sandRun(2);
    CHECK(d4 > d2 * 1.15, "4H gets further than 2H in 15 s (%.1f m vs %.1f m)", d4, d2);
    CHECK(s4 < s2, "less wheelspin in 4H (%.2f vs %.2f m/s)", s4, s2);
    CHECK(dl > 5.0, "4L moves through the sand (%.1f m)", dl);
}

// Hill climb in mud: a 12 % mud slope that defeats the Hilux in 2H is climbed in 4L. (At 20 % the
// PROVISIONAL mud grip of 0.35 is less than the grade plus the mud rolling resistance: no wheeled
// vehicle climbs it, which test_armour uses to show the tracked APC.)
static void testMudClimb() {
    std::printf("physics: 12 %% mud slope in 2H, 4H and 4L\n");
    double gained[3] = {0, 0, 0};
    const char* modes[3] = {"2H", "4L", "4H"};
    for (int k = 0; k < 3; ++k) {
        Json m = flatMap("mud");
        Json ramps = Json::array();
        Json r = Json::object();
        r["center"] = Json::array(); r["center"].push(Json(60.0)); r["center"].push(Json(0.0));
        r["width"] = 20.0; r["heading_deg"] = 0.0; r["grade_percent"] = 12.0; r["up_length"] = 30.0; r["top_length"] = 10.0; r["down_length"] = 30.0;
        ramps.push(r); m["ramps"] = ramps;
        World w; w.terrain.load(m);
        w.addVehicle(prof("toyota_hilux"), 20, 0, 0);
        Vehicle& v = *w.vehicles[0];
        startEngine(v);
        AutoDriver d; AutoDriverPlan pl; pl.path = {{20, 0, 0}, {5000, 0, 0}}; pl.cruiseKph = 7; pl.stopAtEnd = false; pl.doProcedure = false; pl.maxGear = 1;
        pl.transfer = modes[k];
        d.setPlan(pl);
        double zmax = 0;
        for (int i = 0; i < 4000; ++i) { w.tick({d.update(v, World::kControlDt)}); zmax = std::max(zmax, v.position().z); }
        gained[k] = zmax;
    }
    std::printf("  climbed: 2H %.1f m, 4H %.1f m, 4L %.1f m\n", gained[0], gained[2], gained[1]);
    CHECK(gained[0] < 2.5, "2H does not reach the top (%.1f m of 3.6 m)", gained[0]);
    CHECK(gained[1] > 3.3, "4L reaches the top (%.1f m of 3.6 m)", gained[1]);
}

// Locked centre on tarmac: a tight turn in 4H scrubs the tyres (driveline wind-up).
static void testWindUp() {
    std::printf("physics: tight turn on tarmac in 2H and 4H\n");
    double scrub[2] = {0, 0};
    for (int mode = 0; mode < 2; ++mode) {
        World w; w.terrain.load(flatMap());
        w.addVehicle(prof("toyota_hilux"), 0, 0, 0);
        Vehicle& v = *w.vehicles[0];
        startEngine(v);
        v.setTransferMode(mode);
        DriverInputs in; in.ignition = true; in.gear = 1; in.clutch = 1; in.transfer = mode;
        for (int i = 0; i < 50; ++i) w.tick({in});
        in.steeringWheelDeg = 600;
        double acc = 0;
        for (int i = 0; i < 800; ++i) {
            in.clutch = std::max(0.0, 1.0 - i / 150.0); in.throttle = 0.15;
            w.tick({in});
            if (i > 400) for (auto& wh : v.wheels()) acc += std::fabs(wh.ts.fx);
        }
        scrub[mode] = acc;
    }
    CHECK(scrub[1] > 1.5 * scrub[0], "4H fights itself in a tight turn on tarmac (longitudinal tyre force %.0f vs %.0f)", scrub[1], scrub[0]);
}

// Scoring: 4H left in on a sealed road, the lever forced into 4L while moving; inputs on the wire.
static void testScoringAndWire() {
    std::printf("scoring: 4WD on a sealed road, forced lever; recording and network round trip\n");
    Session s; std::string err;
    CHECK(s.load(D + "/lessons/basic_moveoff_stop.json", D, &err), "load %s", err.c_str());
    s.command("transfer 4H");
    CHECK(s.world.vehicles[0]->transfer().mode == 1, "instructor command transfer 4H");
    Json info = s.command("info");
    CHECK(info["four_wd"]["mode"].str() == "4H" && info["four_wd"]["front_driven"].boolean(), "info shows the 4x4 mode");
    CHECK(!s.command("transfer 6H")["ok"].boolean() && !s.command("difflock on")["ok"].boolean(), "bad mode / no diff lock rejected");
    auto legs = AutoDriverPlan::fromLessonJson(Json::loadFile(s.lessonPath)["autodriver"]);
    for (auto& l : legs) l.transfer = "4H";
    AutoDriver d; std::size_t leg = 0; d.setPlan(legs[0]);
    bool forced = false;
    for (long t = 0; t < 60000 && !s.finished(); ++t) {
        DriverInputs in = d.update(*s.world.vehicles[0], World::kControlDt);
        if (!forced && s.world.vehicles[0]->telemetry().speedKph > 15) { in.transfer = 2; forced = true; }
        s.tick(in);
        if (d.done() && leg + 1 < legs.size()) d.setPlan(legs[++leg]);
    }
    bool wind = false, lever = false;
    for (auto& e : s.assessor.events()) { if (e.rule == "four_wd_wind_up") wind = true; if (e.rule == "four_wd_selector") lever = true; }
    CHECK(lever, "lever forced into 4L while moving is scored");
    CHECK(wind || s.world.time() < 25, "4H on the dry sealed yard is scored (%.0f s driven)", s.world.time());

    DriverInputs a; a.transfer = 2; a.diffLock = true;
    DriverInputs j = DriverInputs::fromJson(a.toJson());
    CHECK(j.transfer == 2 && j.diffLock, "recording round trip");
    DriverInputs none = DriverInputs::fromJson(DriverInputs{}.toJson());
    CHECK(none.transfer == -1 && !none.diffLock && !DriverInputs{}.toJson().has("xfer"), "older recordings: no selector");
    DriverInputs n = decodeInputs(encodeInputs(a, 1, 1));
    CHECK(n.transfer == 2 && n.diffLock, "IDSI round trip");
    CHECK(decodeInputs(encodeInputs(DriverInputs{}, 1, 1)).transfer == -1, "IDSI: no selector stays -1");
}

// Reference driver with no plan: picks 4H on reaching the sand and stops for 4L if it bogs down.
static void testReferenceDriverChoice() {
    std::printf("reference driver: 4H for the sand, back to 2H on the tar\n");
    Json m = Json::parse(R"({"name": "4wd test", "base_surface": "sand", "extent": 400, "ground_height": 0,
      "roads": [{"id": "tar", "surface": "asphalt", "points": [[-100, 0, 0, 8], [40, 0, 0, 8]]},
                {"id": "tar2", "surface": "asphalt", "points": [[140, 0, 0, 8], [300, 0, 0, 8]]}]})");
    World w; w.terrain.load(m);
    w.addVehicle(prof("toyota_hilux"), 0, 0, 0);
    Vehicle& v = *w.vehicles[0];
    startEngine(v);
    AutoDriver d; AutoDriverPlan pl; pl.path = {{0, 0, 0}, {280, 0, 0}}; pl.cruiseKph = 25; pl.stopAtEnd = false; pl.doProcedure = false;
    d.setPlan(pl);
    bool used4 = false, back2 = false; double maxX = 0;
    for (int i = 0; i < 9000 && v.position().x < 290; ++i) {
        w.tick({d.update(v, World::kControlDt)});
        if (v.transfer().mode >= 1 && v.position().x > 40 && v.position().x < 140) used4 = true;
        if (v.transfer().mode == 0 && v.position().x > 160) back2 = true;
        maxX = std::max(maxX, v.position().x);
    }
    CHECK(used4, "4WD selected on the sand");
    CHECK(maxX > 200, "crossed the sand onto the tar (%.0f m)", maxX);
    CHECK(back2, "back in 2H on the tar");
}

int main() {
    testProfiles();
    testSelectorRules();
    testSandTraction();
    testMudClimb();
    testWindUp();
    testScoringAndWire();
    testReferenceDriverChoice();
    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
