// IDS Engine - tests for driving conditions: time of day and sun position, rain, fog and harmattan
// haze, road wetness and grip, aquaplaning, AI traffic adapting, scoring of lights, wipers and speed
// for the conditions, the instructor "weather" command, replay of live weather changes and the
// driver-station protocol carrying lights and weather.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "ids/autodriver.h"
#include "ids/conditions.h"
#include "ids/environment.h"
#include "ids/roadnet.h"
#include "ids/session.h"
#include "ids/station_net.h"

using namespace ids;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, ...) do { if (cond) { ++g_pass; } else { ++g_fail; std::printf("  FAIL %s:%d: %s  ", __FILE__, __LINE__, #cond); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static const std::string D = IDS_DATA_DIR;

static bool hasEvent(const Assessor& a, const std::string& rule) {
    for (auto& e : a.events()) if (e.rule == rule) return true;
    return false;
}

// Drives a single-driver lesson with the reference driver. `lights`: -1 = as a careful driver
// would (Session::driverConditions), 0 = never, 1 = always. Returns ticks run.
static long drive(Session& s, int lights, int wipers = -1, long maxTicks = 60000, double cruiseOverride = 0) {
    auto legs = AutoDriverPlan::fromLessonJson(Json::loadFile(s.lessonPath)["autodriver"]);
    if (cruiseOverride > 0) for (auto& l : legs) l.cruiseKph = cruiseOverride;
    AutoDriver d; std::size_t leg = 0; d.setPlan(legs[0]);
    long t = 0;
    while (!s.finished() && t < maxTicks) {
        DriverConditions dc = s.driverConditions(0);
        bool on = lights < 0 ? dc.headlights : lights > 0;
        d.setConditions(on, dc.fogLights, wipers < 0 ? dc.wipers : wipers, lights < 0 ? dc.maxKph : 1e9);
        s.tick(d.update(*s.world.vehicles[0], World::kControlDt));
        if (d.done() && leg + 1 < legs.size()) d.setPlan(legs[++leg]);
        ++t;
    }
    return t;
}

static void testEnvironmentBasics() {
    std::printf("environment: clock, sun, visibility, commands\n");
    double h = 0;
    CHECK(parseClockTime("21:30", h) && std::fabs(h - 21.5) < 1e-9, "21:30 -> %f", h);
    CHECK(parseClockTime("6.25", h) && std::fabs(h - 6.25) < 1e-9, "6.25");
    CHECK(!parseClockTime("25:00", h) && !parseClockTime("abc", h) && !parseClockTime("12:7x", h), "bad times rejected");
    CHECK(formatClockTime(18.25) == "18:15", "format %s", formatClockTime(18.25).c_str());

    Environment e;   // Kaduna, 11 December
    CHECK(e.isDefault() && e.sunElevationDeg() > 50, "default is noon, sun %.1f deg", e.sunElevationDeg());
    CHECK(!e.headlightsRequired() && e.daylight() > 0.99, "noon needs no headlights");
    // sunset in Kaduna in December is a little after 18:00 local time
    double sunset = -1;
    for (double t = 16.0; t < 20.0; t += 1.0 / 60) { e.timeOfDay = t; if (e.sunElevationDeg() < 0) { sunset = t; break; } }
    CHECK(sunset > 17.8 && sunset < 18.4, "sunset at %s", formatClockTime(sunset).c_str());
    double sunrise = -1;
    for (double t = 5.0; t < 8.0; t += 1.0 / 60) { e.timeOfDay = t; if (e.sunElevationDeg() > 0) { sunrise = t; break; } }
    CHECK(sunrise > 6.2 && sunrise < 6.8, "sunrise at %s", formatClockTime(sunrise).c_str());
    e.timeOfDay = 21.5;
    CHECK(e.headlightsRequired() && e.daylight() < 0.01, "21:30 is dark");

    Environment c;
    CHECK(c.visibilityM() > 19000, "clear visibility %.0f", c.visibilityM());
    c.fogM = 150; CHECK(c.visibilityM() < 150 && c.visibilityM() > 140, "fog 150 m -> %.0f", c.visibilityM());
    CHECK(c.headlightsRequired(), "fog needs headlights by day");
    Environment r; r.rain = 1.0;
    CHECK(r.visibilityM() > 150 && r.visibilityM() < 300, "storm visibility %.0f", r.visibilityM());
    double v = Environment::stoppingSpeedKph(60, 6.0, 1.5);
    CHECK(v > 65 && v < 72, "stop within 60 m (dipped beam): %.1f km/h", v);

    Environment a;
    std::string err;
    CHECK(a.apply("time 21:30 rain 0.5 fog 120", &err) && a.timeOfDay == 21.5 && a.rain == 0.5 && a.fogM == 120, "key/value: %s", err.c_str());
    CHECK(a.apply("clear day", &err) && a.rain == 0 && a.fogM == 0 && a.timeOfDay == 12.0, "presets");
    CHECK(a.apply("night rain", &err) && a.timeOfDay == 21.5 && a.rain == 0.45 && a.wetness >= 0.8, "preset words");
    CHECK(a.apply("fog", &err) && a.fogM == 150, "'fog' alone is the preset");
    CHECK(a.apply("harmattan", &err) && a.hazeM == 800, "harmattan");
    Environment before = a;
    CHECK(!a.apply("rain 2", &err) && a.rain == before.rain, "out of range rejected, state kept (%s)", err.c_str());
    CHECK(!a.apply("time 21:30 snow", &err) && a.timeOfDay == before.timeOfDay, "unknown word rejected atomically (%s)", err.c_str());
    CHECK(!a.apply("", &err), "empty rejected");

    Environment j = Environment::fromJson(Json::parse(R"({"preset": "night", "rain": 0.3, "fog_m": 90, "time_rate": 60})"));
    CHECK(j.timeOfDay == 21.5 && j.rain == 0.3 && j.fogM == 90 && j.timeRate == 60 && j.wetness > 0.8, "lesson block (wetness %.2f)", j.wetness);
    Environment j2 = Environment::fromJson(Json::parse(R"({"time": "05:45"})"));
    CHECK(std::fabs(j2.timeOfDay - 5.75) < 1e-9 && j2.wetness == 0, "time string");
    bool threw = false;
    try { Environment::fromJson(Json::parse(R"({"preset": "blizzard"})")); } catch (const std::exception&) { threw = true; }
    CHECK(threw, "unknown preset in a lesson is an error");
}

static void testWetnessAndClock() {
    std::printf("environment: road wetting and drying, clock\n");
    Environment e; e.rain = 0.8;
    for (int i = 0; i < 6000; ++i) e.step(0.01);   // 60 s of heavy rain
    CHECK(e.wetness > 0.95, "soaked after a minute of heavy rain: %.2f", e.wetness);
    CHECK(e.waterFilmMm() > 2.0, "standing water %.2f mm", e.waterFilmMm());
    e.rain = 0;
    for (int i = 0; i < 60000; ++i) e.step(0.01);  // 10 min of sun
    CHECK(e.wetness < 0.2, "drying in the sun: %.2f", e.wetness);
    Environment w; w.applyPreset("wet");
    for (int i = 0; i < 60000; ++i) w.step(0.01);
    CHECK(w.wetness == 1.0, "fixed wet pad stays wet");
    Environment c; c.timeOfDay = 23.99; c.timeRate = 60;
    for (int i = 0; i < 100; ++i) c.step(0.01);    // 1 s at x60 = 1 minute
    CHECK(c.timeOfDay < 0.02 && c.timeOfDay >= 0, "clock wraps at midnight: %.4f", c.timeOfDay);
}

static void testGrip() {
    std::printf("grip: wet roads and aquaplaning\n");
    TyreParams car; car.dual = false;
    CHECK(aquaplaneGrip(car, 50 / 3.6, 3.0) > 0.99, "no aquaplaning at 50 km/h");
    CHECK(aquaplaneGrip(car, 110 / 3.6, 3.0) < 0.2, "deep water at 110 km/h: %.2f", aquaplaneGrip(car, 110 / 3.6, 3.0));
    CHECK(aquaplaneGrip(car, 110 / 3.6, 0.5) > 0.75, "thin film at 110 km/h: %.2f", aquaplaneGrip(car, 110 / 3.6, 0.5));
    TyreParams truck; truck.dual = true;
    CHECK(aquaplaneGrip(truck, 110 / 3.6, 3.0) > aquaplaneGrip(car, 110 / 3.6, 3.0) + 0.3, "truck tyres (high pressure) resist aquaplaning");

    Terrain t; t.load(Json::parse(R"({"extent": 100})"));
    double dry = t.friction(0, 0);
    t.setWetness(1.0); double wet = t.friction(0, 0);
    t.setWetness(0.5); double damp = t.friction(0, 0);
    CHECK(std::fabs(wet - dry * surfaceProps(Surface::Asphalt).muWetScale) < 1e-12, "soaked = surface wet friction");
    CHECK(damp < dry && damp > wet, "damp in between (%.2f %.2f %.2f)", dry, damp, wet);
    t.setWaterFilm(2.0);
    CHECK(t.waterFilm(0, 0) == 2.0, "water film on asphalt");

    // stopping from speed: wet is longer than dry, standing water longer still (same driver inputs)
    auto stopDistance = [](const char* weather) {
        Session s; std::string err;
        s.load(D + "/lessons/intermediate_wet_loaded_braking.json", D, &err);
        if (weather) s.command(std::string("weather ") + weather);
        DriverInputs in; in.ignition = true; in.seatbelt = true; in.autoSelector = 'D';
        AutoDriver d; AutoDriverPlan p; p.path = {{-150, -1.75, 0}, {2000, -1.75, 0}}; p.cruiseKph = 60; p.stopAtEnd = false; p.doProcedure = false; d.setPlan(p);
        for (int i = 0; i < 6000 && s.world.vehicles[0]->telemetry().speedKph < 58; ++i) s.tick(d.update(*s.world.vehicles[0], World::kControlDt));
        Vec3 p0 = s.world.vehicles[0]->position();
        DriverInputs b = s.world.vehicles[0]->lastInputs(); b.throttle = 0; b.brake = 1; b.clutch = 1;
        for (int i = 0; i < 2000 && s.world.vehicles[0]->telemetry().speed > 0.3; ++i) s.tick(b);
        return (s.world.vehicles[0]->position() - p0).length();
    };
    double dDry = stopDistance(nullptr), dWet = stopDistance("wet"), dStorm = stopDistance("storm");
    CHECK(dWet > dDry * 1.15, "wet stop %.1f m vs dry %.1f m", dWet, dDry);
    CHECK(dStorm >= dWet - 0.5, "storm (standing water) stop %.1f m vs wet %.1f m", dStorm, dWet);
}

static void testSessionDefaultsAndCommand() {
    std::printf("session: defaults, lesson wet flag, weather command, info\n");
    Session s; std::string err;
    CHECK(s.load(D + "/lessons/basic_moveoff_stop.json", D, &err), "load %s", err.c_str());
    CHECK(s.env.isDefault() && s.world.terrain.wetness() == 0, "older lessons: noon, dry, clear");
    {   // a lesson marked "wet": true (fixed wet surface) - written to a temporary file
        Json l = Json::loadFile(D + "/lessons/basic_moveoff_stop.json");
        l["wet"] = true;
        l.saveFile("ids_weather_test_wet_lesson.json");
    }
    Session w; w.load("ids_weather_test_wet_lesson.json", D, &err);
    std::remove("ids_weather_test_wet_lesson.json");
    CHECK(w.env.wetness == 1.0 && !w.env.roadDries && w.world.terrain.globalWet(), "lesson \"wet\": true = soaked, does not dry");
    Json r = s.command("weather night rain");
    CHECK(r["ok"].boolean() && r["environment"]["time"].str() == "21:30", "weather command reply");
    CHECK(s.world.terrain.wetness() >= 0.8, "terrain follows at once");
    Json bad = s.command("weather rain 7");
    CHECK(!bad["ok"].boolean() && bad.has("error"), "bad weather command refused");
    Json info = s.command("info");
    CHECK(info["environment"]["headlights_required"].boolean() && info["environment"]["summary"].str().find("rain") != std::string::npos, "info carries the conditions");
    Json rec = s.recording();
    int weatherCmds = 0;
    for (auto& c : rec["commands"].items()) if (c[1].str().rfind("weather", 0) == 0) ++weatherCmds;
    CHECK(weatherCmds == 1, "only the accepted weather command is recorded (%d)", weatherCmds);
    s.command("wet off");
    CHECK(s.env.wetness == 0 && s.world.terrain.wetness() == 0, "'wet off' dries the road");
}

static void testScoring() {
    std::printf("scoring: headlights, wipers, speed for the conditions\n");
    std::string err;
    {   // night, lights never switched on
        Session s; s.load(D + "/lessons/basic_moveoff_stop.json", D, &err);
        s.command("weather night");
        drive(s, 0);
        CHECK(hasEvent(s.assessor, "headlights"), "no headlights at night is scored");
        CHECK(s.assessor.report()["metrics"].has("lights_off_in_dark_s") || s.assessor.report().dump().find("lights_off_in_dark_s") != std::string::npos, "metric reported");
    }
    {   // night, a careful driver
        Session s; s.load(D + "/lessons/basic_moveoff_stop.json", D, &err);
        s.command("weather night");
        drive(s, -1);
        CHECK(!hasEvent(s.assessor, "headlights") && !hasEvent(s.assessor, "speed_for_conditions") && s.assessor.finished(), "careful night drive: no conditions faults (score %.0f)", s.assessor.score());
    }
    {   // daytime, clear: lights off is fine
        Session s; s.load(D + "/lessons/basic_moveoff_stop.json", D, &err);
        drive(s, 0);
        CHECK(!hasEvent(s.assessor, "headlights"), "no headlights needed by day");
    }
    {   // rain, wipers off
        Session s; s.load(D + "/lessons/basic_moveoff_stop.json", D, &err);
        s.command("weather rain");
        drive(s, 1, 0);
        CHECK(hasEvent(s.assessor, "wipers"), "rain without wipers is scored");
    }
    {   // dense fog, driven at the lesson's speed regardless: too fast for 25 m of visibility
        Session s; s.load(D + "/lessons/intermediate_wet_loaded_braking.json", D, &err);
        s.command("weather fog 25");
        drive(s, 1, 0, 30000);
        CHECK(hasEvent(s.assessor, "speed_for_conditions"), "speed in dense fog scored");
        Session c; c.load(D + "/lessons/intermediate_wet_loaded_braking.json", D, &err);
        c.command("weather fog 25");
        drive(c, -1, -1, 30000);
        CHECK(!hasEvent(c.assessor, "speed_for_conditions"), "the careful driver slows for the fog");
    }
    {   // conditions block can switch scoring off
        ConditionsRules r = ConditionsRules::fromJson(Json::parse(R"({"enabled": false, "speed": {"tolerance_kph": 4}})"));
        CHECK(!r.enabled && r.speedTolerance == 4, "rules parse");
        Environment e; e.rain = 0.5; e.wetness = 1;
        CHECK(ConditionsAssessor::headwayScale(ConditionsRules{}, e) == 1.5, "wet road: 1.5 x following distance");
    }
}

static void testReplayWithLiveChanges() {
    std::printf("replay: weather changed live by the instructor\n");
    std::string err;
    Session s; s.load(D + "/lessons/traffic_kaduna_unguwar_sarki.json", D, &err);
    auto legs = AutoDriverPlan::fromLessonJson(Json::loadFile(D + "/lessons/route_kaduna_unguwar_sarki.json")["autodriver"]);
    AutoDriver d; d.setPlan(legs[0]);
    for (long t = 0; t < 9000 && !s.finished(); ++t) {
        if (t == 1000) s.command("weather dusk rain");
        if (t == 2500) s.command("weather time 21:00 rate 120");
        if (t == 4000) s.command("weather storm");
        if (t == 6000) s.command("weather clear fog 90");
        bool u = false; d.setSpeedCap(s.traffic.advisorySpeed(s.world, 0, d.plan().path, d.targetIndex(), &u), u);
        DriverConditions dc = s.driverConditions(0);
        d.setConditions(dc.headlights, dc.fogLights, dc.wipers, dc.maxKph, dc.blackout, dc.nightVision);
        s.tick(d.update(*s.world.vehicles[0], World::kControlDt));
    }
    CHECK(s.env.timeOfDay > 21.1, "clock ran at x120 (%.2f)", s.env.timeOfDay);
    CHECK(s.traffic.headlightsOn(), "AI traffic has its lights on");
    Json rec = s.recording();
    std::uint64_t h = 0;
    Json rep = Session::replay(rec, D, &h);
    CHECK(rep["final_state_hash"].str() == rec["final_state_hash"].str(), "state hash %s vs %s", rep["final_state_hash"].str().c_str(), rec["final_state_hash"].str().c_str());
    CHECK(rep["score"].num() == rec["report"]["score"].num(), "score %.1f vs %.1f", rep["score"].num(), rec["report"]["score"].num());
}

static void testTrafficAdapts() {
    std::printf("traffic: slower with longer gaps in a night storm\n");
    auto meanSpeed = [](const char* weather, bool* lights) {
        Session s; std::string err;
        s.load(D + "/lessons/traffic_kaduna_unguwar_sarki.json", D, &err);
        if (weather) s.command(std::string("weather ") + weather);
        DriverInputs park; park.handbrake = 1;
        double sum = 0; long n = 0;
        for (int t = 0; t < 4000; ++t) {
            s.tick(park);
            if (t > 1000) for (auto& c : s.traffic.vehicles()) if (c.active && !c.crashed && c.speed > 3) { sum += c.speed; ++n; }
        }
        if (lights) *lights = s.traffic.headlightsOn();
        return n ? sum / n * 3.6 : 0.0;
    };
    bool dayLights = true, nightLights = false;
    double clear = meanSpeed(nullptr, &dayLights), storm = meanSpeed("night storm", &nightLights);
    CHECK(!dayLights && nightLights, "AI headlights off by day, on at night");
    CHECK(storm < clear * 0.9, "moving AI traffic averages %.1f km/h in a night storm vs %.1f clear", storm, clear);
}

static void testStationProtocol() {
    std::printf("driver-station protocol: lights, wipers, weather\n");
    DriverInputs in; in.headlights = true; in.highBeam = true; in.fogLights = true; in.wipers = 3;
    DriverInputs out = decodeInputs(encodeInputs(in, 1, 1));
    CHECK(out.headlights && out.highBeam && out.fogLights && out.wipers == 3, "inputs round trip");
    DriverInputs j = DriverInputs::fromJson(in.toJson());
    CHECK(j.highBeam && j.fogLights && j.wipers == 3, "recording round trip");
    std::string plain = DriverInputs{}.toJson().dump();
    CHECK(plain.find("\"hi\"") == std::string::npos && plain.find("\"wip\"") == std::string::npos, "unused new fields are not written (older recordings unchanged)");

    Session host, mirror; std::string err;
    host.load(D + "/lessons/traffic_kaduna_unguwar_sarki.json", D, &err);
    mirror.load(D + "/lessons/traffic_kaduna_unguwar_sarki.json", D, &err);
    host.command("weather time 22:10 rain 0.6 haze 900");
    DriverInputs drv; drv.headlights = true; drv.wipers = 2; drv.handbrake = 1;
    host.tick(drv);
    std::string snap = encodeWorldSnapshot(host, 0, 1);
    WorldSnapshotHeader hdr; std::memcpy(&hdr, snap.data(), sizeof hdr);
    CHECK(std::fabs(hdr.timeOfDay - 22.1667f) < 0.01f && std::fabs(hdr.rain - 0.6f) < 1e-6f && hdr.hazeM == 900.f && (hdr.envFlags & 2u), "snapshot carries the conditions");
    std::string veh = encodeVehicleState(host, 0, 1);
    VehicleStatePacketHeader vh; std::memcpy(&vh, veh.data(), sizeof vh);
    CHECK(((vh.flags >> 19) & 1u) && ((vh.flags >> 22) & 3u) == 2u, "vehicle packet carries lights and wipers");
}

static void testStreetLights() {
    std::printf("terrain: street lights and lit roads from map data\n");
    Terrain t;
    t.load(Json::parse(R"({"extent": 200, "street_lights": [[10, 0], [50, 0, 10]],
        "roads": [{"id": "r", "lit": true, "points": [[0, 40, 0, 7], [100, 40, 0, 7]]}]})"));
    CHECK(t.streetLights().size() == 2 && t.streetLights()[1].height == 10, "lamps loaded");
    CHECK(t.lit(12, 3) && !t.lit(150, -60), "near a lamp is lit");
    CHECK(t.lit(60, 41) && t.roads()[0].lit, "lit=yes road is lit");

    // OpenStreetMap import: highway=street_lamp nodes and lit=yes ways (synthetic test data only)
    const char* osm = R"(<?xml version="1.0" encoding="UTF-8"?>
<osm version="0.6" generator="ids-test">
  <bounds minlat="-0.001" minlon="0" maxlat="0.001" maxlon="0.002"/>
  <node id="1" lat="0" lon="0"/><node id="2" lat="0" lon="0.002"/>
  <node id="3" lat="0.0001" lon="0.001"><tag k="highway" v="street_lamp"/><tag k="height" v="10"/></node>
  <node id="4" lat="0.0001" lon="0.0005"><tag k="highway" v="street_lamp"/></node>
  <way id="10"><nd ref="1"/><nd ref="2"/><tag k="highway" v="primary"/><tag k="lit" v="yes"/></way>
</osm>)";
    {
        FILE* f = std::fopen("ids_weather_test_lamps.osm", "w");
        std::fputs(osm, f); std::fclose(f);
        const Json m = loadMapFile("ids_weather_test_lamps.osm", D);
        std::remove("ids_weather_test_lamps.osm");
        CHECK(m["street_lights"].size() == 2, "two lamps imported (%zu)", m["street_lights"].size());
        bool allLit = m["roads"].size() > 0;
        for (auto& r : m["roads"].items()) allLit = allLit && r.getBool("lit", false);
        CHECK(allLit, "lit=yes carried to the road strips");
        Terrain tt; tt.load(m);
        const Json& lamp0 = m["street_lights"].items()[0]; double lx = lamp0[0].num(), ly = lamp0[1].num();
        CHECK(tt.streetLights().size() == 2 && tt.lit(lx, ly), "imported lamps light the road");
    }
}

int main() {
    std::printf("IDS weather / time of day tests\n");
    testEnvironmentBasics();
    testWetnessAndClock();
    testGrip();
    testSessionDefaultsAndCommand();
    testScoring();
    testReplayWithLiveChanges();
    testTrafficAdapts();
    testStationProtocol();
    testStreetLights();
    std::printf("%d checks passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
