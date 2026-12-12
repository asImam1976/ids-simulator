// IDS Engine - protected (armoured wheeled) and tracked vehicle tests.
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
static Json flatMap(const char* surface = "asphalt") { Json m = Json::object(); m["extent"] = 2000.0; m["base_surface"] = surface; return m; }
static VehicleProfile prof(const char* id) { return VehicleProfile::loadFile(D + "/vehicles/" + id + ".json"); }
static void startEngine(Vehicle& v) {
    auto& st = v.powertrain().state();
    st.running = true; st.ignition = true; st.engineOmega = v.profile().engine.idleRpm * 2 * kPi / 60;
}

static const char* kArmour[] = {"otokar_cobra_4x4", "streit_typhoon_4x4", "btr_3u_8x8", "vp1_type89_tracked", "t72_mbt",
                                // second set: the rest of the Army's list (data profiles on the same models)
                                "dicon_ezugwu_mrap_4x4", "proforce_ara_mrap_4x4", "proforce_ara2_mrap_4x4", "cs_vp3_bigfoot_4x4",
                                "proforce_hulk_4x4", "streit_spartan_4x4", "dicon_vanquisher_4x4", "proforce_viper_4x4",
                                "arquus_dagger_4x4", "arquus_dagger_hd_4x4", "mowag_piranha_8x8", "vt4_mbt", "vickers_mk3_mbt",
                                "dongfeng_mengshi_csk141_4x4"};

static void testProfilesAndRest() {
    for (const char* f : kArmour) {
        VehicleProfile p = prof(f);
        bool tracked = p.category == "tracked";
        CHECK(p.tracks.enabled == tracked, "%s: tracked flag", f);
        CHECK(p.id == f, "%s: id matches the file name", f);
        CHECK(p.validationStatus.find("PROVISIONAL") == 0, "%s: data marked PROVISIONAL", f);
        CHECK(p.raw["reference"]["sources"].size() >= 2, "%s: public sources listed", f);
        CHECK(p.gradientLimitPct > 0 && p.sideSlopeLimitPct > 0, "%s: mobility limits", f);
        World w; w.terrain.load(flatMap());
        w.addVehicle(p, 0, 0, 0);
        Vehicle& v = *w.vehicles[0];
        DriverInputs hold; hold.handbrake = 1;
        Vec3 p0 = v.position();
        for (int i = 0; i < 300; ++i) w.tick({hold});
        double fz = 0; for (auto& wh : v.wheels()) fz += wh.ts.fz;
        double weight = v.body().totalMass() * kGravity;
        CHECK(std::fabs(fz / weight - 1) < 0.03, "%s: ground loads %.0f N vs weight %.0f N", f, fz, weight);
        CHECK((v.position() - p0).length() < 0.05, "%s: drift at rest %.3f m", f, (v.position() - p0).length());
        CHECK(v.body().stats.brokenBeams == 0, "%s: no damage at rest", f);
    }
}

// Full throttle on the flat to near top speed; tracked top speeds within 10 % of the published figure.
static void testTopSpeeds() {
    for (const char* f : kArmour) {
        VehicleProfile p = prof(f);
        World w; w.terrain.load(flatMap());
        w.addVehicle(p, 0, 0, 0);
        Vehicle& v = *w.vehicles[0];
        startEngine(v);
        AutoDriver d; AutoDriverPlan pl; pl.path = {{0, 0, 0}, {20000, 0, 0}}; pl.cruiseKph = 200; pl.stopAtEnd = false; pl.doProcedure = false;
        d.setPlan(pl);
        double vmax = 0;
        for (int i = 0; i < 9000; ++i) { w.tick({d.update(v, World::kControlDt)}); vmax = std::max(vmax, v.telemetry().speedKph); }
        double ref = p.raw["reference"].get("top_speed_kph", 0.0);
        CHECK(std::fabs(vmax / ref - 1) < 0.1, "%s: top speed %.1f km/h vs published %.0f", f, vmax, ref);
    }
}

// Neutral pivot: the VP1 and Vickers profiles counter-rotate their tracks in neutral, the T-72 and VT-4 profiles cannot.
static void testPivot() {
    for (const char* f : {"vp1_type89_tracked", "t72_mbt", "vickers_mk3_mbt", "vt4_mbt"}) {
        VehicleProfile p = prof(f);
        World w; w.terrain.load(flatMap("dirt"));
        w.addVehicle(p, 0, 0, 0);
        Vehicle& v = *w.vehicles[0];
        startEngine(v);
        DriverInputs in; in.ignition = true; in.gear = 0; in.autoSelector = 'N';
        double turned = 0, prev = v.telemetry().yaw;
        Vec3 p0 = v.position();
        for (int i = 0; i < 900; ++i) {
            in.steeringWheelDeg = p.steering.lockToLockDeg / 2;
            in.throttle = i > 100 ? 0.6 : 0.0;
            in.brake = i < 50 ? 1.0 : 0.0;   // automatics: brake-shift interlock out of P
            w.tick({in});
            turned += wrapAngle(v.telemetry().yaw - prev); prev = v.telemetry().yaw;
        }
        double drift = std::hypot(v.position().x - p0.x, v.position().y - p0.y);
        if (p.tracks.pivotInNeutral) {
            CHECK(rad2deg(turned) > 90, "%s: pivots left in neutral (%.0f deg)", f, rad2deg(turned));
            CHECK(drift < 1.0, "%s: pivots about its centre (drift %.2f m)", f, drift);
            CHECK(v.trackState().pivoting, "%s: pivot flagged", f);
        } else {
            CHECK(std::fabs(rad2deg(turned)) < 3, "%s: no neutral pivot (%.1f deg)", f, rad2deg(turned));
        }
    }
}

// Tracked steering on the move turns the commanded way, at a radius set by the steering input.
static void testSkidSteerOnTheMove() {
    VehicleProfile p = prof("vp1_type89_tracked");
    World w; w.terrain.load(flatMap("dirt"));
    w.addVehicle(p, 0, 0, 0);
    Vehicle& v = *w.vehicles[0];
    startEngine(v);
    AutoDriver d; AutoDriverPlan pl; pl.path = {{0, 0, 0}, {5000, 0, 0}}; pl.cruiseKph = 10; pl.stopAtEnd = false; pl.doProcedure = false;
    d.setPlan(pl);
    double yaw0 = 0, turned = 0, prev = 0;
    for (int i = 0; i < 2500; ++i) {
        DriverInputs in = d.update(v, World::kControlDt);
        if (i > 1200) in.steeringWheelDeg = -p.steering.lockToLockDeg / 4;   // half lock to the right
        w.tick({in});
        if (i == 1200) { yaw0 = prev = v.telemetry().yaw; }
        if (i > 1200) { turned += wrapAngle(v.telemetry().yaw - prev); prev = v.telemetry().yaw; }
    }
    (void)yaw0;
    CHECK(rad2deg(turned) < -45, "half right lock turns right (%.0f deg in 13 s)", rad2deg(turned));
    CHECK(v.trackState().omega[0] > v.trackState().omega[1], "outer (left) track runs faster in a right turn");
}

// Track-soil model: a tracked APC climbs a 20 % mud slope that a two-wheel-drive pickup cannot.
static void testMudClimb() {
    Json m = flatMap("mud");
    Json ramps = Json::array();
    Json r = Json::object();
    r["center"] = Json::array(); r["center"].push(Json(60.0)); r["center"].push(Json(0.0));
    r["width"] = 20.0; r["heading_deg"] = 0.0; r["grade_percent"] = 20.0; r["up_length"] = 30.0; r["top_length"] = 10.0; r["down_length"] = 30.0;
    ramps.push(r); m["ramps"] = ramps;
    double gained[2] = {0, 0};
    const char* ids[2] = {"vp1_type89_tracked", "toyota_hilux"};
    for (int k = 0; k < 2; ++k) {
        VehicleProfile p = prof(ids[k]);
        World w; w.terrain.load(m);
        w.addVehicle(p, 20, 0, 0);
        Vehicle& v = *w.vehicles[0];
        startEngine(v);
        AutoDriver d; AutoDriverPlan pl; pl.path = {{20, 0, 0}, {5000, 0, 0}}; pl.cruiseKph = 7; pl.stopAtEnd = false; pl.doProcedure = false; pl.maxGear = 1;
        if (k == 1) pl.transfer = "2H";   // the pickup kept in two-wheel drive (4L climbs it: test_fourwd)
        d.setPlan(pl);
        double zmax = 0;
        for (int i = 0; i < 4000; ++i) { w.tick({d.update(v, World::kControlDt)}); zmax = std::max(zmax, v.position().z); }
        gained[k] = zmax;
    }
    CHECK(gained[0] > 5.5, "tracked APC reaches the top of the 20 %% mud slope (%.1f m of 6 m)", gained[0]);
    CHECK(gained[1] < 4.0, "2WD pickup does not (%.1f m)", gained[1]);
}

// Rollover: the high-CG MRAP transfers far more load in the same turn than the pickup, and the
// assessment flags rollover risk / rollover.
static void testRolloverRisk() {
    double ltrMax[2] = {0, 0};
    const char* ids[2] = {"streit_typhoon_4x4", "toyota_hilux"};
    for (int k = 0; k < 2; ++k) {
        VehicleProfile p = prof(ids[k]);
        World w; w.terrain.load(flatMap());
        w.addVehicle(p, 0, 0, 0);
        Vehicle& v = *w.vehicles[0];
        startEngine(v);
        AutoDriver d; AutoDriverPlan pl; pl.path = {{0, 0, 0}, {20000, 0, 0}}; pl.cruiseKph = 45; pl.stopAtEnd = false; pl.doProcedure = false;
        d.setPlan(pl);
        for (int i = 0; i < 4000; ++i) {
            DriverInputs in = d.update(v, World::kControlDt);
            if (v.telemetry().speedKph > 43 || i > 3000) { in.steeringWheelDeg = p.steering.lockToLockDeg / 2 * 0.12; in.throttle = 0.3; in.brake = 0; }
            w.tick({in});
            if (v.telemetry().speedKph > 30) ltrMax[k] = std::max(ltrMax[k], v.loadTransferRatio());
        }
    }
    CHECK(ltrMax[0] > 1.2 * ltrMax[1], "MRAP load transfer %.2f vs pickup %.2f in the same turn", ltrMax[0], ltrMax[1]);

    Session s; std::string err;
    CHECK(s.load(D + "/lessons/offroad_protected_mrap.json", D, &err), "load MRAP lesson: %s", err.c_str());
    Vehicle& v = *s.world.vehicles[0];
    AutoDriver d; AutoDriverPlan pl; pl.path = {{0, 0, 0}, {300, 0, 0}}; pl.cruiseKph = 60; pl.stopAtEnd = false; pl.doProcedure = false;
    d.setPlan(pl);
    bool flagged = false;
    for (int i = 0; i < 6000 && !s.finished(); ++i) {
        DriverInputs in = d.update(v, World::kControlDt);
        if (v.telemetry().speedKph > 40) in.steeringWheelDeg = v.profile().steering.lockToLockDeg / 2;
        s.tick(in);
    }
    for (auto& e : s.assessor.events()) if (e.rule == "rollover") flagged = true;
    CHECK(flagged, "full lock at 40 km/h in the MRAP is scored as rollover risk / rollover");
}

static void testSlopeAndPivotRules() {
    // Parked across the 35 % side slope: beyond the 30 % limit of a protected wheeled vehicle.
    {
        Session s; s.load(D + "/lessons/offroad_otokar_cobra.json", D);
        Vehicle& v = *s.world.vehicles[0];
        v.spawn(s.world.terrain, 180, -30, 0);   // mid-way up the side_slope_35 ramp, heading east (across it)
        DriverInputs hold; hold.handbrake = 1; hold.brake = 1; hold.ignition = true;
        for (int i = 0; i < 400; ++i) s.tick(hold);
        bool flagged = false;
        for (auto& e : s.assessor.events()) if (e.rule == "slope_limits") flagged = true;
        CHECK(flagged, "side slope beyond the vehicle limit is scored (max side slope %.0f %%)",
              s.assessor.metrics()["slope_limits_max_side_slope_pct"].num());
    }
    // Pivot turn on the concrete hardstand is penalised; the pivot exercise on the dirt pad completes.
    for (int pad = 0; pad < 2; ++pad) {
        Session s; s.load(D + "/lessons/offroad_tracked_apc.json", D);
        Vehicle& v = *s.world.vehicles[0];
        if (pad) { v.spawn(s.world.terrain, 270, -30, 0); startEngine(v); }
        DriverInputs in; in.ignition = true; in.gear = 0; in.seatbelt = true;
        for (int i = 0; i < 1500 && !s.finished(); ++i) {
            in.steeringWheelDeg = v.profile().steering.lockToLockDeg / 2;
            in.throttle = i > 100 ? 0.7 : 0.0;
            s.tick(in);
        }
        bool penalised = false, completed = false;
        for (auto& e : s.assessor.events()) if (e.rule == "pivot_turn") { if (e.penalty > 0) penalised = true; else completed = true; }
        if (!pad) CHECK(penalised && !completed, "pivot turn on concrete penalised");
        else CHECK(completed && !penalised, "pivot turn on the dirt pad completes the exercise");
    }
}

static void testTrackedDeterminism() {
    std::uint64_t h[2];
    for (int k = 0; k < 2; ++k) {
        Session s; s.load(D + "/lessons/offroad_tracked_apc.json", D);
        auto legs = AutoDriverPlan::fromLessonJson(Json::loadFile(D + "/lessons/offroad_tracked_apc.json")["autodriver"]);
        AutoDriver d; d.setPlan(legs[0]);
        for (int i = 0; i < 3000; ++i) s.tick(d.update(*s.world.vehicles[0], World::kControlDt));
        h[k] = s.stateHash();
    }
    CHECK(h[0] == h[1], "tracked vehicle runs are deterministic");
}

static void testRunFlat() {
    World w; w.terrain.load(flatMap());
    w.addVehicle(prof("streit_typhoon_4x4"), 0, 0, 0);
    w.addVehicle(prof("toyota_hilux"), 0, 20, 0);
    double r0 = w.vehicles[0]->wheels()[0].tyre.radius, h0 = w.vehicles[1]->wheels()[0].tyre.radius;
    w.vehicles[0]->puncture(0); w.vehicles[1]->puncture(0);
    double r1 = w.vehicles[0]->wheels()[0].tyre.radius, h1 = w.vehicles[1]->wheels()[0].tyre.radius;
    CHECK(r1 / r0 > 0.95 && h1 / h0 < 0.92, "run-flat tyre keeps its shape when punctured (%.3f vs %.3f)", r1 / r0, h1 / h0);
}

static void testOffroadLessons() {
    for (const char* l : {"offroad_protected_mrap", "offroad_otokar_cobra", "offroad_btr_3u", "offroad_tracked_apc", "offroad_mbt"}) {
        Session s; std::string err;
        bool ok = s.load(D + "/lessons/" + l + ".json", D, &err);
        CHECK(ok, "load %s: %s", l, err.c_str());
        if (!ok) continue;
        auto legs = AutoDriverPlan::fromLessonJson(Json::loadFile(D + "/lessons/" + l + ".json")["autodriver"]);
        AutoDriver d; d.setPlan(legs[0]);
        while (!s.finished()) s.tick(d.update(*s.world.vehicles[0], World::kControlDt));
        CHECK(s.assessor.finishReason() == "completed", "%s completed by the reference driver: %s", l, s.assessor.finishReason().c_str());
        CHECK(s.assessor.passed(), "%s passed (score %.1f)", l, s.assessor.score());
    }
}

int main() {
    std::vector<std::pair<const char*, std::function<void()>>> tests = {
        {"profiles load and stand still", testProfilesAndRest}, {"published top speeds", testTopSpeeds},
        {"neutral pivot", testPivot}, {"skid steer on the move", testSkidSteerOnTheMove},
        {"tracks climb mud a 2WD pickup cannot", testMudClimb}, {"rollover risk", testRolloverRisk},
        {"slope and pivot rules", testSlopeAndPivotRules}, {"tracked determinism", testTrackedDeterminism},
        {"run-flat tyres", testRunFlat}, {"off-road lessons", testOffroadLessons},
    };
    for (auto& [name, fn] : tests) {
        int before = g_fail;
        fn();
        std::printf("%-40s %s\n", name, g_fail == before ? "ok" : "FAILED");
    }
    std::printf("\n%d checks passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
