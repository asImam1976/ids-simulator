// IDS Engine - tests for seasons and river flooding (docs/SEASONS.md): the season/flood settings
// and commands, seasonal surfaces by soil type, the HAND flood model, the drainage layer built from
// OpenStreetMap + SRTM, the new real-data maps (Maiduguri/Ngadda, Gubio, Yenagoa/Epie Creek) and
// the seasonal lessons driven by the reference driver.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "ids/autodriver.h"
#include "ids/environment.h"
#include "ids/roadnet.h"
#include "ids/seasons.h"
#include "ids/session.h"
#include "ids/xml.h"

using namespace ids;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, ...) do { if (cond) { ++g_pass; } else { ++g_fail; std::printf("  FAIL %s:%d: %s  ", __FILE__, __LINE__, #cond); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static const std::string D = IDS_DATA_DIR;

static void testSettings() {
    std::printf("settings: season and flood in the environment and commands\n");
    Season s;
    CHECK(seasonFromName("dry", s) && s == Season::Dry, "dry");
    CHECK(seasonFromName("rainy", s) && s == Season::Rainy && seasonFromName("wet_season", s) && s == Season::Rainy, "rainy");
    CHECK(seasonFromName("none", s) && s == Season::None && !seasonFromName("monsoon", s), "none / unknown");
    CHECK(soilFromName("sand") == Soil::Sand && soilFromName("clay") == Soil::Clay && soilFromName("whatever") == Soil::Laterite, "soils");

    Environment e;
    std::uint64_t h0 = e.hash();
    CHECK(e.apply("season rainy flood 0.6") && e.season == Season::Rainy && std::fabs(e.floodM - 0.6) < 1e-12, "apply season+flood");
    CHECK(!e.isDefault() && e.hash() != h0, "seasons change isDefault and the hash");
    CHECK(e.summary().find("rainy season") != std::string::npos && e.summary().find("flood stage 0.6 m") != std::string::npos, "summary: %s", e.summary().c_str());
    std::string err;
    CHECK(!e.apply("flood 9", &err) && e.floodM == 0.6, "flood out of range rejected (%s)", err.c_str());
    CHECK(!e.apply("season monsoon", &err), "bad season rejected");
    CHECK(e.apply("dry_season") && e.season == Season::Dry && e.floodM == 0, "dry_season preset clears the flood");
    CHECK(e.apply("no_season") && e.isDefault(), "no_season back to default");
    Json j = Json::parse(R"({"season": "rainy", "flood_m": 1.2, "preset": "rain"})");
    Environment f = Environment::fromJson(j);
    CHECK(f.season == Season::Rainy && std::fabs(f.floodM - 1.2) < 1e-12 && f.rain > 0, "lesson environment block");
    Json out = f.toJson();
    CHECK(out["season"].str() == "rainy" && std::fabs(out["flood_m"].num() - 1.2) < 1e-9, "toJson");
}

// A small test map (not a route): a dirt road and a gravel road on flat ground, and a "river"
// drainage line along y = 60 at water level -1.0 m.
static Json testMap(const char* soil) {
    Json m = Json::parse(R"({"name": "season test", "base_surface": "grass", "extent": 200, "ground_height": 0,
      "roads": [
        {"id": "dirt", "surface": "dirt", "points": [[-100, 0, 0, 6], [100, 0, 0, 6]]},
        {"id": "gravel", "surface": "gravel", "points": [[-100, 20, 0, 6], [100, 20, 0, 6]]},
        {"id": "tar", "surface": "asphalt", "points": [[-100, 40, 0, 6], [100, 40, 0, 6]]}],
      "drainage": {"reach_m": 500, "lines": [{"id": "r", "kind": "river", "points": [[-100, 60, -1.0], [0, 60, -1.0], [100, 60, -1.0]]}]}})");
    m["soil"] = soil;
    return m;
}

static void testSurfaces() {
    std::printf("surfaces: what each soil becomes in each season\n");
    Terrain t;
    t.load(testMap("sand"));
    CHECK(t.soil() == Soil::Sand && t.surface(0, 0) == Surface::Dirt, "no season: map surfaces unchanged");
    t.setSeason(Season::Dry);
    CHECK(t.surface(0, 0) == Surface::Sand && t.surface(0, 20) == Surface::Sand && t.surface(0, -50) == Surface::Sand, "sandy soil, dry season: loose sand");
    CHECK(t.surface(0, 40) == Surface::Asphalt, "tar stays tar");
    CHECK(t.rolling(0, 0) > surfaceProps(Surface::Dirt).rolling, "sand rolls heavier than dirt");
    t.setSeason(Season::Rainy);
    CHECK(t.surface(0, 0) == Surface::Sand && t.isWet(0, 0) && !t.isWet(0, 40), "sandy soil, rainy: wet sand, tar dry between showers");
    CHECK(softSoilRolling(Surface::Sand, true, 250) < softSoilRolling(Surface::Sand, false, 250), "wet sand is firmer");

    t.load(testMap("clay"));
    t.setSeason(Season::Rainy);
    CHECK(t.surface(0, 0) == Surface::Mud && t.surface(0, -50) == Surface::Mud && t.surface(0, 20) == Surface::Gravel, "clay, rainy: dirt and open ground to mud, gravel stays");
    CHECK(t.friction(0, 0) < t.friction(0, 40), "mud has less grip than tar");
    t.setSeason(Season::Dry);
    CHECK(t.surface(0, 0) == Surface::Dirt, "clay, dry season: hard dirt");

    t.load(testMap("laterite"));
    t.setSeason(Season::Rainy);
    CHECK(t.surface(0, 0) == Surface::Mud && t.surface(0, -50) == Surface::Grass, "laterite, rainy: dirt to mud, grass stays");
}

static void testHand() {
    std::printf("HAND flood model\n");
    Terrain t;
    t.load(testMap("clay"));
    CHECK(t.hasDrainage() && !t.hasWater(), "drainage loaded, no water without a stage");
    double h = t.hand(0, 0);
    CHECK(std::fabs(h - 1.0) < 0.05, "road at z 0 over a 1 m lower river: HAND %.3f", h);
    CHECK(t.hand(0, -1000) > 1e8, "out of reach: no HAND");
    CHECK(t.waterDepth(0, 0) == 0, "no flood: dry");
    t.setFloodStage(1.5);
    CHECK(t.hasWater() && std::fabs(t.floodDepth(0, 0) - 0.5) < 0.05 && std::fabs(t.waterDepth(0, 0) - 0.5) < 0.05, "stage 1.5 m: 0.5 m of water (%.3f)", t.waterDepth(0, 0));
    CHECK(t.isWet(0, 40) && t.mapWet(0, 0) == false, "flooded tar is wet");
    t.setFloodStage(0.8);
    CHECK(t.waterDepth(0, 0) == 0, "stage below HAND: dry");
}

static void testDrainageLayer() {
    std::printf("drainage layer from OpenStreetMap + SRTM\n");
    // a short stream near central Kaduna (the shipped SRTM tile N10E007)
    auto root = parseXml(R"(<osm version="0.6">
      <node id="1" lat="10.5430" lon="7.4380"/><node id="2" lat="10.5440" lon="7.4400"/><node id="3" lat="10.5450" lon="7.4420"/>
      <node id="4" lat="10.5440" lon="7.4380"/><node id="5" lat="10.5445" lon="7.4385"/>
      <way id="10"><nd ref="1"/><nd ref="2"/><nd ref="3"/><tag k="waterway" v="stream"/><tag k="name" v="Test stream"/></way>
      <way id="11"><nd ref="4"/><nd ref="5"/><tag k="highway" v="residential"/></way></osm>)");
    Json map = Json::parse(R"({"geo": {"geo_reference": "+proj=tmerc +lat_0=10.5444 +lon_0=7.4407 +k=1 +x_0=0 +y_0=0 +ellps=WGS84 +datum=WGS84 +units=m +no_defs", "elevation_offset_m": 600}})");
    const Json d = osmDrainageLayer(*root, map, {D + "/elevation/N10E007.hgt"});
    CHECK(d.has("lines") && d["lines"].size() == 1, "one water feature (roads ignored)");
    if (d.has("lines") && d["lines"].size() == 1) {
        const Json& L = d["lines"][0];
        CHECK(L["kind"].str() == "stream" && L["name"].str() == "Test stream", "kind and name");
        CHECK(L["points"].size() >= 20, "resampled every 25 m: %zu points", L["points"].size());
        double z = L["points"][0][2].num();
        CHECK(z > 0 && z < 60, "water line relative to the elevation offset: %.1f m", z);   // Kaduna ~ 610-640 m
    }
    CHECK(osmDrainageLayer(*root, map, {}).size() == 0, "no SRTM: no layer");
}

static void testRealMaps() {
    std::printf("real-data maps: soils, drainage and flood exposure\n");
    struct M { const char* file; const char* soil; double minShareAt2m; };
    for (const M& m : {M{"borno_maiduguri_ngadda", "sand", 0.05}, M{"borno_gubio", "sand", 0.0}, M{"bayelsa_yenagoa_epie", "clay", 0.2},
                       M{"delta_warri", "clay", 0.2}, M{"rivers_port_harcourt", "clay", 0.02}, M{"borno_monguno", "sand", 0.05}}) {
        const Json map = Json::loadFile(D + "/maps/" + m.file + ".json");
        CHECK(map["soil"].str() == m.soil, "%s soil %s", m.file, map["soil"].str().c_str());
        CHECK(map["drainage"]["lines"].size() > 0, "%s has drainage", m.file);
        auto st = floodExposure(map, {0.5, 1.0, 2.0, 3.0});
        CHECK(st[0].laneShare <= st[1].laneShare && st[1].laneShare <= st[2].laneShare && st[2].laneShare <= st[3].laneShare, "%s exposure grows with the stage", m.file);
        CHECK(st[2].laneShare >= m.minShareAt2m && st[3].laneShare < 0.95, "%s: %.0f%% of lanes under water at 2 m, %.0f%% at 3 m", m.file, st[2].laneShare * 100, st[3].laneShare * 100);
    }
    const Json mai = Json::loadFile(D + "/maps/borno_maiduguri_ngadda.json");
    bool ngadda = false;
    for (auto& l : mai["drainage"]["lines"].items()) if (l.get("name", "").find("Ngadda") != std::string::npos) ngadda = true;
    CHECK(ngadda, "Maiduguri map carries the Ngadda river");
    const Json yen = Json::loadFile(D + "/maps/bayelsa_yenagoa_epie.json");
    bool epie = false;
    for (auto& l : yen["drainage"]["lines"].items()) if (l.get("name", "").find("Epie") != std::string::npos) epie = true;
    CHECK(epie, "Yenagoa map carries Epie Creek");
}

// Drives a lesson with the reference driver; returns the report.
static Json drive(const std::string& lesson, const char* weather = nullptr, long maxTicks = 120000) {
    Session s; std::string err;
    if (!s.load(D + "/lessons/" + lesson + ".json", D, &err)) { std::printf("  load %s: %s\n", lesson.c_str(), err.c_str()); return Json::object(); }
    if (weather) s.command(std::string("weather ") + weather);
    auto legs = AutoDriverPlan::fromLessonJson(Json::loadFile(s.lessonPath)["autodriver"]);
    AutoDriver d; std::size_t leg = 0; d.setPlan(legs[0]);
    long t = 0;
    while (!s.finished() && t < maxTicks) {
        DriverConditions dc = s.driverConditions(0);
        d.setConditions(dc.headlights, dc.fogLights, dc.wipers, dc.maxKph);
        s.tick(d.update(*s.world.vehicles[0], World::kControlDt));
        if (d.done() && leg + 1 < legs.size()) d.setPlan(legs[++leg]);
        ++t;
    }
    return s.assessor.report();
}

static void testSessionAndLessons() {
    std::printf("session: season/flood commands and seasonal lessons\n");
    Session s; std::string err;
    CHECK(s.load(D + "/lessons/route_bayelsa_yenagoa_epie.json", D, &err), "load %s", err.c_str());
    Json r = s.command("season rainy flood 1.0");
    CHECK(r["ok"].boolean() && s.world.terrain.season() == Season::Rainy && std::fabs(s.world.terrain.floodStage() - 1.0) < 1e-12, "season command");
    r = s.command("flood 0");
    CHECK(r["ok"].boolean() && s.world.terrain.floodStage() == 0 && s.world.terrain.season() == Season::Rainy, "flood command keeps the season");
    CHECK(!s.command("season monsoon")["ok"].boolean(), "bad season rejected");

    for (const char* l : {"season_gubio_dry_sand", "season_yenagoa_rainy_flood", "season_maiduguri_ngadda_flood"}) {
        Json rep = drive(l);
        CHECK(rep["passed"].boolean() && rep["finish_reason"].str() == "completed", "%s: reference driver passes (%s, score %.0f)", l, rep["finish_reason"].str().c_str(), rep["score"].num());
    }
}

int main() {
    testSettings();
    testSurfaces();
    testHand();
    testDrainageLayer();
    testRealMaps();
    testSessionAndLessons();
    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
