// IDS Engine - tests for shared sessions (several trainee vehicles in one world), AI traffic and
// pedestrians, interaction scoring, collisions with traffic, deterministic replay and the
// driver-station protocol. All on the shipped Kaduna map (real OpenStreetMap data).
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <thread>
#include <vector>
#include "ids/autodriver.h"
#include "ids/interaction.h"
#include "ids/replay_player.h"
#include "ids/session.h"
#include "ids/station_net.h"

using namespace ids;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, ...) do { if (cond) { ++g_pass; } else { ++g_fail; std::printf("  FAIL %s:%d: %s  ", __FILE__, __LINE__, #cond); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static const std::string D = IDS_DATA_DIR;
static const std::string kShared = D + "/lessons/shared_kaduna_traffic.json";
static const std::string kTraffic = D + "/lessons/traffic_kaduna_unguwar_sarki.json";

// Reference drivers for every slot, slowed by the traffic advisory (as ids_headless --auto does).
struct Drivers {
    std::vector<std::vector<AutoDriverPlan>> legs;
    std::vector<AutoDriver> d;
    std::vector<std::size_t> leg;
    explicit Drivers(const Session& s) {
        int N = s.slots();
        legs.resize(static_cast<std::size_t>(N)); d.resize(static_cast<std::size_t>(N)); leg.assign(static_cast<std::size_t>(N), 0);
        for (int i = 0; i < N; ++i) {
            auto ui = static_cast<std::size_t>(i);
            legs[ui] = AutoDriverPlan::fromLessonJson(Json::loadFile(D + "/lessons/" + s.lessonOf(i).id + ".json")["autodriver"]);
            d[ui].setPlan(legs[ui][0]);
        }
    }
    std::vector<DriverInputs> inputs(Session& s) {
        std::vector<DriverInputs> in(d.size());
        for (std::size_t i = 0; i < d.size(); ++i) {
            bool urgent = false;
            double cap = s.traffic.advisorySpeed(s.world, static_cast<int>(i), d[i].plan().path, d[i].targetIndex(), &urgent);
            d[i].setSpeedCap(cap, urgent);
            in[i] = d[i].update(*s.world.vehicles[i], World::kControlDt);
            if (d[i].done() && leg[i] + 1 < legs[i].size()) d[i].setPlan(legs[i][++leg[i]]);
        }
        return in;
    }
};

static bool hasEvent(const Assessor& a, const std::string& rule, const std::string& text = "") {
    for (auto& e : a.events()) if (e.rule == rule && (text.empty() || e.message.find(text) != std::string::npos)) return true;
    return false;
}

// ---------------------------------------------------------------- lane graph

static void testLaneGraph() {
    Session s;
    std::string err;
    CHECK(s.load(kTraffic, D, &err), "traffic lesson loads (%s)", err.c_str());
    const auto& L = s.traffic.lanes();
    const auto& C = s.traffic.connectors();
    CHECK(L.size() > 50, "lanes from the Kaduna map (%zu)", L.size());
    CHECK(C.size() > 50, "junction connectors (%zu)", C.size());
    CHECK(s.traffic.walkways().size() > 20, "walkways (%zu)", s.traffic.walkways().size());
    int uturn = 0, backwards = 0, badLane = 0;
    std::map<std::pair<std::string, int>, std::pair<int, int>> span;
    for (auto& l : L) {
        auto key = std::make_pair(l.road, l.laneNo < 0 ? -1 : 1);
        int n = std::abs(l.laneNo);
        auto it = span.find(key);
        if (it == span.end()) span[key] = {n, n};
        else { it->second.first = std::min(it->second.first, n); it->second.second = std::max(it->second.second, n); }
    }
    for (auto& c : C) {
        if (std::fabs(c.turn) > deg2rad(120.5)) ++uturn;
        const auto& a = L[static_cast<std::size_t>(c.from)];
        const auto& b = L[static_cast<std::size_t>(c.to)];
        Vec3 d = b.pts.front() - a.pts.back();
        double he = std::atan2(a.pts.back().y - a.pts[a.pts.size() - 2].y, a.pts.back().x - a.pts[a.pts.size() - 2].x);
        if (std::hypot(d.x, d.y) > 2.0 && d.x * std::cos(he) + d.y * std::sin(he) < -0.6) ++backwards;
        auto sp = span[std::make_pair(a.road, a.laneNo < 0 ? -1 : 1)];
        // keep right: right turns only from the outermost lane when an alternative exists
        if (sp.first != sp.second && c.turn < -deg2rad(35) && std::abs(a.laneNo) != sp.second && a.succ.size() > 1) ++badLane;
    }
    CHECK(uturn == 0, "no U-turn connectors (%d)", uturn);
    CHECK(backwards == 0, "no connector doubles back (%d)", backwards);
    CHECK(badLane == 0, "right turns from the right-hand lane only (%d)", badLane);
    int withLine = 0, conflicted = 0;
    for (auto& l : L) withLine += l.stopBack > 0.4;
    for (auto& c : C) conflicted += !c.conflicts.empty();
    CHECK(conflicted > 10 && withLine > 10, "junction conflicts (%d) and give-way lines (%d)", conflicted, withLine);
}

// ---------------------------------------------------------------- traffic on its own

static void testTrafficFlow() {
    // 120 s of traffic around a parked trainee: vehicles keep moving, never overlap, stay on lanes
    Session s;
    CHECK(s.load(kTraffic, D), "load");
    std::vector<DriverInputs> parked(1); parked[0].handbrake = 1;
    double sumV = 0; int nV = 0, overlaps = 0, crashed = 0;
    std::uint64_t h60 = 0;
    for (int k = 0; k < 12000; ++k) {
        s.tickAll(parked);
        if (k == 6000) h60 = s.stateHash();
        if (k % 100 == 0) {
            const auto& cars = s.traffic.vehicles();
            for (std::size_t i = 0; i < cars.size(); ++i) {
                if (!cars[i].active) continue;
                sumV += cars[i].speed; ++nV; crashed += cars[i].crashed;
                for (std::size_t j = i + 1; j < cars.size(); ++j) {
                    if (!cars[j].active) continue;
                    double dx = cars[i].pos.x - cars[j].pos.x, dy = cars[i].pos.y - cars[j].pos.y;
                    if (std::hypot(dx, dy) < 0.5 * (cars[i].width + cars[j].width) * 0.8) ++overlaps;
                }
            }
        }
    }
    double meanKph = nV ? sumV / nV * 3.6 : 0;
    CHECK(nV > 1000, "traffic present (%d samples)", nV);
    CHECK(meanKph > 20, "traffic flows: mean speed %.1f km/h", meanKph);
    CHECK(overlaps == 0, "no overlapping AI vehicles (%d)", overlaps);
    CHECK(crashed == 0, "no AI crashes (%d)", crashed);
    int peds = 0, crossing = 0;
    for (auto& p : s.traffic.pedestrians()) { peds += p.active; crossing += p.active && p.state == Pedestrian::State::Cross; }
    CHECK(peds > 10, "pedestrians walking (%d)", peds);
    // same seed, same world
    Session s2;
    s2.load(kTraffic, D);
    for (int k = 0; k <= 6000; ++k) s2.tickAll(parked);
    // s ticked k = 0..6000 before hashing at k == 6000 (6001 ticks with the check after the tick)
    CHECK(s2.stateHash() == h60, "traffic is deterministic (same seed, same state)");
}

// ---------------------------------------------------------------- shared session

static void testSharedSession() {
    Session s;
    std::string err;
    CHECK(s.load(kShared, D, &err), "shared lesson loads (%s)", err.c_str());
    CHECK(s.shared && s.slots() == 4, "four driver slots (%d)", s.slots());
    CHECK(s.traffic.enabled(), "traffic enabled");
    Json info = s.command("@2 info");
    CHECK(info["slot"].num() == 2 && info["slots"].num() == 4 && info["slot_label"].str() == "Station 3", "info for slot 2");
    CHECK(info["lesson"].str() == s.lessonOf(2).id, "slot 2 lesson %s", info["lesson"].str().c_str());
    Json tr = s.command("traffic");
    CHECK(tr["trainees"].size() == 4 && tr["vehicles"].size() > 10, "traffic command lists trainees and AI vehicles");
    // an instructor command for one slot only
    CHECK(s.command("@1 trainee NA/777 Pte Musa")["ok"].boolean() && s.traineeIdOf(1) == "NA/777" && s.traineeId.empty(), "trainee tag per slot");

    Drivers drv(s);
    int collisions = 0;
    while (!s.finished() && s.world.time() < 400) s.tickAll(drv.inputs(s));
    for (int i = 0; i < s.slots(); ++i) {
        const Assessor& a = s.assessorOf(i);
        collisions += hasEvent(a, "collision");
        CHECK(a.finished(), "slot %d finished", i);
        CHECK(a.passed(), "slot %d reference drive passes (score %.0f)", i, a.score());
        Json rep = a.report();
        CHECK(rep["metrics"].has("min_headway_s") || rep["metrics"].has("time_too_close_s"), "slot %d report has interaction metrics", i);
    }
    CHECK(collisions == 0, "no collisions in the shared reference drive (%d)", collisions);
    CHECK(s.world.time() < 400, "every driver completes (%.0f s)", s.world.time());

    // replay of one slot's recording re-simulates the whole shared world bit for bit
    Json rec = s.recording(3);
    CHECK(rec["slot"].num() == 3 && rec.has("driver_inputs") && rec["drivers"].size() == 4, "recording has every slot's inputs");
    ReplayPlayer p;
    CHECK(p.load(rec, D, &err), "replay loads (%s)", err.c_str());
    while (!p.done()) p.step(2000);
    CHECK(p.hashMatches(), "shared replay reproduces the final state hash");
    CHECK(std::fabs(p.report()["score"].num() - s.assessorOf(3).score()) < 1e-9, "replayed slot score matches");
}

// ---------------------------------------------------------------- interaction scoring

static void testFollowingAndGiveWay() {
    // A Hilux on the Kaduna route with a (scripted) vehicle 6 m ahead at its own speed: too close
    // above 25 km/h for 3 s -> following_distance penalty.
    Session s;
    CHECK(s.load(D + "/lessons/route_kaduna_unguwar_sarki.json", D), "route lesson");
    auto legs = AutoDriverPlan::fromLessonJson(Json::loadFile(s.lessonPath)["autodriver"]);
    AutoDriver d; d.setPlan(legs[0]);
    TrafficSystem ts;
    InteractionAssessor ia; ia.begin(InteractionRules{}, 0);
    bool sawLeader = false;
    for (int k = 0; k < 6000 && !hasEvent(s.assessor, "following_distance"); ++k) {
        s.tick(d.update(*s.world.vehicles[0], World::kControlDt));
        const Vehicle& v = *s.world.vehicles[0];
        double yaw = std::atan2(v.frame().c0.y, v.frame().c0.x);
        TrafficVehicle c; TrafficSystem::setKind(c, 0);
        c.id = 1; c.active = true; c.yaw = yaw; c.speed = std::max(0.0, v.telemetry().forwardSpeed);
        double ahead = 6.0 + 0.5 * (v.profile().length + c.length);
        c.pos = v.position() + Vec3{std::cos(yaw), std::sin(yaw), 0} * ahead;
        ts.setRemote({c}, {});
        double gap, ls; std::string who;
        if (InteractionAssessor::leader(s.world, ts, 0, gap, ls, who)) sawLeader = sawLeader || (std::fabs(gap - 6.0) < 0.5 && who == "traffic vehicle 1");
        ia.update(s.world, ts, {}, s.assessor);
    }
    CHECK(sawLeader, "vehicle ahead found in our lane at the right gap");
    CHECK(hasEvent(s.assessor, "following_distance"), "following too close is scored");
    // a junction conflict reported by the traffic system is a give-way fault for that trainee
    TrafficNotice n; n.time = s.world.time(); n.trainee = 0; n.type = "junction_conflict"; n.entity = 7; n.value = 6.5;
    ia.update(s.world, ts, {n}, s.assessor);
    CHECK(hasEvent(s.assessor, "give_way", "traffic vehicle 7"), "give-way fault scored");
    TrafficNotice other = n; other.trainee = 1;
    std::size_t before = s.assessor.events().size();
    ia.update(s.world, ts, {other}, s.assessor);
    CHECK(s.assessor.events().size() == before, "notices for another trainee are ignored");
}

static void testCollisionWithTraffic() {
    // A stopped traffic vehicle on the route ahead (reference driver without traffic advice runs
    // into it) -> collision event naming the traffic vehicle; a pedestrian likewise.
    for (int ped = 0; ped < 2; ++ped) {
        Session s;
        s.load(D + "/lessons/route_kaduna_unguwar_sarki.json", D);
        auto legs = AutoDriverPlan::fromLessonJson(Json::loadFile(s.lessonPath)["autodriver"]);
        AutoDriver d; d.setPlan(legs[0]);
        const auto& path = legs[0].path;
        // 60 m along the route
        double along = 0; Vec3 at = path[0]; double hd = 0;
        for (std::size_t i = 1; i < path.size(); ++i) {
            double l = std::hypot(path[i].x - path[i - 1].x, path[i].y - path[i - 1].y);
            if (along + l >= 60) { at = path[i]; hd = std::atan2(path[i].y - path[i - 1].y, path[i].x - path[i - 1].x); break; }
            along += l;
        }
        DynamicBody b;
        b.id = 5; b.pedestrian = ped == 1;
        b.center = {at.x, at.y, s.world.terrain.height(at.x, at.y)}; b.heading = hd;
        if (ped) { b.length = b.width = 0.55; b.height = 1.75; b.mass = 75; }
        else { b.length = 4.5; b.width = 1.8; b.height = 1.45; b.mass = 1300; }
        s.world.dynamics.push_back(b);
        bool hit = false;
        for (int k = 0; k < 4000 && !hit; ++k) {
            s.tick(d.update(*s.world.vehicles[0], World::kControlDt));
            hit = hasEvent(s.assessor, "collision", ped ? "pedestrian 5" : "traffic vehicle 5");
        }
        CHECK(hit, "collision with a %s is scored", ped ? "pedestrian" : "traffic vehicle");
        CHECK(s.world.dynamics[0].hitBy == 0, "the body records which vehicle hit it");
        bool critical = false;
        for (auto& e : s.assessor.events()) critical = critical || (e.rule == "collision" && e.critical);
        CHECK(critical && !s.assessor.passed(), "the collision is a critical error (lesson fails)");
    }
}

// ---------------------------------------------------------------- driver-station protocol

static void testStationProtocol() {
    const int base = 19310;
    Session host;
    CHECK(host.load(kShared, D), "host loads the shared lesson");
    CHECK(host.enableInstructorPort(base), "host ports %d..%d", base, base + 3);
    Session mirror;
    CHECK(mirror.load(kShared, D), "station loads the same lesson to draw it");
    StationClient st;
    CHECK(st.connect("127.0.0.1", base + 2), "station socket");
    // join: the host answers from pollNetwork; the client request blocks, so serve from a thread
    bool stop = false;
    std::thread serve([&] { while (!stop) { host.pollNetwork(); std::this_thread::sleep_for(std::chrono::milliseconds(2)); } });
    Json j = st.request("join", 2.0);
    stop = true; serve.join();
    CHECK(j["ok"].boolean() && j["lesson_id"].str() == "shared_kaduna_traffic" && j["slot"].num() == 2, "join reply names the shared lesson and slot");
    // A second station on the same slot is refused.
    StationClient st2;
    st2.connect("127.0.0.1", base + 2);
    stop = false;
    std::thread serve2([&] { while (!stop) { host.pollNetwork(); std::this_thread::sleep_for(std::chrono::milliseconds(2)); } });
    Json j2 = st2.request("join", 2.0);
    stop = true; serve2.join();
    CHECK(!j2["ok"].boolean(), "slot already taken is refused");

    Drivers drv(host);
    DriverInputs mine; mine.ignition = true; mine.seatbelt = true; mine.handbrake = 1; mine.gear = 0; mine.steeringWheelDeg = 37;
    bool usedStation = false, mirrored = false;
    double maxErr = 0;
    for (int k = 0; k < 300; ++k) {
        st.sendInputs(mine);
        std::this_thread::sleep_for(std::chrono::microseconds(300));
        host.pollNetwork();
        auto ins = drv.inputs(host);
        DriverInputs si;
        if (host.stationInput(2, si)) { ins[2] = si; usedStation = true; }
        host.tickAll(ins);
        host.pollNetwork();
        std::this_thread::sleep_for(std::chrono::microseconds(300));
        if (st.poll(mirror)) mirrored = true;
    }
    for (int t = 0; t < 20; ++t) { std::this_thread::sleep_for(std::chrono::milliseconds(2)); st.poll(mirror); }
    CHECK(usedStation, "host applies the station's inputs to slot 2");
    CHECK(std::fabs(host.lastInputsOf(2).steeringWheelDeg - 37) < 1e-3, "steering from the station (%.2f)", host.lastInputsOf(2).steeringWheelDeg);
    CHECK(mirrored && st.connected(), "station receives world snapshots");
    for (int i = 0; i < 4; ++i) {
        Vec3 a = host.world.vehicles[static_cast<std::size_t>(i)]->position(), b = mirror.world.vehicles[static_cast<std::size_t>(i)]->position();
        maxErr = std::max(maxErr, std::hypot(a.x - b.x, a.y - b.y));
    }
    CHECK(maxErr < 0.5, "mirrored trainee vehicles follow the host (%.3f m)", maxErr);
    int hostCars = 0; for (auto& c : host.traffic.vehicles()) hostCars += c.active;
    int mirCars = 0; for (auto& c : mirror.traffic.vehicles()) mirCars += c.active;
    CHECK(hostCars == mirCars && mirCars > 10, "mirrored traffic (%d vs %d)", mirCars, hostCars);
    CHECK(st.slotStatus().size() == 4, "status for every slot");
    // the recording keeps the station's inputs, so the replay is exact whatever the network did
    Json rec = host.recording(2);
    ReplayPlayer p; std::string err;
    CHECK(p.load(rec, D, &err), "replay of the networked session (%s)", err.c_str());
    while (!p.done()) p.step(2000);
    CHECK(p.hashMatches(), "networked shared session replays exactly");
    // the station goes quiet -> input fault (controlled stop) after 0.5 s of host network time
    for (int k = 0; k < 80; ++k) { host.pollNetwork(); host.tickAll(drv.inputs(host)); }
    CHECK(host.inputFaultOf(2), "lost station -> input fault on its slot");
}

int main() {
    std::printf("IDS traffic / shared-session tests\n");
    testLaneGraph();
    testTrafficFlow();
    testFollowingAndGiveWay();
    testCollisionWithTraffic();
    testSharedSession();
    testStationProtocol();
    std::printf("%d checks passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
