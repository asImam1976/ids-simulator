// IDS Engine - tests for the v0.1.1 vehicle faults (docs/FAULTS.md) and recovery training
// (docs/RECOVERY.md): tyre blowout, engine failure with servo and steering loss, stuck throttle,
// limp mode, progressive brake fade, fault-response scoring, rope and bar towing with the
// steersman, winch self-recovery (stall, snatch block, anchor failure) and exact replay.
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
static const bool kTrace = std::getenv("RECOVERY_TRACE") != nullptr;

static int countEvents(const Assessor& a, const std::string& rule, const std::string& text = "") {
    int n = 0;
    for (auto& e : a.events()) if (e.rule == rule && (text.empty() || e.message.find(text) != std::string::npos)) ++n;
    return n;
}

static void dumpEvents(const Assessor& a) {
    for (auto& e : a.events()) std::printf("    %.1f %s: %s (-%.0f%s)\n", e.time, e.rule.c_str(), e.message.c_str(), e.penalty, e.critical ? " CRIT" : "");
}

static std::string writeTemp(const std::string& name, const Json& j) {
    std::filesystem::path p = std::filesystem::temp_directory_path() / ("ids_recovery_" + name + ".json");
    j.saveFile(p.string());
    return p.string();
}

// Manual-gearbox helper: changes gear with the clutch down, then lets the clutch up over 0.8 s.
struct Manual {
    int requested = 0;
    double clutch = 1;
    DriverInputs drive(const Vehicle& v, int gear, double throttle, double brake) {
        DriverInputs in; in.ignition = true; in.seatbelt = true;
        int cur = v.powertrain().state().gear;
        if (cur != gear) {
            clutch = 1;
            // a new request only registers when it differs from the last one
            requested = requested == gear ? 0 : gear;
        } else {
            // let the clutch up, but dip it again if the engine is about to stall pulling away
            const auto& ps = v.powertrain().state();
            // (pulling away: hold the bite point until the engine has some revs; the same on every compiler)
            const double idle = v.profile().engine.idleRpm;
            if (ps.running && v.telemetry().speed < 3 && ps.engineRpm < idle * 1.05) clutch = std::min(1.0, clutch + World::kControlDt / 0.3);
            else if (!ps.running || v.telemetry().speed >= 3 || ps.engineRpm > idle * 1.3) clutch = std::max(0.0, clutch - World::kControlDt / 0.8);
        }
        in.gear = requested; in.clutch = clutch;
        in.throttle = cur == gear ? throttle : 0; in.brake = brake;
        return in;
    }
    // Hold a speed in a gear chosen from the speed.
    DriverInputs cruise(const Vehicle& v, double kph) {
        double sp = v.telemetry().speedKph;
        static const double up[] = {0, 12, 24, 40, 1e9};
        int g = std::max(1, std::min(4, v.powertrain().state().gear));
        if (sp > up[g]) ++g;
        else if (g > 1 && sp < up[g - 1] - 4) --g;
        double e = kph - sp;
        return drive(v, g, e > 0 ? clamp(0.25 + e * 0.08, 0.0, 1.0) : 0.0, e < -2 ? clamp(-e * 0.05, 0.0, 0.6) : 0.0);
    }
};

static Json xy(double x, double y) { Json p = Json::array(); p.push(x); p.push(y); return p; }

// Copy of a lesson's anchors with one anchor's rated pull changed.
static Json anchorsWithRating(const Json& anchors, std::size_t idx, double kg) {
    Json out = Json::array();
    for (std::size_t i = 0; i < anchors.size(); ++i) { Json a = anchors[i]; if (i == idx) a["rated_kg"] = kg; out.push(a); }
    return out;
}

static double lateralOf(const Vehicle& v) { return v.position().y; }

// ------------------------------------------------------------------ faults

static void testBlowout() {
    std::printf("tyre blowout\n");
    double latBlow = 0, latRef = 0, spBlow = 0, spRef = 0;
    for (int run = 0; run < 2; ++run) {
        Session s;
        std::string err;
        CHECK(s.load(D + "/lessons/intermediate_tyre_blowout.json", D, &err), "load: %s", err.c_str());
        s.lesson.scripted.clear();   // inject by command instead of the marker
        s.reset();
        Vehicle& v = *s.world.vehicles[0];
        // up to 60 km/h in 3rd/4th
        Manual m;
        for (int i = 0; i < 2500; ++i) s.tick(m.cruise(v, 60));
        double y0 = lateralOf(v);
        if (run == 1) {
            Json r = s.command("fault blowout 1");
            CHECK(r["ok"].boolean(), "blowout command");
            CHECK(v.wheels()[1].blownOut && v.wheels()[1].punctured, "wheel 1 blown out");
        }
        // hands steady on the wheel, feet off the pedals, still in gear
        double v0 = v.telemetry().speedKph;
        int g = v.powertrain().state().gear;
        for (int i = 0; i < 150; ++i) s.tick(m.drive(v, g, 0, 0));
        double lat = lateralOf(v) - y0, dv = v0 - v.telemetry().speedKph;
        (run ? latBlow : latRef) = lat; (run ? spBlow : spRef) = dv;
    }
    if (kTrace) std::printf("  lateral drift ref %.2f m, blowout %.2f m; speed lost ref %.1f, blowout %.1f km/h\n", latRef, latBlow, spRef, spBlow);
    CHECK(latBlow < latRef - 0.3, "front right blowout pulls right (y %.2f vs %.2f)", latBlow, latRef);
    CHECK(spBlow > spRef + 1.0, "blown tyre drags (%.1f vs %.1f km/h lost in 1.5 s)", spBlow, spRef);

    Session s; s.load(D + "/lessons/intermediate_tyre_blowout.json", D);
    CHECK(!s.command("fault blowout 9")["ok"].boolean(), "no such wheel refused");
    s.command("fault blowout 0");
    CHECK(s.command("info")["faults"]["blown_out"].size() == 1, "info lists the blown tyre");
    s.command("clear_faults");
    CHECK(!s.world.vehicles[0]->wheels()[0].blownOut && !s.world.vehicles[0]->wheels()[0].punctured, "clear_faults refits the wheel");
}

static void testEngineFailure() {
    std::printf("engine failure, servo and steering\n");
    Session s; std::string err;
    CHECK(s.load(D + "/lessons/intermediate_engine_failure.json", D, &err), "load: %s", err.c_str());
    s.lesson.scripted.clear(); s.reset();
    Vehicle& v = *s.world.vehicles[0];
    CHECK(v.powertrain().state().running, "engine running at start");
    s.command("fault engine_failure");
    DriverInputs in; in.ignition = true; in.handbrake = 1;
    s.tick(in);
    CHECK(!v.powertrain().state().running, "engine stops");
    in.starter = true;
    for (int i = 0; i < 300; ++i) s.tick(in);
    CHECK(!v.powertrain().state().running, "engine cranks but does not restart");
    CHECK(v.powertrain().state().engineRpm > 50, "starter turns the engine (%.0f rpm)", v.powertrain().state().engineRpm);
    // servo: three assisted applications, then about 30 % braking
    in.starter = false;
    for (int k = 0; k < 4; ++k) {
        in.brake = 1; for (int i = 0; i < 30; ++i) s.tick(in);
        in.brake = 0; for (int i = 0; i < 30; ++i) s.tick(in);
    }
    CHECK(v.servoReserve() < 0.05, "servo vacuum used up (%.2f)", v.servoReserve());
    s.command("clear_faults");
    in.starter = true;
    for (int i = 0; i < 300 && !v.powertrain().state().running; ++i) s.tick(in);
    CHECK(v.powertrain().state().running, "restarts after clear_faults");

    // stopping from 40 km/h: failed engine and empty servo vs healthy
    double dist[2] = {0, 0};
    for (int run = 0; run < 2; ++run) {
        Session q; q.load(D + "/lessons/intermediate_engine_failure.json", D); q.lesson.scripted.clear(); q.reset();
        Vehicle& u = *q.world.vehicles[0];
        Manual m;
        for (int i = 0; i < 3000 && u.telemetry().speedKph < 40; ++i) q.tick(m.cruise(u, 45));
        if (run == 1) {
            q.command("fault engine_failure");
            DriverInputs p; p.ignition = true; p.gear = 0; p.clutch = 1;
            for (int k = 0; k < 3; ++k) { p.brake = 0.5; for (int i = 0; i < 8; ++i) q.tick(p); p.brake = 0; for (int i = 0; i < 8; ++i) q.tick(p); }
        }
        DriverInputs b; b.ignition = true; b.gear = 0; b.clutch = 1; b.brake = 0.6;
        double x0 = u.position().x;
        for (int i = 0; i < 4000 && u.telemetry().speed > 0.2; ++i) q.tick(b);
        dist[run] = u.position().x - x0;
    }
    if (kTrace) std::printf("  stopping distance healthy %.1f m, failed servo %.1f m\n", dist[0], dist[1]);
    CHECK(dist[1] > dist[0] * 1.8, "no servo: much longer stop (%.1f vs %.1f m)", dist[1], dist[0]);
}

static void testThrottleAndPower() {
    std::printf("stuck throttle, limp mode, progressive fade\n");
    Session s; s.load(D + "/lessons/intermediate_stuck_throttle.json", D); s.lesson.scripted.clear(); s.reset();
    Vehicle& v = *s.world.vehicles[0];
    Manual m;
    // pull away normally to about 10 km/h in first, then the pedal sticks and the driver lifts off
    for (int i = 0; i < 1000 && v.telemetry().speedKph < 10; ++i) s.tick(m.drive(v, 1, 1.0, 0));
    double v0 = v.telemetry().speedKph;
    CHECK(s.command("fault stuck_throttle 0.5")["ok"].boolean(), "stuck throttle command");
    for (int i = 0; i < 300; ++i) s.tick(m.drive(v, 1, 0, 0));
    if (kTrace) std::printf("  stuck: gear %d rpm %.0f running %d speed %.1f\n", v.powertrain().state().gear, v.powertrain().state().engineRpm, v.powertrain().state().running, v.telemetry().speedKph);
    DriverInputs in; in.ignition = true; in.gear = 1;
    CHECK(v0 > 8 && v.telemetry().speedKph > v0 + 5, "vehicle speeds up with the pedal released (%.1f -> %.1f km/h, gear %d, %.0f rpm, running %d)", v0, v.telemetry().speedKph,
          v.powertrain().state().gear, v.powertrain().state().engineRpm, static_cast<int>(v.powertrain().state().running));
    in.ignition = false; in.clutch = 1; in.brake = 0.6;
    for (int i = 0; i < 600; ++i) s.tick(in);
    CHECK(!v.powertrain().state().running && v.telemetry().speed < 0.3, "ignition off and brakes stop it");

    double sp[2] = {0, 0};
    for (int run = 0; run < 2; ++run) {
        Session q; q.load(D + "/lessons/intermediate_stuck_throttle.json", D); q.lesson.scripted.clear(); q.reset();
        if (run) CHECK(q.command("fault power_loss 0.3")["ok"].boolean(), "power loss command");
        Manual m;
        for (int i = 0; i < 300; ++i) q.tick(m.drive(*q.world.vehicles[0], 1, 1.0, 0));
        sp[run] = q.world.vehicles[0]->telemetry().speedKph;
    }
    CHECK(sp[1] < sp[0] * 0.8, "limp mode accelerates less (%.1f vs %.1f km/h)", sp[1], sp[0]);

    Session f; f.load(D + "/lessons/intermediate_stuck_throttle.json", D);
    f.command("fault brake_fade 0.2 4");
    DriverInputs h; h.ignition = true; h.handbrake = 1;
    for (int i = 0; i < 200; ++i) f.tick(h);
    double mid = f.world.vehicles[0]->faults().brakeFade;
    for (int i = 0; i < 300; ++i) f.tick(h);
    double end = f.world.vehicles[0]->faults().brakeFade;
    CHECK(std::fabs(mid - 0.6) < 0.03 && std::fabs(end - 0.2) < 1e-6, "fade ramps over 4 s (%.2f at 2 s, %.2f at 5 s)", mid, end);
    f.command("fault brake_failure");
    CHECK(f.command("info")["faults"].getBool("brake_failure", false), "brake failure in info");
}

static void testFaultResponse() {
    std::printf("fault response scoring\n");
    // scripted blowout, reference driver stops gently with hazards; trainee applies the handbrake
    Session s; std::string err;
    CHECK(s.load(D + "/lessons/intermediate_tyre_blowout.json", D, &err), "load: %s", err.c_str());
    AutoDriver ad; ad.setPlan(AutoDriverPlan::fromLessonJson(Json::loadFile(D + "/lessons/intermediate_tyre_blowout.json")["autodriver"])[0]);
    for (int i = 0; i < 30000 && !s.finished(); ++i) {
        DriverInputs in = ad.update(*s.world.vehicles[0], World::kControlDt);
        if (s.world.vehicles[0]->telemetry().speed < 0.05 && s.world.time() > 20) { in.handbrake = 1; in.hazard = true; }
        s.tick(in);
    }
    if (kTrace) dumpEvents(s.assessor);
    CHECK(s.finished() && s.assessor.finishReason() == "completed", "lesson completes when the fault is handled (%s)", s.assessor.finishReason().c_str());
    CHECK(countEvents(s.assessor, "fault_response", "stopped safely") == 1, "safe stop recorded");
    CHECK(countEvents(s.assessor, "fault_response", "too hard") == 0, "gentle braking not penalised");

    // the reference driver passes the blowout and engine-failure lessons (it stops with hazards and handbrake)
    for (const char* l : {"intermediate_tyre_blowout", "intermediate_engine_failure"}) {
        Session r; r.load(D + "/lessons/" + l + ".json", D);
        AutoDriver rd; rd.setPlan(AutoDriverPlan::fromLessonJson(Json::loadFile(D + "/lessons/" + l + ".json")["autodriver"])[0]);
        for (int i = 0; i < 30000 && !r.finished(); ++i) r.tick(rd.update(*r.world.vehicles[0], World::kControlDt));
        CHECK(r.finished() && r.assessor.passed(), "reference driver passes %s (%.0f, %s)", l, r.assessor.score(), r.assessor.finishReason().c_str());
    }

    // "event": "any" scores an instructor-injected fault; ignition must go off
    Json L = Json::loadFile(D + "/lessons/intermediate_stuck_throttle.json");
    Json rules = Json::array();
    Json fr = Json::object(); fr["type"] = "fault_response"; fr["name"] = "fault_response"; fr["event"] = "any";
    fr["max_s"] = 20.0; fr["penalty"] = 30.0; fr["ignition_off"] = true; fr["handbrake"] = true; fr["max_decel_g"] = 0.3; fr["penalty_harsh"] = 7.0;
    rules.push(fr); L["rules"] = rules; L["events"] = Json::array();
    Session q; CHECK(q.load(writeTemp("any_fault", L), D, &err), "load: %s", err.c_str());
    Vehicle& v = *q.world.vehicles[0];
    Manual m;
    for (int i = 0; i < 1200; ++i) q.tick(m.cruise(v, 30));
    q.command("fault stuck_throttle 0.4");
    DriverInputs in; in.ignition = true; in.clutch = 1; in.gear = 2; in.brake = 1;   // stamps on the brake
    for (int i = 0; i < 400; ++i) q.tick(in);
    in.hazard = true; in.handbrake = 1;
    for (int i = 0; i < 300; ++i) q.tick(in);
    CHECK(countEvents(q.assessor, "fault_response", "stopped safely") == 0, "not complete with the ignition on");
    in.ignition = false;
    for (int i = 0; i < 100; ++i) q.tick(in);
    if (kTrace) dumpEvents(q.assessor);
    CHECK(countEvents(q.assessor, "fault_response", "stopped safely") == 1, "instructor fault handled");
    CHECK(countEvents(q.assessor, "fault_response", "too hard") == 1, "harsh braking after the fault penalised");
}

// ------------------------------------------------------------------ towing

// Drive the towing course: reverse up to the casualty, attach, tow to the bay, detach.
static Session* towRun(const std::string& lesson, double cruiseKph, bool gentle, bool* replayOk = nullptr) {
    auto* s = new Session; std::string err;
    CHECK(s->load(D + "/lessons/" + lesson + ".json", D, &err), "load: %s", err.c_str());
    Recovery& R = s->world.recovery;
    CHECK(R.enabled() && R.casualty(), "casualty set up");
    Vehicle& v = *s->world.vehicles[0];
    double length = s->lesson.recovery["tow"].get("length_m", 4.5);
    bool bar = s->lesson.recovery["tow"].get("type", "rope") == std::string("bar");
    Json first = s->command("tow attach");
    double gap = R.status(s->world)["casualty"].get("gap_m", 99.0);
    if (gap > length) CHECK(!first["ok"].boolean(), "attach refused when too far (%.1f m)", gap);
    // reverse slowly until the eyes are close enough
    double want = bar ? length : length - 1.0;
    Manual m;
    for (int i = 0; i < 3000; ++i) {
        gap = R.status(s->world)["casualty"].get("gap_m", 99.0);
        DriverInputs in;
        if (gap > want + 0.15) { in = m.drive(v, -1, 0.2, v.telemetry().speed > 1.0 ? 0.3 : 0.0); }
        else { in.ignition = true; in.gear = 0; in.brake = 0.8; in.handbrake = 1; in.clutch = 1; }
        s->tick(in);
        if (gap <= want + 0.15 && v.telemetry().speed < 0.05) break;
    }
    Json att = s->command("tow attach");
    CHECK(att["ok"].boolean(), "tow attached (%s, gap %.2f m)", att.get("error", "").c_str(), gap);
    // tow along the course to the bay (tower front bumper stops so the casualty sits in the bay)
    double cLen = R.casualty()->profile().length, tLen = v.profile().length;
    double stopY = 95 + cLen * 0.5 + length + tLen;
    AutoDriverPlan p;
    p.path = {{v.position().x, 0, 0}, {205, 0, 0}, {214, 3, 0}, {219, 12, 0}, {220, 25, 0}, {220, stopY + 3, 0}};
    p.cruiseKph = cruiseKph; p.hasStopPoint = true; p.stopPoint = {220, stopY, 0}; p.stopHoldSeconds = 1000;
    p.doProcedure = false; p.brakeDecel = gentle ? 1.0 : 3.5; p.cornerLatAccel = 1.5;
    AutoDriver ad; ad.setPlan(p);
    double maxGap = 0, minGap = 99;
    for (int i = 0; i < 60000 && !s->finished(); ++i) {
        DriverInputs in = ad.update(v, World::kControlDt);
        in.hazard = true;
        s->tick(in);
        if (R.towAttached()) {
            double g = R.status(s->world)["casualty"].get("gap_m", 0.0);
            maxGap = std::max(maxGap, g); minGap = std::min(minGap, g);
        }
        if (kTrace && i % 1000 == 0) std::printf("    t=%5.1f tower (%.1f, %.1f) %.1f km/h casualty (%.1f, %.1f) tension %.0f kg\n", s->world.time(), v.position().x, v.position().y, v.telemetry().speedKph,
                                                R.casualty()->position().x, R.casualty()->position().y, R.towTension() / kGravity);
        if (std::fabs(v.position().y - stopY + tLen * 0.5) < 0.6 && v.telemetry().speed < 0.05 && s->world.time() > 30) break;
    }
    if (kTrace) std::printf("  gap %.2f .. %.2f m\n", minGap, maxGap);
    if (!bar) CHECK(maxGap < length + 0.6, "rope stretch stays modest (max gap %.2f m)", maxGap);
    else CHECK(maxGap - minGap < 0.1 && std::fabs(maxGap - length) < 0.6, "bar holds its length (%.2f .. %.2f)", minGap, maxGap);
    CHECK(minGap > 0.4, "casualty never ran into the tower (min gap %.2f m)", minGap);
    DriverInputs park; park.ignition = true; park.handbrake = 1; park.brake = 1; park.hazard = true; park.clutch = 1;
    for (int i = 0; i < 300; ++i) s->tick(park);
    Json det = s->command("tow detach");
    CHECK(det["ok"].boolean(), "tow detached (%s)", det.get("error", "").c_str());
    for (int i = 0; i < 300 && !s->finished(); ++i) s->tick(park);
    if (replayOk) {
        std::uint64_t h = 0;
        Session::replay(s->recording(), D, &h);
        *replayOk = h == s->stateHash();
    }
    return s;
}

static void testTowRope() {
    std::printf("towing with a rope\n");
    bool replay = false;
    Session* s = towRun("recovery_tow_rope", 20, true, &replay);
    if (kTrace) dumpEvents(s->assessor);
    CHECK(s->finished() && s->assessor.finishReason() == "completed", "delivered: lesson complete (%s)", s->assessor.finishReason().c_str());
    CHECK(countEvents(s->assessor, "towing", "delivered") == 1, "delivery scored");
    CHECK(countEvents(s->assessor, "towing", "snatch") == 0, "gentle take-up: no snatch");
    CHECK(countEvents(s->assessor, "towing", "faster") == 0, "towing speed kept");
    CHECK(s->assessor.score() >= 90, "good tow scores well (%.1f)", s->assessor.score());
    CHECK(replay, "towing run replays exactly");
    delete s;
}

static void testTowBar() {
    std::printf("towing with a rigid bar\n");
    Session* s = towRun("recovery_tow_bar", 20, true);
    if (kTrace) dumpEvents(s->assessor);
    CHECK(s->finished() && s->assessor.finishReason() == "completed", "bar tow delivered (%s)", s->assessor.finishReason().c_str());
    delete s;
}

static void testTowFaults() {
    std::printf("towing faults: snatch, speed, run-in\n");
    Session s; std::string err;
    Json L = Json::loadFile(D + "/lessons/recovery_tow_rope.json");
    L["start"]["position"] = xy(46.5, 0);   // eyes about 1.3 m apart: over 3 m of slack in the rope
    L["recovery"]["casualty"]["steersman_reaction_s"] = 1.0;   // a slow steersman
    CHECK(s.load(writeTemp("snatch", L), D, &err), "load: %s", err.c_str());
    CHECK(s.command("tow attach")["ok"].boolean(), "attached with slack");
    Vehicle& v = *s.world.vehicles[0];
    Manual m;
    for (int i = 0; i < 400; ++i) { DriverInputs in = m.drive(v, 1, 1.0, 0); in.hazard = true; s.tick(in); }   // floors it
    if (kTrace) dumpEvents(s.assessor);
    CHECK(countEvents(s.assessor, "towing", "snatch") == 1, "snatch scored");
    // too fast
    for (int i = 0; i < 2500; ++i) { DriverInputs in = m.cruise(v, 40); in.hazard = true; s.tick(in); }
    if (kTrace) std::printf("  towing at %.1f km/h, gap %.2f m\n", v.telemetry().speedKph, s.world.recovery.status(s.world)["casualty"].get("gap_m", 0.0));
    CHECK(countEvents(s.assessor, "towing", "faster than 25") == 1, "towing speed penalised once");
    // stamp on the brake: the casualty's steersman reacts late and the rope goes slack
    DriverInputs b; b.ignition = true; b.gear = 0; b.clutch = 1; b.brake = 1; b.hazard = true;
    double minGap = 99;
    for (int i = 0; i < 500; ++i) { s.tick(b); minGap = std::min(minGap, s.world.recovery.status(s.world)["casualty"].get("gap_m", 99.0)); }
    if (kTrace) { std::printf("  min gap in the emergency stop %.2f m\n", minGap); dumpEvents(s.assessor); }
    CHECK(countEvents(s.assessor, "towing", "ran into") == 1, "casualty ran into the tower after an emergency stop");
    CHECK(!s.command("tow attach")["ok"].boolean(), "cannot attach twice");
}

// ------------------------------------------------------------------ winching

static void winchIn(Session& s, double seconds, bool assist) {
    Vehicle& v = *s.world.vehicles[0];
    Manual m;
    for (int i = 0; i < static_cast<int>(seconds * 100); ++i) {
        DriverInputs in;
        if (assist && v.position().z < 2.8) { in = m.drive(v, 1, 0.2, 0); }   // helping gently in first while on the bank face
        else if (assist) { in.ignition = true; in.gear = 0; in.clutch = 1; in.brake = v.telemetry().speed > 0.3 ? 0.2 : 0.0; }
        else { in.ignition = true; in.gear = 0; in.clutch = 1; }
        s.tick(in);
        if (s.world.recovery.winchMode() != "in") break;
    }
}

static void testWinch() {
    std::printf("winch self-recovery\n");
    Session s; std::string err;
    CHECK(s.load(D + "/lessons/recovery_winch_mud_bank.json", D, &err), "load: %s", err.c_str());
    Vehicle& v = *s.world.vehicles[0];
    Recovery& R = s.world.recovery;
    CHECK(R.winch().fitted && R.anchors().size() == 3, "winch and anchors set up");
    double x0 = v.position().x;
    // try to drive out: it only digs in
    Manual m;
    for (int i = 0; i < 1000; ++i) s.tick(m.drive(v, 1, 1.0, 0));
    DriverInputs in;
    if (kTrace) std::printf("  drove %.2f m, height %.2f m\n", v.position().x - x0, v.position().z);
    CHECK(v.position().x - x0 < 8.5, "cannot climb the muddy bank unaided (%.1f m)", v.position().x - x0);
    CHECK(v.position().z < 1.5, "still at the foot of the bank (z %.2f m)", v.position().z);
    in = DriverInputs{}; in.ignition = true; in.brake = 1; in.handbrake = 1;
    for (int i = 0; i < 400; ++i) s.tick(in);
    CHECK(!s.command("winch in")["ok"].boolean(), "winch in refused before the cable is attached");
    Json a = s.command("winch attach tree_1");
    CHECK(a["ok"].boolean(), "winch attached (%s)", a.get("error", "").c_str());
    CHECK(s.command("winch in")["ok"].boolean(), "winching in");
    winchIn(s, 240, true);
    double z = v.position().z;
    for (int i = 0; i < 200; ++i) { DriverInputs h; h.ignition = true; h.handbrake = 1; h.brake = 1; s.tick(h); }
    if (kTrace) std::printf("  after winching: x %.1f z %.2f cable %.1f m tension %.0f kg\n", v.position().x, z, R.status(s.world)["winch"].get("cable_out_m", 0.0), R.winchTension() / kGravity);
    CHECK(z > 2.5, "winched up the bank (z %.2f m)", z);
    s.command("winch out");
    for (int i = 0; i < 400; ++i) { DriverInputs h; h.ignition = true; h.handbrake = 1; h.brake = 1; s.tick(h); }
    s.command("winch stop");
    Json d = s.command("winch detach");
    CHECK(d["ok"].boolean(), "cable unhooked (%s)", d.get("error", "").c_str());
    for (int i = 0; i < 100 && !s.finished(); ++i) { DriverInputs h; h.ignition = true; h.handbrake = 1; s.tick(h); }
    if (kTrace) dumpEvents(s.assessor);
    CHECK(s.finished() && s.assessor.finishReason() == "completed", "recovered: lesson complete (%s)", s.assessor.finishReason().c_str());
    CHECK(countEvents(s.assessor, "winching", "stalled") == 0, "rated pull enough without a block");
    std::uint64_t h = 0;
    Session::replay(s.recording(), D, &h);
    CHECK(h == s.stateHash(), "winch run replays exactly");
}

static void testWinchOverload() {
    std::printf("winch overload, snatch block, anchor failure, reach\n");
    Json L = Json::loadFile(D + "/lessons/recovery_winch_mud_bank.json");
    L["recovery"]["winch"]["rated_kg"] = 700.0;   // a winch too small for the bank
    Session s; std::string err;
    CHECK(s.load(writeTemp("small_winch", L), D, &err), "load: %s", err.c_str());
    Vehicle& v = *s.world.vehicles[0];
    CHECK(s.command("winch attach tree_1")["ok"].boolean(), "attached");
    s.command("winch in");
    winchIn(s, 180, false);
    if (kTrace) dumpEvents(s.assessor);
    CHECK(countEvents(s.assessor, "winching", "stalled") == 1, "single-line pull stalls");
    CHECK(!s.command("winch detach")["ok"].boolean(), "detach under load refused");
    double zStall = v.position().z;
    s.command("winch out");
    for (int i = 0; i < 300; ++i) { DriverInputs h; h.ignition = true; h.handbrake = 1; h.brake = 1; s.tick(h); }
    s.command("winch stop");
    CHECK(s.command("winch detach")["ok"].boolean(), "detached after slackening");
    Json a = s.command("winch attach tree_2 block");
    CHECK(a["ok"].boolean(), "re-rigged through a snatch block (%s)", a.get("error", "").c_str());
    s.command("winch in");
    winchIn(s, 300, false);
    if (kTrace) std::printf("  z stalled %.2f, with block %.2f\n", zStall, v.position().z);
    CHECK(v.position().z > zStall + 1.0, "the block doubles the pull and the vehicle climbs (z %.2f -> %.2f)", zStall, v.position().z);

    // the picket gives way
    Json P = Json::loadFile(D + "/lessons/recovery_winch_mud_bank.json");
    P["recovery"]["anchors"] = anchorsWithRating(P["recovery"]["anchors"], 2, 400.0);
    Session q; CHECK(q.load(writeTemp("weak_picket", P), D, &err), "load: %s", err.c_str());
    CHECK(q.command("winch attach picket_1")["ok"].boolean(), "attached to the picket");
    q.command("winch in");
    winchIn(q, 60, false);
    CHECK(countEvents(q.assessor, "winching", "gave way") == 1, "picket gave way");
    CHECK(!q.world.recovery.winchAttached(), "cable free after the anchor failed");

    // out of reach and engine-off winching
    Json F = Json::loadFile(D + "/lessons/recovery_winch_mud_bank.json");
    F["start"]["position"] = xy(50.0, 60.0);
    Session f; CHECK(f.load(writeTemp("far", F), D, &err), "load: %s", err.c_str());
    Json r = f.command("winch attach tree_1");
    CHECK(!r["ok"].boolean() && r.get("error", "").find("out of reach") != std::string::npos, "out of reach (%s)", r.get("error", "").c_str());
    Session e; e.load(D + "/lessons/recovery_winch_mud_bank.json", D);
    e.command("winch attach tree_1"); e.command("winch in");
    DriverInputs off;   // ignition off
    for (int i = 0; i < 300; ++i) e.tick(off);
    CHECK(countEvents(e.assessor, "winching", "engine off") == 1, "winching with the engine off penalised");
}

int main() {
    testBlowout();
    testEngineFailure();
    testThrottleAndPower();
    testFaultResponse();
    testTowRope();
    testTowBar();
    testTowFaults();
    testWinch();
    testWinchOverload();
    std::printf("\n%d checks passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
