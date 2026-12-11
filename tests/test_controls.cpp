// IDS Engine - tests for traffic signals and signs: OSM and OpenDRIVE import, map controls,
// signal timing, red-light / amber / STOP-sign scoring, the reference driver's compliance, AI
// traffic obeying signals and STOP signs, the instructor signal override, and Road Studio editing.
// Runs on a small synthetic test fixture (tests/roadnet/signals_test.osm), not on real map data.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>
#include "ids/autodriver.h"
#include "ids/controls.h"
#include "ids/roadedit.h"
#include "ids/roadnet.h"
#include "ids/session.h"

using namespace ids;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, ...) do { if (cond) { ++g_pass; } else { ++g_fail; std::printf("  FAIL %s:%d: %s  ", __FILE__, __LINE__, #cond); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static const std::string D = IDS_DATA_DIR;
static const std::string T = std::string(IDS_TEST_DIR) + "/roadnet";
static const std::string kOsm = T + "/signals_test.osm";

static std::string tmpDir() {
    auto p = std::filesystem::temp_directory_path() / "ids_controls_tests";
    std::filesystem::create_directories(p);
    return p.string();
}

static Json loadMap() {
    RoadImportOptions ro; ro.defaults = loadRoadDefaults(D);
    OsmImportOptions oo; oo.defaults = ro.defaults;
    return roadNetworkToMap(osmToOpenDrive(*loadXmlFile(kOsm), oo), ro);
}

static std::map<std::string, int> kinds(const Json& map) {
    std::map<std::string, int> k;
    for (auto& c : map["controls"].items()) k[c.get("kind", "")]++;
    return k;
}

// ---------------------------------------------------------------- import

static void testImport() {
    OsmImportOptions oo; oo.defaults = loadRoadDefaults(D);
    odr::Network net = osmToOpenDrive(*loadXmlFile(kOsm), oo);
    std::map<std::string, int> k;
    for (auto& r : net.roads) for (auto& g : r.signals) k[odr::signalKind(g)]++;
    CHECK(k["signal"] == 4, "four signal heads at the crossroads (%d)", k["signal"]);
    CHECK(k["stop"] == 1, "one STOP sign (%d)", k["stop"]);
    CHECK(k["ped_crossing"] == 1, "one zebra crossing (%d)", k["ped_crossing"]);
    CHECK(k["speed_limit"] == 1, "one speed-limit sign (%d)", k["speed_limit"]);
    CHECK(net.controllers.size() == 1 && net.controllers[0].signalIds.size() == 4, "one signal controller with 4 heads");
    for (auto& r : net.roads) for (auto& g : r.signals)
        CHECK(g.source.find("OSM node") == 0, "provenance kept (%s)", g.source.c_str());

    RoadImportOptions ro; ro.defaults = oo.defaults;
    Json map = roadNetworkToMap(net, ro);
    auto mk = kinds(map);
    CHECK(mk["signal"] == 4 && mk["stop"] == 1 && mk["ped_crossing"] == 1 && mk["speed_limit"] == 1, "map controls (%d/%d/%d/%d)",
          mk["signal"], mk["stop"], mk["ped_crossing"], mk["speed_limit"]);
    CHECK(map["signal_groups"].size() == 1, "one signal group");
    int ph[2] = {0, 0};
    for (auto& c : map["controls"].items()) if (c.get("kind", "") == "signal") ph[static_cast<int>(c.get("phase", 0.0)) & 1]++;
    CHECK(ph[0] == 2 && ph[1] == 2, "opposite approaches share a phase (%d/%d)", ph[0], ph[1]);
    // every control has stop lines on real lanes, and the stop line sits before the junction
    std::map<std::string, bool> laneIds;
    for (auto& l : map["lanes"].items()) laneIds[l.get("id", "")] = true;
    bool linesOk = true;
    for (auto& c : map["controls"].items()) {
        if (c["lines"].size() == 0) linesOk = false;
        for (auto& ln : c["lines"].items()) if (!laneIds.count(ln.get("lane", ""))) linesOk = false;
    }
    CHECK(linesOk, "control lines reference map lanes");
    for (auto& c : map["controls"].items()) {
        if (c.get("kind", "") != "signal") continue;
        double mx = 0.5 * (c["lines"][0]["a"][0].num() + c["lines"][0]["b"][0].num()), my = 0.5 * (c["lines"][0]["a"][1].num() + c["lines"][0]["b"][1].num());
        double d = std::hypot(mx, my);
        CHECK(d > 4.5 && d < 9, "signal stop line clear of the junction (%.1f m from the centre)", d);
    }
    // the speed-limit sign sets its lane's limit; the opposite lane keeps the road's
    int lim30 = 0;
    for (auto& l : map["lanes"].items()) if (std::fabs(l.get("speed_limit_kph", 0.0) - 30) < 0.01) ++lim30;
    CHECK(lim30 == 1, "speed-limit sign applied to one lane (%d)", lim30);

    // OpenDRIVE round trip keeps signals and controllers
    odr::Network back = odr::parse(*parseXml(odr::toXodr(net)));
    int n0 = 0, n1 = 0;
    for (auto& r : net.roads) n0 += static_cast<int>(r.signals.size());
    for (auto& r : back.roads) n1 += static_cast<int>(r.signals.size());
    CHECK(n0 == n1 && back.controllers.size() == 1 && back.controllers[0].signalIds.size() == 4, "OpenDRIVE signals round trip (%d/%d)", n0, n1);
    Json map2 = roadNetworkToMap(back, ro);
    CHECK(map2["controls"].size() == map["controls"].size(), "map from re-read OpenDRIVE has the same controls");
    bool src = true;
    for (auto& r : back.roads) for (auto& g : r.signals) if (g.source.empty()) src = false;
    CHECK(src, "signal provenance survives OpenDRIVE");
}

// ---------------------------------------------------------------- timing

static void testTiming() {
    Terrain t; t.load(loadMap());
    const TrafficControls& tc = t.controls();
    CHECK(tc.count(ControlKind::Signal) == 4, "terrain loads the signals");
    std::vector<int> sig;
    for (std::size_t i = 0; i < tc.controls().size(); ++i) if (tc.controls()[i].kind == ControlKind::Signal) sig.push_back(static_cast<int>(i));
    bool conflict = false; std::vector<int> green(sig.size(), 0), red(sig.size(), 0);
    double amberRun = 0, maxAmber = 0;
    for (double tt = 0; tt < 240; tt += 0.1) {
        for (std::size_t a = 0; a < sig.size(); ++a) {
            Aspect A = tc.aspect(sig[a], tt);
            green[a] += A == Aspect::Green; red[a] += A == Aspect::Red;
            for (std::size_t b = a + 1; b < sig.size(); ++b) {
                if (tc.controls()[static_cast<std::size_t>(sig[a])].phase == tc.controls()[static_cast<std::size_t>(sig[b])].phase) continue;
                Aspect B = tc.aspect(sig[b], tt);
                if (A != Aspect::Red && B != Aspect::Red) conflict = true;
            }
        }
        if (tc.aspect(sig[0], tt) == Aspect::Amber) { amberRun += 0.1; maxAmber = std::max(maxAmber, amberRun); } else amberRun = 0;
    }
    CHECK(!conflict, "crossing approaches are never open together");
    bool all = true;
    for (std::size_t a = 0; a < sig.size(); ++a) if (!green[a] || !red[a]) all = false;
    CHECK(all, "every head shows green and red");
    CHECK(std::fabs(maxAmber - 3.0) < 0.25, "amber lasts 3 s (%.1f)", maxAmber);
    CHECK(tc.timeToChange(sig[0], 1.0) > 0 && tc.aspectElapsed(sig[0], 1.0) >= 0, "time to change");
}

// ---------------------------------------------------------------- scoring and the reference driver

static std::string writeLesson(const std::string& name, const std::vector<Vec3>& path, double heading, double cruise, const std::string& extra = "") {
    std::string p = tmpDir() + "/" + name + ".json";
    std::ofstream f(p);
    char head[512];
    std::snprintf(head, sizeof head,
                  "{\"id\":\"%s\",\"title\":\"%s\",\"map\":\"%s\",\"vehicle\":\"vehicles/toyota_hilux.json\","
                  "\"start\":{\"position\":[%.3f,%.3f],\"heading_deg\":%.3f,\"engine_running\":true},\"time_limit_s\":240,",
                  name.c_str(), name.c_str(), kOsm.c_str(), path[0].x, path[0].y, heading);
    f << head << extra << "\"rules\":[],\"autodriver\":[{\"cruise_kph\":" << cruise << ",\"path\":[";
    for (std::size_t i = 0; i < path.size(); ++i) f << (i ? "," : "") << "[" << path[i].x << "," << path[i].y << "]";
    f << "],\"stop_at_end\":true}]}";
    return p;
}

struct RunResult { bool red = false, amber = false, stopSign = false, stoppedBeforeLine = false; double maxProgress = -1e9; std::string msg; };

// Drives the lesson's reference driver; `obey` applies the session's advisory speed (signals,
// STOP signs). The driver holds still for `delay` seconds first. `axis` 0 = progress along +x, 1 = +y.
static RunResult run(const std::string& lesson, bool obey, double delay, int axis, double lineAt, double seconds = 0) {
    if (seconds <= 0) seconds = delay + 110;
    RunResult rr;
    Session s; std::string err;
    if (!s.load(lesson, D, &err)) { std::printf("  load failed: %s\n", err.c_str()); return rr; }
    AutoDriver d; d.setPlan(AutoDriverPlan::fromLessonJson(Json::loadFile(lesson)["autodriver"])[0]);
    int ticks = static_cast<int>(seconds * 100);
    for (int i = 0; i < ticks && !s.finished(); ++i) {
        DriverInputs in;
        if (i < delay * 100) { in.brake = 1; in.handbrake = 1; in.ignition = true; }
        else {
            if (obey) { bool u = false; d.setSpeedCap(s.advisorySpeed(0, d.plan().path, d.targetIndex(), &u), u); }
            in = d.update(*s.world.vehicles[0], World::kControlDt);
        }
        s.tick(in);
        const Vehicle& v = *s.world.vehicles[0];
        double prog = axis == 0 ? v.position().x : v.position().y;
        double front = prog + 0.5 * v.profile().length;
        rr.maxProgress = std::max(rr.maxProgress, prog);
        if (i > delay * 100 + 300 && front > lineAt - 6 && front < lineAt + 0.3 && v.telemetry().forwardSpeed < 0.2) rr.stoppedBeforeLine = true;
    }
    for (auto& e : s.assessor.events()) {
        if (e.rule == "red_light") { rr.red = true; rr.msg = e.message; }
        if (e.rule == "amber_light") rr.amber = true;
        if (e.rule == "stop_sign") { rr.stopSign = true; rr.msg = e.message; }
    }
    return rr;
}

static void testSignalsScoring() {
    // eastbound along Signal Avenue through the signalised crossroads (stop line near x = -6)
    std::vector<Vec3> path = {{-250, -1.75, 0}, {-150, -1.75, 0}, {-50, -1.75, 0}, {50, -1.75, 0}, {120, -1.75, 0}};
    std::string obeyL = writeLesson("ctl_signal", path, 0, 40);
    int redRuns = 0, ignored = 0, waited = 0, through = 0;
    for (double delay = 0; delay < 60; delay += 7.5) {
        RunResult a = run(obeyL, false, delay, 0, -6.0);
        if (a.red) { ++redRuns; if (redRuns == 1) CHECK(a.msg.find("red traffic light") != std::string::npos, "red-light message (%s)", a.msg.c_str()); }
        RunResult b = run(obeyL, true, delay, 0, -6.0);
        if (b.red || b.amber || b.maxProgress <= 60) std::printf("  delay %.1f: red %d amber %d progress %.1f %s\n", delay, b.red, b.amber, b.maxProgress, b.msg.c_str());
        if (b.red || b.amber) ++ignored;
        if (b.stoppedBeforeLine) ++waited;
        if (b.maxProgress > 60) ++through;
    }
    CHECK(redRuns > 0, "a driver ignoring the lights is scored for red-light running (%d runs)", redRuns);
    CHECK(ignored == 0, "the reference driver obeys the lights (%d faults)", ignored);
    CHECK(waited > 0, "the reference driver waited at a red light (%d runs)", waited);
    CHECK(through == 8, "the reference driver always gets through the junction (%d of 8)", through);

    // instructor override: signals dark -> no red-light scoring
    Session s; std::string err;
    CHECK(s.load(obeyL, D, &err), "lesson loads (%s)", err.c_str());
    s.command("signals off");
    int sig = -1;
    for (std::size_t i = 0; i < s.world.terrain.controls().controls().size(); ++i) if (s.world.terrain.controls().controls()[i].kind == ControlKind::Signal) sig = static_cast<int>(i);
    CHECK(sig >= 0 && s.world.terrain.controls().aspect(sig, 30) == Aspect::Dark, "signals off command");
    s.command("signals flashing");
    CHECK(s.world.terrain.controls().aspect(sig, 30) == Aspect::FlashingAmber, "flashing amber command");
    Json rep = s.command("signals nonsense");
    CHECK(!rep["ok"].boolean(), "bad signals mode rejected");
}

static void testStopSign() {
    // northbound up Stop Lane, across Signal Avenue into Entry Lane (stop line near y = -13)
    std::vector<Vec3> path = {{201.9, -150, 0}, {201.9, -100, 0}, {201.9, -40, 0}, {201.9, 20, 0}, {201.9, 80, 0}};
    std::string L = writeLesson("ctl_stop", path, 90, 25);
    RunResult a = run(L, false, 0, 1, -13.0);
    CHECK(a.stopSign, "rolling through the STOP sign is scored");
    CHECK(a.msg.find("complete stop") != std::string::npos, "STOP message (%s)", a.msg.c_str());
    RunResult b = run(L, true, 0, 1, -13.0);
    CHECK(!b.stopSign, "the reference driver stops at the STOP sign (%s)", b.msg.c_str());
    CHECK(b.stoppedBeforeLine, "it stopped at the line");
    CHECK(b.maxProgress > 40, "and then carried on (%.1f)", b.maxProgress);
}

// ---------------------------------------------------------------- AI traffic

static void testTraffic() {
    std::vector<Vec3> path = {{-250, -25, 0}, {-200, -25, 0}};   // parked on the verge
    std::string L = writeLesson("ctl_traffic", path, 0, 20, "\"traffic\":{\"seed\":5,\"vehicles\":20,\"pedestrians\":0,\"active_radius_m\":900,\"initial_min_distance_m\":15},");
    Session s; std::string err;
    CHECK(s.load(L, D, &err), "traffic lesson loads (%s)", err.c_str());
    CHECK(s.traffic.enabled(), "traffic runs on the test map");
    const auto& lanes = s.traffic.lanes();
    int bound = 0;
    for (auto& l : lanes) bound += static_cast<int>(l.ctl.size());
    CHECK(bound >= 5, "controls bound to the lane graph (%d)", bound);
    const TrafficControls& tc = s.world.terrain.controls();
    struct Prev { bool valid = false; int lane = -1; double s = 0; bool conn = false; double minSpeedNear = 1e9; };
    std::vector<Prev> prev(s.traffic.vehicles().size());
    int redViolations = 0, greenCrossings = 0, waitsAtRed = 0, stopCrossings = 0, stopViolations = 0;
    DriverInputs park; park.brake = 1; park.handbrake = 1;
    for (int i = 0; i < 240 * 100; ++i) {
        s.tick(park);
        double t = s.world.time();
        const auto& cars = s.traffic.vehicles();
        for (std::size_t k = 0; k < cars.size(); ++k) {
            const auto& c = cars[k];
            Prev& p = prev[k];
            if (!c.active) { p = Prev{}; continue; }
            if (!c.inConnector && c.lane >= 0) {
                for (auto& lc : lanes[static_cast<std::size_t>(c.lane)].ctl) {
                    double front = c.s + 0.5 * c.length, g = lc.s - front;
                    bool sig = lc.kind == static_cast<int>(ControlKind::Signal);
                    if (g > -0.5 && g < 8) {
                        if (sig && tc.aspect(lc.control, t) == Aspect::Red && c.speed < 0.05 && i % 100 == 0) ++waitsAtRed;
                        if (!sig) p.minSpeedNear = std::min(p.minSpeedNear, c.speed);
                    }
                    if (p.valid && !p.conn && p.lane == c.lane) {
                        double pf = p.s + 0.5 * c.length;
                        if (pf < lc.s && front >= lc.s) {
                            if (sig) {
                                Aspect a = tc.aspect(lc.control, t);
                                if (a == Aspect::Red && pf < lc.s - 0.3) ++redViolations; else ++greenCrossings;
                            } else {
                                ++stopCrossings;
                                if (p.minSpeedNear > 0.35) ++stopViolations;
                            }
                        }
                    }
                }
            }
            bool sameLane = p.valid && p.lane == c.lane && !c.inConnector;
            double keepMin = sameLane ? p.minSpeedNear : 1e9;
            p.valid = true; p.lane = c.lane; p.s = c.s; p.conn = c.inConnector; p.minSpeedNear = keepMin;
        }
    }
    std::printf("  AI traffic: %d crossings on green/amber, %d red violations, %d wait samples at red, %d STOP crossings (%d without stopping)\n",
                greenCrossings, redViolations, waitsAtRed, stopCrossings, stopViolations);
    CHECK(greenCrossings > 10, "AI traffic flows through the signals (%d)", greenCrossings);
    CHECK(redViolations == 0, "AI traffic never runs a red light (%d)", redViolations);
    CHECK(waitsAtRed > 10, "AI traffic waits at red (%d)", waitsAtRed);
    CHECK(stopViolations == 0, "AI traffic stops at STOP signs (%d of %d)", stopViolations, stopCrossings);
    Json tr = s.command("traffic");
    CHECK(tr["signals"].size() == 4, "instructor map gets the signal heads (%zu)", tr["signals"].size());
}

// ---------------------------------------------------------------- Road Studio

static void testRoadStudio() {
    RoadDoc doc; std::string err;
    CHECK(doc.load(T + "/grid_test.osm", &err), "fixture loads (%s)", err.c_str());
    CHECK(doc.controlNodes().empty(), "no controls to begin with");
    Vec3 j = doc.nodeXY(2);
    long long a = doc.addControl(j + Vec3{1, 1, 0}, {{"highway", "traffic_signals"}, {"ids:source", "Road Studio"}});
    CHECK(a == 2, "signal snapped onto the junction node (%lld)", a);
    Vec3 p1 = doc.nodeXY(1);
    Vec3 mid = (p1 + j) * 0.5;
    long long b = doc.addControl(mid + Vec3{0, 2, 0}, {{"highway", "stop"}, {"direction", "forward"}});
    CHECK(b < 0, "STOP sign on a new node inserted into the road (%lld)", b);
    CHECK(doc.addControl({5000, 5000, 0}, {{"highway", "stop"}}) == 0, "no road near: refused");
    double h; bool jn;
    CHECK(doc.nodeInfo(b, h, jn) && !jn && std::fabs(h) < 0.1, "node heading along the road (%.2f)", h);
    std::string path = tmpDir() + "/studio_controls.osm";
    CHECK(doc.save(path, &err), "save");
    RoadDoc back;
    CHECK(back.load(path, &err), "reload");
    CHECK(back.controlNodes().size() == 2, "controls survive save and load (%zu)", back.controlNodes().size());
    StudioBuild sb = buildStudioMap(back, D, "studio_controls_test", false);
    CHECK(sb.ok, "map builds (%s)", sb.error.c_str());
    auto k = kinds(sb.map);
    CHECK(k["signal"] >= 3 && k["stop"] == 1, "built map has the placed controls (%d signals, %d stop)", k["signal"], k["stop"]);
    CHECK(back.controlAt(back.nodeXY(b).x + 1, back.nodeXY(b).y) == b, "control picked by position");
    CHECK(back.removeControl(b) && back.controlNodes().size() == 1, "control removed");
}

int main() {
    std::printf("IDS traffic signals and signs tests\n");
    testImport();
    testTiming();
    testSignalsScoring();
    testStopSign();
    testTraffic();
    testRoadStudio();
    std::printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
