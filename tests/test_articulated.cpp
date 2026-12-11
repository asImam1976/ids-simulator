// IDS Engine - tests for articulated vehicles (tractor + semi-trailer): fifth-wheel/kingpin
// coupling, static axle loads, coupling capture and faults (high hitch, dropped trailer),
// jack-knife detection, the four heavy-vehicle lessons with the reference driver, deterministic
// replay, the driver-station protocol and AI articulated trucks.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>
#include "ids/autodriver.h"
#include "ids/replay_player.h"
#include "ids/session.h"
#include "ids/station_net.h"
#include "ids/traffic.h"

using namespace ids;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, ...) do { if (cond) { ++g_pass; } else { ++g_fail; std::printf("  FAIL %s:%d: %s  ", __FILE__, __LINE__, #cond); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static const std::string D = IDS_DATA_DIR;
static const std::string kTractor = D + "/vehicles/tata_lps4018_tractor.json";
static const std::string kTrailer = D + "/vehicles/semitrailer_flatbed_12m_triaxle.json";

static bool hasEvent(const Assessor& a, const std::string& rule, const std::string& text = "") {
    for (auto& e : a.events()) if (e.rule == rule && (text.empty() || e.message.find(text) != std::string::npos)) return true;
    return false;
}

static void flatWorld(World& w) { Json m = Json::object(); m["extent"] = 2000.0; w.terrain.load(m); }

static void startEngine(Vehicle& v) {
    auto& st = v.powertrain().state(); st.running = true; st.ignition = true; st.engineOmega = 650 * 2 * kPi / 60;
}

// ---------------------------------------------------------------- profiles and static loads

static void testProfilesAndLoads() {
    VehicleProfile tp = VehicleProfile::loadFile(kTractor), sp = VehicleProfile::loadFile(kTrailer);
    CHECK(tp.coupling.fifthWheel && !tp.towed(), "tractor has a fifth wheel");
    CHECK(sp.coupling.kingpin && sp.towed(), "semi-trailer has a kingpin and is towed");
    for (double payload : {0.0, 27000.0}) {
        World w; flatWorld(w);
        w.addVehicle(tp, 0, 0, 0);
        Vehicle& v = *w.vehicles[0];
        v.attachTrailer(sp, w.terrain, true, 0, 0, 0);
        CHECK(v.trailer() && v.hitch().coupled && v.hitch().linesConnected, "attached coupled trailer (payload %.0f)", payload);
        v.trailer()->setPayload(payload);
        DriverInputs hold; hold.handbrake = 1; hold.brake = 1;
        for (int i = 0; i < 1000; ++i) w.tick({hold});
        double fz = 0, fzt = 0;
        for (int k = 0; k < 200; ++k) {
            w.tick({hold});
            for (auto& wh : v.wheels()) fz += wh.ts.fz / 200;
            for (auto& wh : v.trailer()->wheels()) fzt += wh.ts.fz / 200;
        }
        double W = (v.body().totalMass() + v.trailer()->body().totalMass()) * kGravity;
        CHECK(std::fabs(fz + fzt - W) / W < 0.01, "tyre loads carry the combination's weight (%.0f vs %.0f N)", fz + fzt, W);
        CHECK(v.hitch().forceVert > 0.15 * v.trailer()->body().totalMass() * kGravity, "the fifth wheel carries part of the trailer (%.0f N)", v.hitch().forceVert);
        CHECK(std::fabs(v.hitch().kingpinLong) < 0.03 && std::fabs(v.hitch().kingpinLat) < 0.03, "kingpin stays in the jaws (%.3f, %.3f)", v.hitch().kingpinLong, v.hitch().kingpinLat);
        CHECK(v.trailer()->body().stats.plasticDeformation < 1e-3 && v.trailer()->body().stats.brokenBeams == 0, "trailer frame holds its shape (plastic %.4f)", v.trailer()->body().stats.plasticDeformation);
    }
}

// ---------------------------------------------------------------- articulation while turning

static void testTurningAndJackknife() {
    World w; flatWorld(w);
    VehicleProfile tp = VehicleProfile::loadFile(kTractor), sp = VehicleProfile::loadFile(kTrailer);
    w.addVehicle(tp, 0, 0, 0);
    Vehicle& v = *w.vehicles[0];
    v.attachTrailer(sp, w.terrain, true, 0, 0, 0);
    startEngine(v);
    AutoDriver d; AutoDriverPlan p; p.path = {{0, 0, 0}, {5000, 0, 0}}; p.cruiseKph = 12; p.stopAtEnd = false; p.doProcedure = false; d.setPlan(p);
    double sumA = 0; int n = 0;
    for (int i = 0; i < 6000; ++i) {
        DriverInputs in = d.update(v, World::kControlDt);
        if (i > 1500) in.steeringWheelDeg = tp.steering.lockToLockDeg * 0.25;
        w.tick({in});
        if (i > 5000) { sumA += rad2deg(v.hitch().articulation); ++n; }
    }
    double art = sumA / n;
    CHECK(art > 20 && art < 85, "steady turn to the left: tractor turned left of the trailer (%.1f deg)", art);
    CHECK(v.hitch().coupled && v.body().stats.brokenBeams == 0 && v.trailer()->body().stats.brokenBeams == 0, "combination intact after the turn");

    // Reversing on full lock folds the combination: jack-knife event before the mechanical stop.
    World w2; flatWorld(w2);
    w2.addVehicle(tp, 0, 0, 0);
    Vehicle& r = *w2.vehicles[0];
    r.attachTrailer(sp, w2.terrain, true, 0, 0, 0);
    startEngine(r);
    bool jack = false; double maxA = 0;
    AutoDriver rd; AutoDriverPlan rp; rp.path = {{0, 0, 0}, {-500, 0, 0}}; rp.cruiseKph = 5; rp.reverse = true; rp.stopAtEnd = false; rp.doProcedure = false; rd.setPlan(rp);
    for (int i = 0; i < 8000 && !jack; ++i) {
        DriverInputs in = rd.update(r, World::kControlDt);
        if (i > 300) in.steeringWheelDeg = tp.steering.lockToLockDeg * 0.5;
        w2.tick({in});
        maxA = std::max(maxA, std::fabs(rad2deg(r.hitch().articulation)));
        for (auto& e : w2.drainEvents()) if (e.type == "jackknife") jack = true;
    }
    CHECK(jack, "reversing on full lock is reported as a jack-knife (max %.1f deg)", maxA);
    CHECK(maxA <= sp.coupling.maxArticulationDeg + 6, "the mechanical stop holds the articulation (%.1f deg)", maxA);
}

// ---------------------------------------------------------------- coupling capture and faults

static void testCoupling() {
    VehicleProfile tp = VehicleProfile::loadFile(kTractor), sp = VehicleProfile::loadFile(kTrailer);
    struct Case { double kpH, lat; bool couple, high; const char* what; };
    const Case cases[] = {
        {tp.coupling.fifthWheelHeight - 0.08, 0.0, true, false, "trailer slightly low: plate rides under and the jaws lock"},
        {tp.coupling.fifthWheelHeight - 0.05, 0.1, true, false, "10 cm lateral offset is guided into the jaws"},
        {tp.coupling.fifthWheelHeight + 0.15, 0.0, false, true, "trailer too high: high hitch, kingpin passes over the jaws"},
    };
    for (const auto& c : cases) {
        World w; flatWorld(w);
        w.addVehicle(tp, 0, 0, 0);
        Vehicle& v = *w.vehicles[0];
        double kx = tp.coupling.fifthWheelX - 8.0;
        v.attachTrailer(sp, w.terrain, false, kx - sp.coupling.kingpinX, c.lat, 0, c.kpH);
        CHECK(!v.hitch().coupled && v.hitch().legs > 0.99, "trailer starts uncoupled on its legs");
        startEngine(v);
        AutoDriver d; AutoDriverPlan p; p.path = {{0, 0, 0}, {-30, 0, 0}}; p.cruiseKph = 3; p.reverse = true; p.stopAtEnd = false; p.doProcedure = false; d.setPlan(p);
        bool coupledEv = false, highEv = false;
        for (int i = 0; i < 2500 && !coupledEv; ++i) {
            DriverInputs in = d.update(v, World::kControlDt);
            w.tick({in});
            for (auto& e : w.drainEvents()) { coupledEv = coupledEv || e.type == "coupled"; highEv = highEv || e.type == "high_hitch"; }
            if (highEv && v.position().x < kx - 2) break;
        }
        CHECK(coupledEv == c.couple && v.hitch().coupled == c.couple, "%s (coupled %d)", c.what, v.hitch().coupled);
        CHECK(highEv == c.high, "%s (high hitch event %d)", c.what, highEv);
    }

    // Releasing with the legs up drops the trailer front.
    World w; flatWorld(w);
    w.addVehicle(tp, 0, 0, 0);
    Vehicle& v = *w.vehicles[0];
    v.attachTrailer(sp, w.terrain, true, 0, 0, 0);
    DriverInputs hold; hold.handbrake = 1; hold.brake = 1;
    for (int i = 0; i < 300; ++i) w.tick({hold});
    std::string why;
    CHECK(!v.trailerCommand("bogus", &why) && !why.empty(), "unknown trailer command refused");
    CHECK(v.trailerCommand("release", &why), "release handle (%s)", why.c_str());
    startEngine(v);
    AutoDriver d; AutoDriverPlan p; p.path = {{0, 0, 0}, {40, 0, 0}}; p.cruiseKph = 4; p.stopAtEnd = false; p.doProcedure = false; d.setPlan(p);
    bool uncoupled = false, dropped = false;
    for (int i = 0; i < 1500; ++i) {
        w.tick({d.update(v, World::kControlDt)});
        for (auto& e : w.drainEvents()) { uncoupled = uncoupled || e.type == "uncoupled"; dropped = dropped || e.type == "trailer_dropped"; }
    }
    CHECK(uncoupled && !v.hitch().coupled, "tractor drives out from under the trailer");
    CHECK(dropped && v.hitch().dropped, "with the legs up the trailer front drops to the ground");
}

// ---------------------------------------------------------------- lessons with the reference driver

struct LessonRun { bool loaded = false; std::string finish; double score = 0; bool passed = false; Json recording; std::string hash; };

static LessonRun runLesson(const std::string& id, Session& s) {
    LessonRun r;
    std::string err;
    r.loaded = s.load(D + "/lessons/" + id + ".json", D, &err);
    if (!r.loaded) { std::printf("  load %s: %s\n", id.c_str(), err.c_str()); return r; }
    auto legs = AutoDriverPlan::fromLessonJson(Json::loadFile(s.lessonPath)["autodriver"]);
    AutoDriver d; std::size_t leg = 0; d.setPlan(legs[0]);
    for (int k = 0; k < 60000 && !s.finished(); ++k) {
        for (auto& c : d.takeCommands()) s.command(c);
        DriverInputs in = d.update(*s.world.vehicles[0], World::kControlDt);
        if (d.done() && leg + 1 < legs.size()) d.setPlan(legs[++leg]);
        s.tick(in);
    }
    r.finish = s.assessor.finishReason(); r.score = s.assessor.score(); r.passed = s.assessor.passed();
    r.recording = s.recording(); r.hash = s.stateHash();
    return r;
}

static void testLessons() {
    const char* ids[] = {"hgv_couple_trailer", "hgv_uncouple_trailer", "hgv_tight_turns", "hgv_reverse_bay"};
    for (const char* id : ids) {
        Session s;
        LessonRun r = runLesson(id, s);
        CHECK(r.loaded, "%s loads", id);
        CHECK(s.finished() && r.passed && r.score >= 90, "%s: reference driver passes (%s, score %.1f)", id, r.finish.c_str(), r.score);
        CHECK(!hasEvent(s.assessor, "articulation", "jack-knife"), "%s: no jack-knife", id);
        if (std::string(id) == "hgv_couple_trailer") {
            CHECK(hasEvent(s.assessor, "coupling_procedure", "jaws locked"), "coupling logged");
            CHECK(s.world.vehicles[0]->hitch().coupled && s.world.vehicles[0]->hitch().legs < 0.05, "finished coupled with the legs up");
        }
        if (std::string(id) == "hgv_uncouple_trailer") CHECK(!s.world.vehicles[0]->hitch().coupled && s.world.vehicles[0]->hitch().legs > 0.95, "finished uncoupled, trailer on its legs");
        if (std::string(id) == "hgv_reverse_bay") {
            double m = s.assessor.metrics()["articulation_max_deg"].num();
            CHECK(m > 5 && m < 55, "reversing used the trailer's articulation (max %.1f deg)", m);
        }
        // Replay re-simulates the combination (inputs and trailer commands) bit for bit.
        if (std::string(id) == "hgv_couple_trailer" || std::string(id) == "hgv_uncouple_trailer") {
            ReplayPlayer p; std::string err;
            CHECK(p.load(r.recording, D, &err), "%s replay loads (%s)", id, err.c_str());
            while (!p.done()) p.step(4000);
            CHECK(p.hashMatches(), "%s replay reproduces the final state hash", id);
            CHECK(std::fabs(p.report()["score"].num() - r.score) < 1e-9, "%s replay score matches", id);
        }
    }

    // Faults are scored: drive off with the trailer brake on and the legs down.
    Session s;
    CHECK(s.load(D + "/lessons/hgv_tight_turns.json", D), "tight turns loads");
    CHECK(s.command("trailer legs down")["ok"].boolean(), "legs down command");
    s.command("trailer brake on");
    auto legs = AutoDriverPlan::fromLessonJson(Json::loadFile(s.lessonPath)["autodriver"]);
    AutoDriver d; d.setPlan(legs[0]);
    for (int k = 0; k < 3000; ++k) s.tick(d.update(*s.world.vehicles[0], World::kControlDt));
    CHECK(hasEvent(s.assessor, "trailer_checks"), "driving with the legs down / trailer brake on is scored");
    Json info = s.command("info");
    CHECK(info.has("trailer") && info["trailer"]["coupled"].boolean(), "info reports the trailer");
}

// ---------------------------------------------------------------- driver-station protocol

static void testStation() {
    const int base = 19410;
    Session host;
    CHECK(host.load(D + "/lessons/hgv_couple_trailer.json", D), "host loads the coupling lesson");
    CHECK(host.enableInstructorPort(base), "host port %d", base);
    Session mirror;
    CHECK(mirror.load(D + "/lessons/hgv_couple_trailer.json", D), "station loads the lesson");
    StationClient st;
    CHECK(st.connect("127.0.0.1", base), "station socket");
    bool stop = false;
    std::thread serve([&] { while (!stop) { host.pollNetwork(); std::this_thread::sleep_for(std::chrono::milliseconds(2)); } });
    Json j = st.request("join", 2.0);
    stop = true; serve.join();
    CHECK(j["ok"].boolean(), "station joins");
    auto legs = AutoDriverPlan::fromLessonJson(Json::loadFile(host.lessonPath)["autodriver"]);
    AutoDriver d; d.setPlan(legs[0]);
    for (int k = 0; k < 4000 && !host.world.vehicles[0]->hitch().coupled; ++k) {
        host.pollNetwork();
        host.tick(d.update(*host.world.vehicles[0], World::kControlDt));
        host.pollNetwork();
        if (k % 10 == 0) { std::this_thread::sleep_for(std::chrono::microseconds(200)); st.poll(mirror); }
    }
    for (int k = 0; k < 30; ++k) { host.pollNetwork(); host.tick(d.update(*host.world.vehicles[0], World::kControlDt)); host.pollNetwork(); }
    for (int t = 0; t < 30; ++t) { std::this_thread::sleep_for(std::chrono::milliseconds(2)); st.poll(mirror); }
    const Vehicle& hv = *host.world.vehicles[0];
    const Vehicle& mv = *mirror.world.vehicles[0];
    CHECK(hv.hitch().coupled && mv.trailer() && mv.hitch().coupled, "mirror shows the coupled state");
    double e = std::hypot(hv.trailer()->position().x - mv.trailer()->position().x, hv.trailer()->position().y - mv.trailer()->position().y);
    CHECK(e < 0.3, "mirrored trailer follows the host (%.3f m)", e);
    CHECK(std::fabs(hv.hitch().legs - mv.hitch().legs) < 0.02, "landing legs mirrored");
}

// ---------------------------------------------------------------- AI articulated trucks

static void testTrafficArtic() {
    TrafficVehicle c; TrafficSystem::setKind(c, 4);
    CHECK(c.length > 15 && c.width > 2.4, "kind 4 is an articulated truck (%.1f m)", c.length);
    c.pos = {0, 0, 0}; c.yaw = 0; c.trailerYaw = 0;
    auto b = TrafficSystem::articBodies(c);
    CHECK(b.tractor.x > b.trailer.x && std::fabs(b.tractor.y) < 1e-9 && std::fabs(b.trailer.y) < 1e-9, "straight: trailer behind the tractor");
    double front = b.tractor.x + b.tractorLength / 2, rear = b.trailer.x - b.trailerLength / 2;
    CHECK(std::fabs(front - rear - c.length) < 1.0, "bodies span the combination length (%.2f vs %.2f)", front - rear, c.length);
    c.trailerYaw = deg2rad(30);
    auto b2 = TrafficSystem::articBodies(c);
    CHECK(b2.trailer.y < -0.5, "trailer swings with its own heading (%.2f)", b2.trailer.y);
}

int main() {
    std::printf("IDS articulated vehicle tests\n");
    testProfilesAndLoads();
    testTurningAndJackknife();
    testCoupling();
    testLessons();
    testStation();
    testTrafficArtic();
    std::printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
