// IDS Engine - tests for blackout driving and night-vision devices: the blackout light switch (no
// white light), moonlight, the seeing distance with the blackout drive lamp and with night vision,
// light-discipline scoring on tactical lessons, the reference driver, recordings, replay and the
// driver-station protocol.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "ids/autodriver.h"
#include "ids/conditions.h"
#include "ids/environment.h"
#include "ids/session.h"
#include "ids/station_net.h"

using namespace ids;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, ...) do { if (cond) { ++g_pass; } else { ++g_fail; std::printf("  FAIL %s:%d: %s  ", __FILE__, __LINE__, #cond); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static const std::string D = IDS_DATA_DIR;

static int countEvents(const Assessor& a, const std::string& rule) {
    int n = 0;
    for (auto& e : a.events()) if (e.rule == rule) ++n;
    return n;
}

// How the trainee handles the lights in drive().
enum class Lights { Reference, Headlights, AllOff, BlackoutNoNvg };

static long drive(Session& s, Lights mode, long maxTicks = 60000) {
    auto legs = AutoDriverPlan::fromLessonJson(Json::loadFile(s.lessonPath)["autodriver"]);
    AutoDriver d; std::size_t leg = 0; d.setPlan(legs[0]);
    long t = 0;
    while (!s.finished() && t < maxTicks) {
        DriverConditions dc = s.driverConditions(0);
        switch (mode) {
            case Lights::Reference: d.setConditions(dc.headlights, dc.fogLights, dc.wipers, dc.maxKph, dc.blackout, dc.nightVision); break;
            case Lights::Headlights: d.setConditions(true, false, 0, 1e9, false, false); break;
            case Lights::AllOff: d.setConditions(false, false, 0, 1e9, false, false); break;
            case Lights::BlackoutNoNvg: d.setConditions(false, false, 0, 1e9, true, false); break;
        }
        s.tick(d.update(*s.world.vehicles[0], World::kControlDt));
        if (d.done() && leg + 1 < legs.size()) d.setPlan(legs[++leg]);
        ++t;
    }
    return t;
}

static void testMoonlight() {
    std::printf("environment: moonlight\n");
    Environment e; std::string err;
    std::uint64_t h0 = e.hash();
    CHECK(e.moonlight == 0 && std::fabs(e.nightLight() - 0.1) < 1e-9, "moonless by default, starlight 0.1 (%.2f)", e.nightLight());
    CHECK(e.apply("night moon 0.5", &err) && e.moonlight == 0.5, "weather moon 0.5: %s", err.c_str());
    CHECK(std::fabs(e.nightLight() - 0.55) < 1e-9, "half moon night light %.3f", e.nightLight());
    CHECK(e.summary().find("moonlight") != std::string::npos, "summary: %s", e.summary().c_str());
    CHECK(e.apply("full_moon", &err) && e.moonlight == 1.0 && std::fabs(e.nightLight() - 1.0) < 1e-9, "full_moon preset");
    CHECK(e.apply("storm", &err) && e.nightLight() < 0.5, "rain cloud hides the moon (%.2f)", e.nightLight());
    CHECK(!e.apply("moon 2", &err), "moon out of range rejected");
    CHECK(e.apply("moonless", &err) && e.moonlight == 0, "moonless preset");
    Environment j = Environment::fromJson(Json::parse(R"({"time":"22:00","moon":0.3})"));
    CHECK(std::fabs(j.moonlight - 0.3) < 1e-9 && std::fabs(j.toJson()["moon"].num() - 0.3) < 1e-9, "lesson block and info json");
    Environment d;
    CHECK(d.hash() == h0, "moon 0 leaves the state hash as before (older recordings)");
    d.moonlight = 0.4;
    CHECK(d.hash() != h0, "moonlight changes the hash");
}

static void testInputsAndProtocol() {
    std::printf("inputs: blackout switch and night vision in recordings and the station protocol\n");
    DriverInputs in; in.blackout = true; in.nightVision = true; in.headlights = true;
    DriverInputs j = DriverInputs::fromJson(in.toJson());
    CHECK(j.blackout && j.nightVision && j.headlights, "recording round trip");
    std::string plain = DriverInputs{}.toJson().dump();
    CHECK(plain.find("\"bo\"") == std::string::npos && plain.find("\"nvg\"") == std::string::npos, "unused fields not written");
    DriverInputs n = decodeInputs(encodeInputs(in, 1, 1));
    CHECK(n.blackout && n.nightVision && n.headlights, "IDSI round trip");
    CHECK(sizeof(StationInputPacket) == 38 && sizeof(WorldSnapshotHeader) == 58, "packet sizes unchanged (%zu, %zu)", sizeof(StationInputPacket), sizeof(WorldSnapshotHeader));

    Session host, mirror; std::string err;
    CHECK(host.load(D + "/lessons/blackout_mrap_nvg.json", D, &err), "load: %s", err.c_str());
    mirror.load(D + "/lessons/blackout_mrap_nvg.json", D, &err);
    DriverInputs drv; drv.blackout = true; drv.nightVision = true; drv.headlights = true; drv.fogLights = true; drv.handbrake = 1;
    host.tick(drv);
    const DriverInputs& li = host.world.vehicles[0]->lastInputs();
    CHECK(li.blackout && !li.headlights && !li.fogLights && !li.highBeam, "blackout switch keeps every white lamp dark");
    std::string snap = encodeWorldSnapshot(host, 0, 1);
    WorldSnapshotHeader hdr; std::memcpy(&hdr, snap.data(), sizeof hdr);
    CHECK(hdr.moon == 128, "snapshot carries the moonlight (%d)", hdr.moon);
    std::string veh = encodeVehicleState(host, 0, 1);
    VehicleStatePacketHeader vh; std::memcpy(&vh, veh.data(), sizeof vh);
    CHECK(((vh.flags >> 26) & 1u) && ((vh.flags >> 27) & 1u) && !((vh.flags >> 19) & 1u), "IDSB: blackout and NVG on, headlights off");
}

static void testSeeingDistance() {
    std::printf("seeing distance: blackout drive lamp and night vision\n");
    Session s; std::string err;
    s.load(D + "/lessons/blackout_mrap_nvg.json", D, &err);
    const Vehicle& v = *s.world.vehicles[0];
    ConditionsRules r = s.conditionsRulesOf(0);
    CHECK(r.blackoutRequired && r.nvgRequired && r.driveLampM == 20 && r.nvgStarlightM == 150, "lesson blackout block read");
    Environment e; e.apply("time 02:00 moonless");
    DriverInputs off, bo, nvg, head;
    bo.blackout = true; nvg.blackout = true; nvg.nightVision = true; head.headlights = true;
    auto see = [&](const DriverInputs& in) { return ConditionsAssessor::seeingDistance(e, s.world.terrain, v, in, &r); };
    CHECK(std::fabs(see(bo) - 20) < 1e-6, "blackout drive lamp %.0f m", see(bo));
    CHECK(see(off) < 20 && see(off) > 10, "no lights at all %.0f m", see(off));
    CHECK(std::fabs(see(nvg) - 150) < 1e-6, "night vision, starlight %.0f m", see(nvg));
    CHECK(std::fabs(see(head) - 60) < 1e-6, "dipped headlights %.0f m", see(head));
    e.moonlight = 1.0;
    CHECK(std::fabs(see(nvg) - 300) < 1e-6, "night vision, full moon %.0f m", see(nvg));
    e.moonlight = 0.5;
    CHECK(see(nvg) > 200 && see(nvg) < 240, "half moon %.0f m", see(nvg));
    e.apply("moonless storm");
    CHECK(see(nvg) < 100, "under rain cloud less than starlight: %.0f m", see(nvg));
    e.apply("clear fog 60");
    CHECK(see(nvg) <= 60, "night vision does not see through fog: %.0f m", see(nvg));
    e.apply("clear day");
    CHECK(see(nvg) > 5000 && ConditionsAssessor::nightVisionRange(r, e) == 0, "daylight: not needed");
    double slowBo = ConditionsAssessor::safeSpeedKph(r, Environment::fromJson(Json::parse(R"({"time":"02:00"})")), s.world.terrain, v, bo);
    double fastNvg = ConditionsAssessor::safeSpeedKph(r, Environment::fromJson(Json::parse(R"({"time":"02:00"})")), s.world.terrain, v, nvg);
    CHECK(slowBo < 40 && fastNvg > 2 * slowBo, "speed for the conditions: %.0f km/h blackout lamp, %.0f km/h with night vision", slowBo, fastNvg);
}

static void testRecommended() {
    std::printf("reference driver: blackout lights and night vision on tactical lessons\n");
    Session s; std::string err;
    s.load(D + "/lessons/blackout_mrap_nvg.json", D, &err);
    DriverConditions dc = s.driverConditions(0);
    CHECK(dc.blackout && dc.nightVision && !dc.headlights && !dc.fogLights, "night: blackout + NVG, no headlights");
    s.command("weather day");
    dc = s.driverConditions(0);
    CHECK(!dc.blackout && !dc.nightVision, "by day nothing special");
    Session o; o.load(D + "/lessons/basic_moveoff_stop.json", D, &err);
    o.command("weather night");
    dc = o.driverConditions(0);
    CHECK(dc.headlights && !dc.blackout && !dc.nightVision, "ordinary lesson at night: headlights");
}

static void testScoring() {
    std::printf("scoring: light discipline on a blackout drive\n");
    std::string err;
    {
        Session s; s.load(D + "/lessons/blackout_mrap_nvg.json", D, &err);
        drive(s, Lights::Reference);
        const Assessor& a = s.assessorOf(0);
        CHECK(s.finished() && a.passed() && a.score() == 100, "reference drive passes with 100 (%.0f)", a.score());
        CHECK(countEvents(a, "light_discipline") + countEvents(a, "blackout_markers") + countEvents(a, "night_vision") + countEvents(a, "headlights") == 0, "no light faults");
        Json m = a.report()["metrics"];
        CHECK(m["blackout_drive_s"].num() > 60 && m["night_vision_s"].num() > 60 && m["white_light_in_blackout_s"].num() == 0, "metrics: %.0f s blacked out, %.0f s NVG", m["blackout_drive_s"].num(), m["night_vision_s"].num());
        Json rec = s.recording();
        std::uint64_t h = 0;
        Json rep = Session::replay(rec, D, &h);
        CHECK(rep["final_state_hash"].str() == rec["final_state_hash"].str() && rep["score"].num() == rec["report"]["score"].num(), "replay matches");
    }
    {
        Session s; s.load(D + "/lessons/blackout_mrap_nvg.json", D, &err);
        drive(s, Lights::Headlights, 3000);
        const Assessor& a = s.assessorOf(0);
        CHECK(countEvents(a, "light_discipline") == 1 && countEvents(a, "headlights") == 0, "headlights on a blackout drive: one light-discipline fault, no headlight fault");
        CHECK(countEvents(a, "night_vision") == 1, "and no night vision");
    }
    {
        Session s; s.load(D + "/lessons/blackout_mrap_nvg.json", D, &err);
        drive(s, Lights::AllOff, 3000);
        const Assessor& a = s.assessorOf(0);
        CHECK(countEvents(a, "blackout_markers") == 1 && countEvents(a, "light_discipline") == 0, "every light off: blackout markers fault");
    }
    {
        Session s; s.load(D + "/lessons/blackout_mrap_nvg.json", D, &err);
        drive(s, Lights::BlackoutNoNvg, 3000);
        const Assessor& a = s.assessorOf(0);
        CHECK(countEvents(a, "night_vision") == 1 && countEvents(a, "blackout_markers") == 0 && countEvents(a, "light_discipline") == 0, "blackout without NVG: night-vision fault only");
    }
    {
        // the same course in daylight: blackout rules do not apply
        Session s; s.load(D + "/lessons/blackout_mrap_nvg.json", D, &err);
        s.command("weather day");
        drive(s, Lights::AllOff, 3000);
        const Assessor& a = s.assessorOf(0);
        CHECK(countEvents(a, "blackout_markers") + countEvents(a, "night_vision") + countEvents(a, "light_discipline") == 0, "no light-discipline faults by day");
    }
    {
        // an ordinary lesson at night: blackout lights are not headlights
        Session s; s.load(D + "/lessons/basic_moveoff_stop.json", D, &err);
        s.command("weather night");
        drive(s, Lights::BlackoutNoNvg, 4000);
        CHECK(countEvents(s.assessorOf(0), "headlights") == 1, "blackout on a public-road lesson at night scores 'no headlights'");
    }
}

int main() {
    testMoonlight();
    testInputsAndProtocol();
    testSeeingDistance();
    testRecommended();
    testScoring();
    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
