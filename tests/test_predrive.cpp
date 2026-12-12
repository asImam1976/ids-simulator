// IDS Engine - tests for the pre-drive vehicle check (first parade, docs/PREDRIVE.md) and fuel:
// item lists per vehicle, inspection conditions, scoring of a good, a careless and a skipped check,
// topping up, unfit vehicles, every defect's effect on the vehicle, fuel use, running dry (petrol
// and diesel with bleeding), the lessons, and exact replay of a recorded check.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>
#include "ids/autodriver.h"
#include "ids/session.h"

using namespace ids;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, ...) do { if (cond) { ++g_pass; } else { ++g_fail; std::printf("  FAIL %s:%d: %s  ", __FILE__, __LINE__, #cond); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static const std::string D = IDS_DATA_DIR;
static const bool kTrace = std::getenv("PREDRIVE_TRACE") != nullptr;

static int countEvents(const Assessor& a, const std::string& rule, const std::string& text = "") {
    int n = 0;
    for (auto& e : a.events()) if (e.rule == rule && (text.empty() || e.message.find(text) != std::string::npos)) ++n;
    return n;
}
static void dumpEvents(const Assessor& a) {
    for (auto& e : a.events()) std::printf("    %.1f %s: %s (-%.0f%s)\n", e.time, e.rule.c_str(), e.message.c_str(), e.penalty, e.critical ? " CRIT" : "");
}
static std::string writeTemp(const std::string& name, const Json& j) {
    std::filesystem::path p = std::filesystem::temp_directory_path() / ("ids_predrive_" + name + ".json");
    j.saveFile(p.string());
    return p.string();
}

// Stationary inputs for checking an item: handbrake on, belt on, ignition as the item needs.
static DriverInputs holdFor(const CheckItemDef& d, bool running) {
    DriverInputs in; in.handbrake = 1; in.seatbelt = true;
    in.ignition = running || d.needs == "ignition_on" || d.needs == "engine_running" || d.where == "cab";
    if (d.needs == "engine_off") in.ignition = false;
    return in;
}

static bool engineRunning(Session& s) { return s.world.vehicles[0]->powertrain().state().running; }

// Stage 5: ignition on, crank until the engine runs.
static void startEngine(Session& s) {
    DriverInputs in; in.handbrake = 1; in.seatbelt = true; in.ignition = true; in.clutch = 1;
    for (int k = 0; k < 400 && !engineRunning(s); ++k) { in.starter = true; s.tick(in); }
    in.starter = false;
    for (int k = 0; k < 100; ++k) s.tick(in);
}

// Stage 6: walking pace on the main road, then a firm stop.
static void walkingPaceTest(Session& s) {
    Vehicle& v = *s.world.vehicles[0];
    AutoDriver ad; AutoDriverPlan p; Vec3 at = v.position();
    p.path = {{at.x, at.y, 0}, {at.x + 200, at.y, 0}}; p.cruiseKph = 7; p.doProcedure = false; ad.setPlan(p);
    for (int k = 0; k < 800; ++k) { DriverInputs in = ad.update(v, World::kControlDt); in.seatbelt = true; s.tick(in); }
    DriverInputs stop; stop.ignition = true; stop.seatbelt = true; stop.brake = 0.6; stop.clutch = 1; stop.gear = 0;
    for (int k = 0; k < 300; ++k) s.tick(stop);
    stop.handbrake = 1; stop.brake = 0;
    for (int k = 0; k < 50; ++k) s.tick(stop);
}

// Inspects one item and waits until the inspection is complete.
static bool inspect(Session& s, int i) {
    const CheckItemDef& d = s.predrive.items()[static_cast<std::size_t>(i)];
    if ((d.needs == "engine_running" || d.needs == "rolling") && !engineRunning(s)) startEngine(s);
    if (d.needs == "rolling") {
        Json r = s.command("check inspect " + d.id);
        if (!r["ok"].boolean()) return false;
        walkingPaceTest(s);
        return s.predrive.itemStates()[static_cast<std::size_t>(i)].inspected;
    }
    DriverInputs in = holdFor(d, engineRunning(s));
    for (int k = 0; k < 5; ++k) s.tick(in);   // ignition change takes effect
    Json r = s.command("check inspect " + d.id);
    if (!r["ok"].boolean()) { if (kTrace) std::printf("    refused %s: %s\n", d.id.c_str(), r.get("error", "").c_str()); return false; }
    int n = static_cast<int>(d.timeS / World::kControlDt) + 3;
    for (int k = 0; k < n; ++k) s.tick(in);
    return s.predrive.itemStates()[static_cast<std::size_t>(i)].inspected;
}

// A thorough check in stage order: every item inspected; defects reported, topped up when a driver may.
// careless = everything marked serviceable without looking properly.
static void doCheck(Session& s, bool careless, bool declareDone = true) {
    const auto& items = s.predrive.items();
    for (std::size_t i = 0; i < items.size(); ++i) {
        CHECK(inspect(s, static_cast<int>(i)), "inspected %s", items[i].id.c_str());
        Json st = s.predrive.status(s.world)["items"][i];
        bool defect = st.get("state", "ok") != "ok";
        Json r = s.command(std::string("check ") + (defect && !careless ? "defect " : "ok ") + items[i].id);
        CHECK(r["ok"].boolean(), "marked %s", items[i].id.c_str());
        if (defect && !careless && st.get("severity", "") == "topup") {
            Json t = s.command("check topup " + items[i].id);
            CHECK(t["ok"].boolean(), "topped up %s: %s", items[i].id.c_str(), t.get("error", "").c_str());
        }
    }
    if (declareDone) s.command("check done");
}

static void testItems() {
    std::printf("item lists\n");
    Session s; std::string err;
    CHECK(s.load(D + "/lessons/predrive_first_parade_hilux.json", D, &err), "load: %s", err.c_str());
    const auto& it = s.predrive.items();
    CHECK(it.size() == 28, "Hilux: 24 items (no air brakes) + 4 tyres (%zu)", it.size());
    CHECK(s.predrive.letter(it.front()) == "1" && s.predrive.letter(it.back()) == "6", "six stages in order, 1 to 6");
    CHECK(it.front().id == "logbook" && s.predrive.findItem("air_pressure") < 0, "logbook first; no air pressure on a Hilux");
    CHECK(s.predrive.required() && s.predrive.active(), "required by the lesson");
    int planted = static_cast<int>(s.predrive.status(s.world).get("defects", 0.0));
    CHECK(planted == 3, "three planted defects (%d)", planted);
    // a tracked vehicle has track items instead of tyres; a 6-wheel truck six tyres
    Json L = Json::loadFile(D + "/lessons/predrive_first_parade_hilux.json");
    L["vehicle"] = "vehicles/vp1_type89_tracked.json"; L["predrive"]["defects"] = Json::array();
    Session t; CHECK(t.load(writeTemp("tracked", L), D, &err), "load: %s", err.c_str());
    CHECK(t.predrive.findItem("track_left") >= 0 && t.predrive.findItem("tyre_0") < 0, "tracked: track items");
    Session u; u.load(D + "/lessons/predrive_first_parade_truck.json", D);
    CHECK(u.predrive.findItem("tyre_3") >= 0, "LPT 1618: a tyre item per wheel station");
    CHECK(u.predrive.findItem("air_pressure") >= 0, "LPT 1618 (air brakes): air pressure item");
    // the lesson can leave items out
    L = Json::loadFile(D + "/lessons/predrive_first_parade_hilux.json");
    Json skip = Json::array(); skip.push("washer"); skip.push("tyre"); L["predrive"]["skip"] = skip; L["predrive"]["defects"] = Json::array();
    Session w; w.load(writeTemp("skip", L), D);
    CHECK(w.predrive.items().size() == 23, "skip washer and tyres (%zu)", w.predrive.items().size());
    // every lesson without a predrive block still offers the check (instructor can plant defects)
    Session x; x.load(D + "/lessons/basic_moveoff_stop.json", D);
    CHECK(x.predrive.enabled() && !x.predrive.required() && !x.predrive.active(), "plain lesson: available, not required");
    CHECK(x.command("predrive defect engine_oil low")["ok"].boolean(), "plant on a plain lesson");
    CHECK(!x.command("predrive defect engine_oil purple")["ok"].boolean(), "unknown state refused");
    CHECK(!x.command("predrive defect wings low")["ok"].boolean(), "unknown item refused");
}

static void testConditions() {
    std::printf("inspection conditions\n");
    Session s; s.load(D + "/lessons/predrive_first_parade_hilux.json", D);
    DriverInputs in; in.handbrake = 0;
    for (int k = 0; k < 10; ++k) s.tick(in);
    Json r = s.command("check inspect engine_oil");
    CHECK(!r["ok"].boolean() && r.get("refused", "") == "handbrake", "handbrake first (%s)", r.get("refused", "").c_str());
    in.handbrake = 1;
    for (int k = 0; k < 10; ++k) s.tick(in);
    r = s.command("check inspect horn");
    CHECK(!r["ok"].boolean() && r.get("refused", "") == "ignition_on", "ignition on for the horn");
    r = s.command("check ok engine_oil");
    CHECK(!r["ok"].boolean() && r.get("refused", "") == "not_inspected", "cannot mark before inspecting");
    r = s.command("check inspect brake_test");
    CHECK(!r["ok"].boolean() && r.get("refused", "") == "engine_running", "brake test needs the engine running");
    r = s.command("check inspect seat_belt");
    CHECK(!r["ok"].boolean() && r.get("refused", "") == "seatbelt", "belt on for the cab stage");
    {   // a flat battery is found by trying to start, so it can be inspected with the ignition on
        Session b; b.load(D + "/lessons/predrive_first_parade_hilux.json", D);
        b.command("predrive defect battery flat");
        DriverInputs ig; ig.ignition = true; ig.handbrake = 1;
        for (int k = 0; k < 10; ++k) b.tick(ig);
        CHECK(!b.world.vehicles[0]->powertrain().state().running, "flat battery: no start");
        CHECK(b.command("check inspect battery")["ok"].boolean(), "flat battery inspectable with the ignition on");
        CHECK(!b.command("check inspect gauges")["ok"].boolean(), "gauges still need a running engine");
    }
    // engine running: no dipstick check
    Json L = Json::loadFile(D + "/lessons/predrive_first_parade_hilux.json"); L["start"]["engine_running"] = true;
    Session e; e.load(writeTemp("running", L), D);
    DriverInputs run; run.ignition = true; run.handbrake = 1;
    for (int k = 0; k < 50; ++k) e.tick(run);
    r = e.command("check inspect engine_oil");
    CHECK(!r["ok"].boolean() && r.get("refused", "") == "engine_off", "engine off for the oil");
    // inspection takes time; the reading follows the state
    CHECK(inspect(s, s.predrive.findItem("engine_oil")), "oil inspected");
    auto rd = s.predrive.reading("engine_oil", s.world);
    CHECK(rd.first == "check.read.engine_oil.low", "oil reading key %s", rd.first.c_str());
    rd = s.predrive.reading("tyre_1", s.world);
    CHECK(rd.first == "check.read.tyre.low" && rd.second.size() == 2 && std::atof(rd.second[0].c_str()) < 0.6 * std::atof(rd.second[1].c_str()),
          "tyre reading %s %s kPa", rd.second.empty() ? "" : rd.second[0].c_str(), rd.second.size() < 2 ? "" : rd.second[1].c_str());
    // a planted low tyre really is softer
    CHECK(s.world.vehicles[0]->wheelPressureKpa(1) < 0.6 * s.world.vehicles[0]->wheelSpecKpa(1), "tyre 1 under-inflated");
}

static void testScoring() {
    std::printf("scoring\n");
    {   // thorough check: full marks, lesson ends on "done", tyre inflated, oil topped up
        Session s; s.load(D + "/lessons/predrive_first_parade_hilux.json", D);
        doCheck(s, false);
        if (kTrace) dumpEvents(s.assessor);
        CHECK(s.finished() && s.assessor.passed() && s.assessor.score() > 99.9, "thorough check passes with full marks (%.1f, %s)", s.assessor.score(), s.assessor.finishReason().c_str());
        CHECK(s.world.vehicles[0]->wheelPressureKpa(1) > 0.95 * s.world.vehicles[0]->wheelSpecKpa(1), "tyre inflated");
        CHECK(s.assessor.metrics()["predrive"].get("found", 0.0) == 3, "3 defects found in the metrics");
    }
    {   // careless: everything "serviceable": two missed defects and one missed unfit defect (critical)
        Session s; s.load(D + "/lessons/predrive_first_parade_hilux.json", D);
        doCheck(s, true);
        if (kTrace) dumpEvents(s.assessor);
        CHECK(countEvents(s.assessor, "predrive", "defect missed") == 3, "3 missed defects");
        CHECK(s.finished() && !s.assessor.passed(), "careless check fails (missed lamp failure is critical)");
    }
    {   // skipped: declares done without looking
        Session s; s.load(D + "/lessons/predrive_first_parade_hilux.json", D);
        s.command("check done");
        CHECK(countEvents(s.assessor, "predrive", "without a first parade check") == 1, "no check scored once");
    }
    {   // partial: false report, not topped up
        Session s; s.load(D + "/lessons/predrive_first_parade_hilux.json", D);
        inspect(s, s.predrive.findItem("horn")); s.command("check defect horn");
        inspect(s, s.predrive.findItem("engine_oil")); s.command("check defect engine_oil");
        CHECK(!s.command("check topup horn")["ok"].boolean(), "nothing to top up on a good horn");
        s.command("check done");
        if (kTrace) dumpEvents(s.assessor);
        CHECK(countEvents(s.assessor, "predrive", "not there") == 1, "false report");
        CHECK(countEvents(s.assessor, "predrive", "not topped up") == 1, "oil not topped up");
        CHECK(countEvents(s.assessor, "predrive", "not checked") == 1, "unchecked items, one capped event");
        CHECK(!s.command("check ok horn")["ok"].boolean(), "marks locked once scored");
    }
    {   // the truck: unfit vehicle found and reported. Topping up a leak is refused; driving it is critical.
        Session s; s.load(D + "/lessons/predrive_first_parade_truck.json", D);
        int c = s.predrive.findItem("coolant");
        inspect(s, c); s.command("check defect coolant");
        Json r = s.command("check topup coolant");
        CHECK(!r["ok"].boolean() && r.get("refused", "") == "fitter", "a leak needs a fitter");
        Json L = Json::loadFile(D + "/lessons/predrive_first_parade_truck.json"); L["predrive"]["finish_on_done"] = false; L["start"]["engine_running"] = true;
        Session d; d.load(writeTemp("drive_unfit", L), D);
        for (std::size_t i = 0; i < d.predrive.items().size(); ++i) {
            const auto& id = d.predrive.items()[i].id;
            if (id != "coolant" && id != "engine_oil" && id != "fan_belt") continue;
        }
        // report the coolant leak without the dipstick check (engine running), then drive off
        d.command("predrive repair tyre_3");
        DriverInputs in; in.ignition = true; in.handbrake = 1;
        for (int k = 0; k < 20; ++k) d.tick(in);
        CHECK(!d.command("check inspect coolant")["ok"].boolean(), "radiator not checked hot");
        // instructor ends the walk-round, trainee drives off anyway
        AutoDriver ad; AutoDriverPlan p; p.path = {{-120, -1.75, 0}, {150, -1.75, 0}}; p.cruiseKph = 30; p.doProcedure = false; ad.setPlan(p);
        for (int k = 0; k < 1500; ++k) d.tick(ad.update(*d.world.vehicles[0], World::kControlDt));
        if (kTrace) dumpEvents(d.assessor);
        CHECK(countEvents(d.assessor, "predrive", "Coolant reservoir (engine cold) leaking") == 1, "coolant leak missed (scored at move-off)");
        CHECK(!d.assessor.passed(), "missing an unfit defect fails");
        // reported and driven anyway
        L["start"]["engine_running"] = false;
        Session e; e.load(writeTemp("drive_reported", L), D);
        e.command("predrive repair tyre_3"); e.command("predrive repair logbook");
        inspect(e, e.predrive.findItem("coolant")); e.command("check defect coolant");
        e.command("check done");
        CHECK(e.assessor.passed() || countEvents(e.assessor, "predrive", "not checked") == 1, "reported leak not penalised");
        AutoDriver ae; AutoDriverPlan pe; pe.path = {{-120, -1.75, 0}, {150, -1.75, 0}}; pe.cruiseKph = 30; pe.doProcedure = true; ae.setPlan(pe);
        for (int k = 0; k < 3000; ++k) e.tick(ae.update(*e.world.vehicles[0], World::kControlDt));
        if (kTrace) dumpEvents(e.assessor);
        CHECK(countEvents(e.assessor, "predrive", "reported unfit") == 1, "drove a vehicle reported unfit");
        CHECK(!e.assessor.passed(), "and that is critical");
    }
}

static Json xy(double x, double y) { Json p = Json::array(); p.push(x); p.push(y); return p; }
static DriverInputs crank(bool starter) { DriverInputs in; in.ignition = true; in.starter = starter; in.handbrake = 1; return in; }

static void testEffects() {
    std::printf("defect effects\n");
    Json L = Json::loadFile(D + "/lessons/predrive_first_parade_hilux.json");
    // missing an unfit defect is critical (ends the lesson) by default; here the trainee drives on to feel it
    Json sc = Json::object(); sc["missed_unfit_critical"] = false;
    L["predrive"] = Json::object(); L["predrive"]["scoring"] = sc; L["time_limit_s"] = 3000.0;
    std::string base = writeTemp("effects", L);
    {   // flat battery: the starter does nothing; repaired, it starts
        Session s; s.load(base, D);
        s.command("predrive defect battery flat");
        for (int k = 0; k < 200; ++k) s.tick(crank(true));
        CHECK(!s.world.vehicles[0]->powertrain().state().running, "flat battery: no start");
        s.command("predrive repair battery");
        for (int k = 0; k < 200; ++k) s.tick(crank(true));
        CHECK(s.world.vehicles[0]->powertrain().state().running, "repaired: starts");
    }
    {   // failed lamps stay dark whatever the switch says
        Session s; s.load(base, D);
        s.command("predrive defect lights failed");
        DriverInputs in = crank(false); in.headlights = true;
        for (int k = 0; k < 5; ++k) s.tick(in);
        CHECK(!s.world.vehicles[0]->lastInputs().headlights, "lamps dark");
        s.command("clear_faults");
        for (int k = 0; k < 5; ++k) s.tick(in);
        CHECK(s.world.vehicles[0]->lastInputs().headlights, "clear_faults repairs them");
    }
    {   // oil below MIN: warning, then the engine seizes
        Session s; s.load(base, D);
        s.command("predrive defect engine_oil low");
        for (int k = 0; k < 200; ++k) s.tick(crank(k < 150));
        CHECK(s.world.vehicles[0]->powertrain().state().running, "started");
        DriverInputs idle = crank(false);
        for (int k = 0; k < 25000; ++k) s.tick(idle);
        CHECK(s.world.vehicles[0]->faults().oilPressureWarning, "oil warning after 4 min");
        for (int k = 0; k < 40000; ++k) s.tick(idle);
        CHECK(!s.world.vehicles[0]->powertrain().state().running && s.world.vehicles[0]->faults().engineFailure, "seized after 10 min");
        bool logged = false; for (auto& l : s.log) logged = logged || l.find("engine seized") != std::string::npos;
        CHECK(logged, "seizure logged");
    }
    {   // coolant leak: overheat, limp mode
        Session s; s.load(base, D);
        s.command("predrive defect coolant leak");
        for (int k = 0; k < 200; ++k) s.tick(crank(k < 150));
        for (int k = 0; k < 26000; ++k) s.tick(crank(false));
        CHECK(s.world.vehicles[0]->faults().overheatWarning && s.world.vehicles[0]->faults().powerFactor < 0.6, "coolant leak: overheat and limp");
    }
    {   // walking-pace test defects and the charging lamp
        Session s; s.load(base, D);
        s.command("predrive defect parking_brake weak"); s.command("predrive defect steering_test heavy");
        s.command("predrive defect brake_test pulls"); s.command("predrive defect battery charging");
        s.tick(crank(false));
        const Faults& F = s.world.vehicles[0]->faults();
        CHECK(F.handbrakeFactor < 0.5 && F.steeringAssistLoss && F.brakeFluidFactor < 0.7 && F.chargingFault, "parking brake, steering, brakes, charging");
        s.command("predrive repair all");
        s.tick(crank(false));
        CHECK(F.handbrakeFactor > 0.99 && !F.steeringAssistLoss && F.brakeFluidFactor > 0.99 && !F.chargingFault, "repaired by the fitter");
    }
    {   // starting the engine before the cold-engine checks
        Session s; s.load(D + "/lessons/predrive_first_parade_hilux.json", D);
        startEngine(s);
        CHECK(countEvents(s.assessor, "predrive", "before the cold-engine checks") == 1, "engine started too early");
    }
    {   // brake fluid leak: braking falls away while driving
        Session s; s.load(base, D);
        s.command("predrive defect brake_fluid leak");
        s.tick(crank(false));
        double f0 = s.world.vehicles[0]->faults().brakeFluidFactor;
        CHECK(f0 < 0.85 && f0 > 0.7, "brake fluid leak: spongy at once (%.2f)", f0);
    }
    {   // cut sidewall: bursts after driving on it
        Json M = L; M["start"]["engine_running"] = true; M["start"]["position"] = xy(-150, -1.75);
        Session s; s.load(writeTemp("cut", M), D);
        s.command("predrive defect tyre_2 cut");
        AutoDriver ad; AutoDriverPlan p; p.path = {{-150, -1.75, 0}, {150, -1.75, 0}}; p.cruiseKph = 75; p.doProcedure = false; ad.setPlan(p);
        bool burst = false;
        for (int k = 0; k < 20000 && !burst; ++k) { s.tick(ad.update(*s.world.vehicles[0], World::kControlDt)); burst = s.world.vehicles[0]->wheels()[2].blownOut; }
        CHECK(burst, "cut tyre burst");
    }
}

static void testFuel() {
    std::printf("fuel\n");
    Json L = Json::loadFile(D + "/lessons/predrive_first_parade_hilux.json");
    L["predrive"] = Json::object(); L["start"]["engine_running"] = true; L["start"]["position"] = xy(-150, -1.75); L["time_limit_s"] = 3000.0;
    {   // consumption at a steady 60 km/h in a plausible range for a 2.7 petrol pick-up
        Session s; s.load(writeTemp("fuel", L), D);
        Vehicle& v = *s.world.vehicles[0];
        CHECK(std::fabs(v.fuelTankLitres() - 80) < 0.1, "Hilux tank 80 L (%.0f)", v.fuelTankLitres());
        AutoDriver ad; AutoDriverPlan p; p.path = {{-150, -1.75, 0}, {150, -1.75, 0}}; p.cruiseKph = 60; p.doProcedure = false; ad.setPlan(p);
        double x0 = 0, f0 = 0;
        for (int k = 0; k < 2900; ++k) {
            s.tick(ad.update(v, World::kControlDt));
            if (k == 2200) { x0 = v.position().x; f0 = v.fuelUsedLitres(); }
        }
        double km = (v.position().x - x0) / 1000, l = v.fuelUsedLitres() - f0;
        double per100 = l / std::max(0.01, km) * 100;
        std::printf("  Hilux at 60 km/h: %.1f L/100 km\n", per100);
        CHECK(per100 > 5 && per100 < 14, "plausible consumption (%.1f L/100 km)", per100);
        Json info = s.command("info");
        CHECK(info.get("tank_l", 0.0) == 80 && info.get("fuel_l", 0.0) < 80, "info reports fuel");
    }
    {   // petrol runs dry: surges, stops, will not start; refuelled, it starts again
        Session s; s.load(writeTemp("dry", L), D);
        Vehicle& v = *s.world.vehicles[0];
        s.command("fuel 0.05"); s.command("fuel rate 50");
        DriverInputs in = crank(false);
        for (int k = 0; k < 3000; ++k) s.tick(in);
        CHECK(!v.powertrain().state().running && v.fuelStarved(), "ran dry");
        bool logged = false; for (auto& l : s.log) logged = logged || l.find("out of fuel") != std::string::npos;
        CHECK(logged, "out of fuel logged");
        for (int k = 0; k < 200; ++k) s.tick(crank(true));
        CHECK(!v.powertrain().state().running, "no restart when dry");
        s.command("fuel full");
        for (int k = 0; k < 200; ++k) s.tick(crank(k < 150));
        CHECK(v.powertrain().state().running, "petrol restarts once refuelled");
    }
    {   // diesel runs dry: refuelling is not enough until the system is bled
        Json T = Json::loadFile(D + "/lessons/predrive_first_parade_truck.json");
        T["predrive"] = Json::object(); T["start"]["engine_running"] = true; T["fuel"] = Json::object();
        Session s; s.load(writeTemp("diesel", T), D);
        Vehicle& v = *s.world.vehicles[0];
        CHECK(std::fabs(v.fuelTankLitres() - 350) < 0.1, "LPT 1618 tank 350 L");
        s.command("fuel 0.05"); s.command("fuel rate 50");
        for (int k = 0; k < 3000; ++k) s.tick(crank(false));
        CHECK(v.fuelAirlocked(), "diesel airlocked after running dry");
        s.command("fuel full");
        for (int k = 0; k < 300; ++k) s.tick(crank(true));
        CHECK(!v.powertrain().state().running, "no start with air in the pump");
        s.command("fuel bleed");
        for (int k = 0; k < 300; ++k) s.tick(crank(k < 250));
        CHECK(v.powertrain().state().running, "starts once bled");
    }
    {   // a fuel leak drains the tank; the planted "low fuel" item reads low
        Session s; s.load(writeTemp("leak", L), D);
        double f0 = s.world.vehicles[0]->fuelLitres();
        s.command("predrive defect fuel_leak leak");
        DriverInputs off; off.handbrake = 1;
        for (int k = 0; k < 6000; ++k) s.tick(off);
        CHECK(f0 - s.world.vehicles[0]->fuelLitres() > 0.4, "leak drained %.2f L in a minute", f0 - s.world.vehicles[0]->fuelLitres());
        s.command("predrive defect fuel_level low");
        CHECK(s.predrive.reading("fuel_level", s.world).first == "check.read.fuel_level.low", "fuel gauge reads low");
    }
}

static void testCheckAndDrive() {
    std::printf("check and drive lesson, replay\n");
    const std::string path = D + "/lessons/predrive_check_and_drive_hilux.json";
    Json lj = Json::loadFile(path);
    {   // thorough check, start up, drive to the finish
        Session s; std::string err;
        CHECK(s.load(path, D, &err), "load: %s", err.c_str());
        doCheck(s, false);
        CHECK(!s.finished(), "the drive follows the check");
        CHECK(s.world.vehicles[0]->fuelLitres() > 79, "refuelled");
        AutoDriver ad; ad.setPlan(AutoDriverPlan::fromLessonJson(lj["autodriver"])[0]);
        for (int k = 0; k < 60000 && !s.finished(); ++k) s.tick(ad.update(*s.world.vehicles[0], World::kControlDt));
        if (kTrace) dumpEvents(s.assessor);
        CHECK(s.finished() && s.assessor.passed(), "passes (%.1f, %s)", s.assessor.score(), s.assessor.finishReason().c_str());
        // the recording replays to the same state
        std::uint64_t h = 0;
        Json rec = s.recording();
        Session::replay(rec, D, &h);
        CHECK(h == s.stateHash(), "replay hash matches");
    }
    {   // no check: drives off nearly dry, runs out of fuel on the road
        Session s; s.load(path, D);
        AutoDriver ad; ad.setPlan(AutoDriverPlan::fromLessonJson(lj["autodriver"])[0]);
        bool dry = false;
        for (int k = 0; k < 60000 && !s.finished() && !dry; ++k) { s.tick(ad.update(*s.world.vehicles[0], World::kControlDt)); dry = s.world.vehicles[0]->fuelStarved(); }
        if (kTrace) dumpEvents(s.assessor);
        CHECK(countEvents(s.assessor, "predrive", "without a first parade check") == 1, "moved off unchecked");
        CHECK(dry, "ran out of fuel on the drive (%.2f L left at %.0f m)", s.world.vehicles[0]->fuelLitres(), s.world.vehicles[0]->position().x);
    }
}

static void testCatalog() {
    std::printf("scenario catalogue entries\n");
    Json c = Json::loadFile(D + "/scenario/catalog.json");
    int n = 0;
    for (auto& it : c["items"].items()) if (it.get("category", "") == "Pre-drive checks") ++n;
    CHECK(n >= 3, "pre-drive items in the catalogue (%d)", n);
    // every item the catalogue offers exists on a Hilux and a truck
    Session s; s.load(D + "/lessons/predrive_first_parade_truck.json", D);
    for (auto& it : c["items"].items()) {
        if (it.get("category", "") != "Pre-drive checks") continue;
        for (auto& p : it["params"].items()) {
            if (p.get("name", "") != "item") continue;
            for (auto& o : p["options"].items()) CHECK(s.predrive.findItem(o.str()) >= 0, "catalogue item %s exists", o.str().c_str());
        }
    }
}

int main() {
    testItems();
    testConditions();
    testScoring();
    testEffects();
    testFuel();
    testCheckAndDrive();
    testCatalog();
    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
