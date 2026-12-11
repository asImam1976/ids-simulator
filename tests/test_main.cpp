// IDS Engine - unit and acceptance tests (no external framework).
#include <cstdio>
#include <functional>
#include <string>
#include <vector>
#include "ids/autodriver.h"
#include "ids/session.h"

using namespace ids;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, ...) do { if (cond) { ++g_pass; } else { ++g_fail; std::printf("  FAIL %s:%d: %s  ", __FILE__, __LINE__, #cond); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static const std::string D = IDS_DATA_DIR;

static Json flatMap() { Json m = Json::object(); m["extent"] = 2000.0; return m; }

static void testJson() {
    Json j = Json::parse(R"({"a": [1, 2.5, "x"], "b": {"c": true}, // comment
                          "d": -0.1})");
    CHECK(j["a"].size() == 3, "array size");
    CHECK(j["a"][1].num() == 2.5, "number");
    CHECK(j["b"]["c"].boolean(), "nested bool");
    Json r = Json::parse(j.dump());
    CHECK(r["d"].num() == -0.1, "round trip exact");
    double v = 0.1 + 0.2;
    CHECK(Json::parse(Json(v).dump()).num() == v, "exact double round trip");
}

static void testStaticLoads() {
    for (const char* f : {"toyota_hilux", "toyota_prado", "toyota_hiace", "toyota_coaster", "tata_lpt1618", "tata_lpt1613"}) {
        World w; w.terrain.load(flatMap());
        VehicleProfile p = VehicleProfile::loadFile(D + "/vehicles/" + f + ".json");
        w.addVehicle(p, 0, 0, 0);
        Vehicle& v = *w.vehicles[0];
        DriverInputs hold; hold.handbrake = 1;
        Vec3 p0 = v.position();
        for (int i = 0; i < 300; ++i) w.tick({hold});
        double fz = 0; for (auto& wh : v.wheels()) fz += wh.ts.fz;
        double weight = v.body().totalMass() * kGravity;
        CHECK(std::fabs(fz / weight - 1) < 0.02, "%s: wheel loads %.0f N vs weight %.0f N", f, fz, weight);
        CHECK((v.position() - p0).length() < 0.05, "%s: drift at rest %.3f m", f, (v.position() - p0).length());
        CHECK(std::fabs(rad2deg(v.telemetry().roll)) < 0.5 && std::fabs(rad2deg(v.telemetry().pitch)) < 1.5, "%s: attitude at rest", f);
        CHECK(v.body().stats.brokenBeams == 0, "%s: no damage at rest", f);
    }
}

static void testPayloadSag() {
    World w; w.terrain.load(flatMap());
    VehicleProfile p = VehicleProfile::loadFile(D + "/vehicles/tata_lpt1618.json");
    w.addVehicle(p, 0, 0, 0);
    Vehicle& v = *w.vehicles[0];
    DriverInputs hold; hold.handbrake = 1;
    for (int i = 0; i < 100; ++i) w.tick({hold});
    double c0 = v.wheels()[2].compression;
    v.setPayload(9000);
    for (int i = 0; i < 800; ++i) w.tick({hold});
    double c1 = v.wheels()[2].compression;
    CHECK(c1 > c0 + 0.03, "rear suspension compresses under payload (%.3f -> %.3f)", c0, c1);
    double fz = 0; for (auto& wh : v.wheels()) fz += wh.ts.fz;
    CHECK(std::fabs(fz / (v.body().totalMass() * kGravity) - 1) < 0.03, "laden wheel loads match weight");
}

static void testLessonsPass() {
    for (const char* l : {"basic_moveoff_stop", "basic_hill_start", "basic_reverse_park", "intermediate_wet_loaded_braking", "intermediate_fault_response"}) {
        Session s;
        std::string err;
        bool ok = s.load(D + "/lessons/" + l + ".json", D, &err);
        CHECK(ok, "load %s: %s", l, err.c_str());
        if (!ok) continue;
        auto legs = AutoDriverPlan::fromLessonJson(Json::loadFile(D + "/lessons/" + l + ".json")["autodriver"]);
        AutoDriver d; std::size_t leg = 0; d.setPlan(legs[0]);
        while (!s.finished()) {
            DriverInputs in = d.update(*s.world.vehicles[0], World::kControlDt);
            if (d.done() && leg + 1 < legs.size()) d.setPlan(legs[++leg]);
            s.tick(in);
        }
        CHECK(s.assessor.finishReason() == "completed", "%s finished: %s", l, s.assessor.finishReason().c_str());
        CHECK(s.assessor.passed(), "%s passed with reference driver (score %.1f)", l, s.assessor.score());
    }
}

static Json runRecorded(const std::string& lesson, std::uint64_t& hash) {
    Session s; s.load(lesson, D);
    auto legs = AutoDriverPlan::fromLessonJson(Json::loadFile(lesson)["autodriver"]);
    AutoDriver d; d.setPlan(legs[0]);
    while (!s.finished()) s.tick(d.update(*s.world.vehicles[0], World::kControlDt));
    hash = s.stateHash();
    return s.recording();
}

static void testDeterminismAndReplay() {
    std::string lesson = D + "/lessons/basic_moveoff_stop.json";
    std::uint64_t h1 = 0, h2 = 0, h3 = 0;
    Json r1 = runRecorded(lesson, h1);
    Json r2 = runRecorded(lesson, h2);
    CHECK(h1 == h2, "identical runs give identical state");
    CHECK(r1["report"].dump() == r2["report"].dump(), "identical inputs give identical scores and event logs");
    Json round = Json::parse(r1.dump());
    Json rep = Session::replay(round, D, &h3);
    CHECK(h3 == h1, "replay reproduces final state hash");
    CHECK(rep["score"].num() == r1["report"]["score"].num(), "replay reproduces score");
    CHECK(rep["events"].dump() == r1["report"]["events"].dump(), "replay reproduces scoring events");
}

static void testCrashDeformation() {
    World w;
    Json m = flatMap();
    Json wall = Json::object();
    wall["id"] = "wall"; wall["kind"] = "box"; wall["center"] = Json::array(); wall["center"].push(40.0); wall["center"].push(0.0);
    wall["length"] = 1.0; wall["width"] = 10.0; wall["height"] = 2.0;
    m["obstacles"] = Json::array(); m["obstacles"].push(wall);
    w.terrain.load(m);
    w.addVehicle(VehicleProfile::loadFile(D + "/vehicles/toyota_hilux.json"), 0, 0, 0);
    Vehicle& v = *w.vehicles[0];
    // launch the vehicle at 40 km/h towards the wall
    for (auto& n : v.body().nodes) n.vel = {40 / 3.6, 0, 0};
    for (auto& wh : const_cast<std::vector<Wheel>&>(v.wheels())) wh.omega = 40 / 3.6 / wh.tyre.radius;
    bool collided = false;
    for (int i = 0; i < 400; ++i) {
        w.tick({DriverInputs{}});
        for (auto& e : w.drainEvents()) if (e.type == "collision") collided = true;
    }
    CHECK(collided, "collision event raised");
    CHECK(v.body().stats.plasticDeformation > 0.05, "body deformed plastically (%.3f m)", v.body().stats.plasticDeformation);
    CHECK(v.position().x < 40, "vehicle did not pass through the wall (x=%.2f)", v.position().x);
    bool finite = true; for (auto& n : v.body().nodes) finite = finite && std::isfinite(n.pos.x);
    CHECK(finite, "simulation stays finite after impact");
}

static void testCalibration() {
    CalibrationProfile c = CalibrationProfile::fromJson(Json::loadFile(D + "/devices/example_mixed_brand.json"));
    RawDeviceState wheel{"wheel-guid", "wheelbase", {0, 0, 0}, {}, true};
    RawDeviceState pedals{"pedal-guid", "pedals", {65535, 0, 0}, {}, true};
    RawDeviceState shifter{"shifter-guid", "shifter", {}, std::vector<bool>(16, false), true};
    shifter.buttons[2] = true;  // third gear button
    wheel.axes[0] = 32767.0 * 0.5;  // half right (raw +)
    bool lost = false;
    DriverInputs in = mapInputs(c, {wheel, pedals, shifter}, DriverInputs{}, &lost);
    CHECK(std::fabs(in.steeringWheelDeg - (-c.wheelRotationDeg / 4)) < 2.0, "steering maps to %.1f deg", in.steeringWheelDeg);
    CHECK(in.gear == 3, "H-pattern gear from independent shifter");
    CHECK(!lost, "pedals present");
    DriverInputs in2 = mapInputs(c, {wheel, shifter}, in, &lost);
    CHECK(lost && in2.throttle == 0, "pedal dropout detected and throttle cut");
    AxisCalibration a; a.rawMin = 0; a.rawMax = 100; a.deadzoneLow = 0.1; a.deadzoneHigh = 0.1; a.invert = true;
    CHECK(a.apply(100) == 0 && a.apply(0) == 1 && a.apply(50) == 0.5, "deadzones and inversion");
}

static void testInputFaultAndFaults() {
    Session s; s.load(D + "/lessons/intermediate_fault_response.json", D);
    auto legs = AutoDriverPlan::fromLessonJson(Json::loadFile(D + "/lessons/intermediate_fault_response.json")["autodriver"]);
    AutoDriver d; d.setPlan(legs[0]);
    for (int i = 0; i < 1500; ++i) s.tick(d.update(*s.world.vehicles[0], World::kControlDt));
    double v0 = s.world.vehicles[0]->telemetry().speed;
    CHECK(v0 > 5, "truck moving before dropout (%.1f m/s)", v0);
    s.setInputFault(true);
    for (int i = 0; i < 1500 && s.world.vehicles[0]->telemetry().speed > 0.2; ++i) { DriverInputs in = d.update(*s.world.vehicles[0], World::kControlDt); in.throttle = 1; s.tick(in); }
    CHECK(s.world.vehicles[0]->telemetry().speed < 0.3, "controlled stop after input loss");
    Json r = s.command("fault puncture 0");
    CHECK(r["ok"].boolean() && s.world.vehicles[0]->wheels()[0].punctured, "instructor puncture fault");
    r = s.command("fault nonsense");
    CHECK(!r["ok"].boolean(), "unknown fault rejected");
}

static void testAirBrakes() {
    World w; w.terrain.load(flatMap());
    w.addVehicle(VehicleProfile::loadFile(D + "/vehicles/tata_lpt1618.json"), 0, 0, 0);
    Vehicle& v = *w.vehicles[0];
    v.powertrain().state().airPressureBar = 3.0;  // below spring-brake threshold
    DriverInputs in; in.ignition = true;
    w.tick({in});
    CHECK(v.powertrain().state().springBrakesApplied, "spring brakes apply at low air pressure");
    CHECK(v.powertrain().state().lowAirWarning, "low air warning");
}

static void testHighSpeedStability() {
    // Roads may carry limits up to 200 km/h: the integrator, tyres and aero must stay stable there.
    World w; w.terrain.load(flatMap());
    w.addVehicle(VehicleProfile::loadFile(D + "/vehicles/toyota_hilux.json"), -1500, 0, 0);  // manual in neutral: free coasting
    Vehicle& v = *w.vehicles[0];
    const double vs = 200 / 3.6;
    for (auto& n : v.body().nodes) n.vel = {vs, 0, 0};
    for (auto& wh : const_cast<std::vector<Wheel>&>(v.wheels())) wh.omega = vs / wh.tyre.radius;
    DriverInputs in; in.steeringWheelDeg = 0;
    for (int i = 0; i < 500; ++i) { in.steeringWheelDeg = i > 200 && i < 260 ? 15.0 : 0.0; w.tick({in}); }  // lane-change input
    bool finite = true; for (auto& n : v.body().nodes) finite = finite && std::isfinite(n.pos.x) && std::isfinite(n.vel.x);
    CHECK(finite, "finite state at 200 km/h");
    CHECK(v.telemetry().speedKph > 150, "still travelling fast after 5 s coasting (%.0f km/h)", v.telemetry().speedKph);
    CHECK(v.body().stats.brokenBeams == 0, "no structural failure at 200 km/h");
    CHECK(std::fabs(rad2deg(v.telemetry().roll)) < 10, "stable attitude after lane change at 200 km/h");
}

static void testTurningReferences() {
    VehicleProfile p = VehicleProfile::loadFile(D + "/vehicles/tata_lpt1618.json");
    CHECK(p.turningCircleRef == 20.86 && p.wallToWallRef == 22.55, "LPT 1618 kerb/wall references loaded");
    CHECK(std::fabs(p.axles[0].x - p.axles[1].x - 5.195) < 1e-6, "LPT 1618 references paired with 5,195 mm wheelbase");
}

int main() {
    std::vector<std::pair<const char*, std::function<void()>>> tests = {
        {"json", testJson}, {"static loads", testStaticLoads}, {"payload sag", testPayloadSag},
        {"lessons pass with reference driver", testLessonsPass}, {"determinism and replay", testDeterminismAndReplay},
        {"crash deformation", testCrashDeformation}, {"calibration mapping", testCalibration},
        {"input fault and instructor faults", testInputFaultAndFaults}, {"air brakes", testAirBrakes},
        {"high speed 200 km/h stability", testHighSpeedStability}, {"turning references", testTurningReferences},
    };
    for (auto& [name, fn] : tests) {
        int before = g_fail;
        fn();
        std::printf("%-40s %s\n", name, g_fail == before ? "ok" : "FAILED");
    }
    std::printf("\n%d checks passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
