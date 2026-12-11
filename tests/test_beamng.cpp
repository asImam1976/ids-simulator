// IDS Engine - tests for the optional BeamNG.tech bridge, against a mock BeamNG.tech server that
// speaks the same wire protocol (4-byte big-endian length + MessagePack, "_id" request ids, one
// game socket plus one socket per vehicle). No BeamNG.tech is needed or used.
#include <atomic>
#include <cmath>
#include <cstdio>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "ids/autodriver.h"
#include "ids/beamng.h"
#include "ids/msgpack.h"
#include "ids/net.h"
#include "ids/session.h"

using namespace ids;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, ...) do { if (cond) { ++g_pass; } else { ++g_fail; std::printf("  FAIL %s:%d: %s  ", __FILE__, __LINE__, #cond); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static const std::string kData = IDS_DATA_DIR;

// ------------------------------------------------------------------------------------------------
// mock BeamNG.tech: a kinematic vehicle per spawned name, enough to close the loop with IDS

struct MockVehicle {
    std::string vid, model;
    double x = 0, y = 0, z = 0, yaw = 0, speed = 0;
    double steering = 0, throttle = 0, brake = 0, clutch = 0, park = 0;
    int gear = 0;
    bool running = true;
    double damage = 0;
    int controls = 0, lights = 0, deflated = -1;
    bool leftSignal = false;
    // inputs "the trainee gives in BeamNG" (input_source = beamng)
    bool traineeDrives = false;
    double tThrottle = 0, tBrake = 0, tSteer = 0;
    void physics(double dt) {
        double a = 0;
        double thr = traineeDrives ? tThrottle : throttle, brk = traineeDrives ? tBrake : brake, st = traineeDrives ? tSteer : steering;
        if (gear != 0 && clutch < 0.5 && running) a = (gear > 0 ? 4.0 : -4.0) * thr;
        double decel = brk * 9.0 + park * 6.0 + 0.2;
        speed += a * dt;
        if (speed > 0) speed = std::max(0.0, speed - decel * dt);
        else if (speed < 0) speed = std::min(0.0, speed + decel * dt);
        double road = -st * 0.6;   // BeamNG steering + = right
        yaw += speed * std::tan(road) / 3.0 * dt;
        x += speed * std::cos(yaw) * dt;
        y += speed * std::sin(yaw) * dt;
    }
};

class MockBeamng {
public:
    std::string protocol = "v1.27";
    std::atomic<int> steps{0}, spawns{0}, teleports{0}, pauses{0}, deterministic{0};
    std::mutex mu;
    std::vector<MockVehicle> vehicles;
    int gamePort = 0, vehPort = 0;
    bool freeRun = false;   // realtime mode: physics advances on every sensor poll

    bool start() {
        for (int p = 27300; p < 27400 && !gamePort; ++p) if (game_.listen(p, "127.0.0.1")) gamePort = p;
        for (int p = gamePort + 1; p < 27500 && !vehPort; ++p) if (veh_.listen(p, "127.0.0.1")) vehPort = p;
        if (!gamePort || !vehPort) return false;
        th_ = std::thread([this] { loop(); });
        return true;
    }
    void stop() { quit_ = true; if (th_.joinable()) th_.join(); game_.close(); veh_.close(); }
    ~MockBeamng() { stop(); }
    MockVehicle* find(const std::string& vid) { for (auto& v : vehicles) if (v.vid == vid) return &v; return nullptr; }

private:
    struct Conn { std::unique_ptr<TcpConnection> c; bool vehicle = false; std::string vid; };
    TcpListener game_, veh_;
    std::vector<Conn> conns_;
    std::thread th_;
    std::atomic<bool> quit_{false};
    std::string pendingVid_;

    static double yawFromQuat(const Json& q) { return 2 * std::atan2(q[2].num(), q[3].num()) - kPi / 2; }

    void reply(Conn& c, const Json& req, Json r) {
        r["_id"] = req["_id"];
        c.c->sendFrame(msgpack::encode(r));
    }
    static Json typed(const char* t) { Json j = Json::object(); j["type"] = t; return j; }

    void handle(Conn& c, const Json& m) {
        std::lock_guard<std::mutex> lock(mu);
        std::string t = m.get("type", "");
        if (t == "Hello") { Json r = typed("Hello"); r["protocolVersion"] = protocol; reply(c, m, r); return; }
        if (!c.vehicle) {
            if (t == "SetPhysicsDeterministic") { ++deterministic; reply(c, m, typed("SetPhysicsDeterministic")); }
            else if (t == "FPSLimit") reply(c, m, typed("SetFPSLimit"));
            else if (t == "Pause") { ++pauses; reply(c, m, typed("Paused")); }
            else if (t == "Resume") reply(c, m, typed("Resumed"));
            else if (t == "GetCurrentVehicles") {
                Json r = typed("GetCurrentVehicles"); Json res = Json::object();
                for (auto& v : vehicles) { Json o = Json::object(); o["id"] = 1; o["model"] = v.model; res[v.vid] = o; }
                r["result"] = res; reply(c, m, r);
            } else if (t == "SpawnVehicle") {
                ++spawns;
                MockVehicle v; v.vid = m.get("name", ""); v.model = m.get("model", "");
                v.x = m["pos"][0].num(); v.y = m["pos"][1].num(); v.z = m["pos"][2].num(); v.yaw = yawFromQuat(m["rot"]);
                vehicles.push_back(v);
                Json r = typed("VehicleSpawned"); r["success"] = true; r["name"] = v.vid; reply(c, m, r);
            } else if (t == "Teleport") {
                ++teleports;
                MockVehicle* v = find(m.get("vehicle", ""));
                if (v) { v->x = m["pos"][0].num(); v->y = m["pos"][1].num(); v->yaw = yawFromQuat(m["rot"]); v->speed = 0; }
                Json r = typed("Teleported"); r["success"] = v != nullptr; reply(c, m, r);
            } else if (t == "StartVehicleConnection") {
                pendingVid_ = m.get("vid", "");
                if (!find(pendingVid_)) { Json r = typed("StartVehicleConnection"); r["bngError"] = "no such vehicle"; reply(c, m, r); return; }
                Json r = typed("StartVehicleConnection"); r["vid"] = pendingVid_; r["result"] = vehPort; reply(c, m, r);
            } else if (t == "Step") {
                int n = static_cast<int>(m["count"].num(1));
                for (int k = 0; k < n; ++k) for (auto& v : vehicles) v.physics(0.01);
                steps += n;
                reply(c, m, typed("Stepped"));
            } else { Json r = typed("Error"); r["bngError"] = "mock: unknown request " + t; reply(c, m, r); }
            return;
        }
        MockVehicle* v = find(c.vid);
        if (!v) { Json r = typed("Error"); r["bngError"] = "vehicle gone"; reply(c, m, r); return; }
        if (t == "Control") {
            ++v->controls;
            v->steering = m["steering"].num(); v->throttle = m["throttle"].num(); v->brake = m["brake"].num();
            v->clutch = m.get("clutch", 0.0); v->park = m["parkingbrake"].num(); v->gear = static_cast<int>(m["gear"].num());
            reply(c, m, typed("Controlled"));
        } else if (t == "SetLights") { ++v->lights; v->leftSignal = m.getBool("leftSignal", false); reply(c, m, typed("LightsSet")); }
        else if (t == "SetShiftMode") reply(c, m, typed("ShiftModeSet"));
        else if (t == "DeflateTire") { v->deflated = static_cast<int>(m["wheelId"].num()); reply(c, m, typed("CompletedDeflateTire")); }
        else if (t == "SensorRequest") {
            if (freeRun) v->physics(0.01);
            Json st = Json::object();
            Json pos = Json::array(); pos.push(v->x); pos.push(v->y); pos.push(v->z);
            Json dir = Json::array(); dir.push(std::cos(v->yaw)); dir.push(std::sin(v->yaw)); dir.push(0.0);
            Json up = Json::array(); up.push(0.0); up.push(0.0); up.push(1.0);
            Json vel = Json::array(); vel.push(v->speed * std::cos(v->yaw)); vel.push(v->speed * std::sin(v->yaw)); vel.push(0.0);
            st["pos"] = pos; st["dir"] = dir; st["up"] = up; st["vel"] = vel;
            Json stWrap = Json::object(); stWrap["type"] = "State"; stWrap["state"] = st;
            Json e = Json::object();
            e["rpm"] = 800 + std::fabs(v->speed) * 100; e["gearIndex"] = v->gear; e["running"] = v->running; e["ignition"] = true;
            e["wheelspeed"] = std::fabs(v->speed); e["steering"] = (v->traineeDrives ? v->tSteer : v->steering) * 450.0;
            e["throttle_input"] = v->traineeDrives ? v->tThrottle : v->throttle;
            e["brake_input"] = v->traineeDrives ? v->tBrake : v->brake;
            e["steering_input"] = v->traineeDrives ? v->tSteer : v->steering;
            e["clutch_input"] = v->clutch; e["parkingbrake_input"] = v->park;
            e["signal_left_input"] = v->leftSignal ? 1 : 0; e["signal_right_input"] = 0; e["hazard_enabled"] = false;
            Json eWrap = Json::object(); eWrap["values"] = e;
            Json dmg = Json::object(); dmg["damage"] = v->damage;
            Json data = Json::object(); data["state"] = stWrap; data["electrics"] = eWrap; data["damage"] = dmg;
            Json r = typed("SensorData"); r["data"] = data; reply(c, m, r);
        } else { Json r = typed("Error"); r["bngError"] = "mock: unknown vehicle request " + t; reply(c, m, r); }
    }

    void loop() {
        while (!quit_) {
            std::vector<long long> fds{game_.fd(), veh_.fd()};
            for (auto& c : conns_) fds.push_back(c.c->fd());
            std::vector<bool> ready;
            waitReadable(fds, 10, ready);
            long long a;
            while ((a = game_.accept()) >= 0) conns_.push_back({std::unique_ptr<TcpConnection>(new TcpConnection(a)), false, ""});
            while ((a = veh_.accept()) >= 0) conns_.push_back({std::unique_ptr<TcpConnection>(new TcpConnection(a)), true, pendingVid_});
            for (std::size_t i = 0; i < conns_.size(); ++i) {
                Conn& c = conns_[i];
                if (!c.c->valid()) continue;
                if (!c.c->pump()) { c.c->close(); continue; }
                std::string f;
                while (c.c->popFrame(f)) handle(c, msgpack::decode(f));
            }
        }
    }
};

// ------------------------------------------------------------------------------------------------

static void testMsgpack() {
    std::printf("msgpack\n");
    Json j = Json::object();
    j["type"] = "Control"; j["_id"] = 7; j["neg"] = -3; j["big"] = 70000; j["vneg"] = -40000; j["f"] = 0.25; j["t"] = true; j["n"] = Json();
    Json a = Json::array(); for (int i = 0; i < 20; ++i) a.push(i * 1.5); j["arr"] = a;
    j["long"] = std::string(300, 'x');
    Json back = msgpack::decode(msgpack::encode(j));
    CHECK(back.dump() == j.dump(), "round trip %s", back.dump().c_str());
    std::string enc = msgpack::encode(Json(7));
    CHECK(enc.size() == 1 && enc[0] == 7, "positive fixint");
    CHECK(static_cast<unsigned char>(msgpack::encode(Json(-3))[0]) == 0xfd, "negative fixint");
    CHECK(static_cast<unsigned char>(msgpack::encode(Json(0.5))[0]) == 0xcb, "float64");
    // float32, bin and an integer map key, as Python msgpack may send them
    static const char rawBytes[] = "\x83\xa1" "a" "\xca\x3f\x80\x00\x00" "\x01\xa3one" "\xa1" "b" "\xc4\x02hi";
    std::string raw(rawBytes, sizeof rawBytes - 1);
    Json d = msgpack::decode(raw);
    CHECK(std::fabs(d["a"].num() - 1.0) < 1e-9 && d["1"].str() == "one" && d["b"].str() == "hi", "decode %s", d.dump().c_str());
    bool threw = false;
    try { msgpack::decode("\x92\x01"); } catch (const std::exception&) { threw = true; }
    CHECK(threw, "truncated input rejected");
}

static void testConfigAndMapping() {
    std::printf("config and mapping\n");
    BeamngConfig c = BeamngConfig::loadFile(kData + "/beamng/bridge.json");
    CHECK(c.port == 25252 && c.lockstep && c.inputSource == "ids", "shipped defaults");
    CHECK(!c.choiceFor("toyota_hilux").model.empty() && !c.choiceFor("unknown_profile").model.empty(), "vehicle choices with default");
    BeamngConfig back = BeamngConfig::fromJson(c.toJson());
    CHECK(back.toJson().dump() == c.toJson().dump(), "config round trip");
    bool threw = false;
    try { Json bad = Json::object(); bad["input_source"] = "keyboard"; BeamngConfig::fromJson(bad); } catch (const std::exception&) { threw = true; }
    CHECK(threw, "bad input_source rejected");

    VehicleProfile hilux = VehicleProfile::loadFile(kData + "/vehicles/toyota_hilux.json");
    DriverInputs in; in.steeringWheelDeg = hilux.steering.lockToLockDeg * 0.25; in.throttle = 1.4; in.gear = 2; in.clutch = 0.3;
    Json m = beamngControlMessage(in, hilux, c, 0);
    CHECK(std::fabs(m["steering"].num() + 0.5) < 1e-9, "left half lock -> -0.5, got %f", m["steering"].num());
    CHECK(m["throttle"].num() == 1.0 && m["gear"].num() == 2 && std::fabs(m["clutch"].num() - 0.3) < 1e-9, "manual control %s", m.dump().c_str());
    VehicleProfile prado = VehicleProfile::loadFile(kData + "/vehicles/toyota_prado.json");
    Json p = beamngControlMessage(DriverInputs{}, prado, c, 'P');
    CHECK(p["parkingbrake"].num() == 1 && !p.has("clutch"), "automatic P holds the parking brake");
    CHECK(beamngControlMessage(DriverInputs{}, prado, c, 'R')["gear"].num() == -1, "automatic R");
    DriverInputs li; li.indicatorLeft = true;
    CHECK(beamngLightsMessage(li)["leftSignal"].boolean() && !beamngLightsMessage(li)["hazardSignal"].boolean(), "lights");

    Json e = Json::object(); e["steering_input"] = 0.5; e["throttle_input"] = 0.7; e["gearIndex"] = 3; e["signal_right_input"] = 1; e["parkingbrake_input"] = 0;
    DriverInputs fromB = inputsFromBeamngElectrics(e, hilux, c);
    CHECK(fromB.steeringWheelDeg < 0 && std::fabs(fromB.throttle - 0.7) < 1e-9 && fromB.gear == 3 && fromB.indicatorRight, "inputs from electrics");
    Json ea = Json::object(); ea["gear"] = "R";
    CHECK(inputsFromBeamngElectrics(ea, prado, c).autoSelector == 'R', "automatic selector from electrics");

    // state mapping: BeamNG pose relative to the configured origin
    World w;
    Json flat = Json::object(); flat["extent"] = 500.0;
    w.terrain.load(flat);
    w.addVehicle(hilux, 0, 0, 0);
    BeamngConfig oc = c; oc.origin = {100, 50, 0};
    BeamngVehicleState st; st.valid = true; st.pos = {110, 52, 0}; st.dir = {0, 1, 0}; st.vel = {0, 5, 0};
    BeamngTrack tr;
    Json el = Json::object(); el["rpm"] = 1500; el["gearIndex"] = 2; el["running"] = true;
    applyBeamngState(w, 0, st, el, 0, DriverInputs{}, oc, tr, 0.01);
    const Vehicle& v = *w.vehicles[0];
    CHECK(std::fabs(v.position().x - 10) < 1e-6 && std::fabs(v.position().y - 2) < 1e-6, "position %f %f", v.position().x, v.position().y);
    CHECK(std::fabs(v.telemetry().yaw - kPi / 2) < 1e-6 && std::fabs(v.telemetry().forwardSpeed - 5) < 1e-9, "yaw/speed");
    CHECK(v.powertrain().state().engineRpm == 1500 && v.powertrain().state().gear == 2, "engine state");
    applyBeamngState(w, 0, st, el, 80, DriverInputs{}, oc, tr, 0.01);
    auto evs = w.drainEvents();
    CHECK(evs.size() == 1 && evs[0].type == "collision", "damage jump -> collision");
    el["running"] = false;
    applyBeamngState(w, 0, st, el, 80, DriverInputs{}, oc, tr, 0.01);
    evs = w.drainEvents();
    CHECK(evs.size() == 1 && evs[0].type == "stall", "engine stop -> stall");
}

static BeamngConfig mockConfig(const MockBeamng& mock) {
    BeamngConfig c = BeamngConfig::loadFile(kData + "/beamng/bridge.json");
    c.port = mock.gamePort; c.timeoutMs = 3000; c.origin = {1000, 2000, 50};
    return c;
}

static void testSessionLockstep() {
    std::printf("session through the mock (lockstep, auto-driver)\n");
    MockBeamng mock;
    CHECK(mock.start(), "mock listening");
    BeamngBridge bridge(mockConfig(mock));
    std::string err;
    CHECK(bridge.connect(&err), "connect: %s", err.c_str());
    CHECK(mock.deterministic == 1 && mock.pauses == 1, "lockstep set-up");

    Session s;
    CHECK(s.load(kData + "/lessons/basic_moveoff_stop.json", kData, &err), "load: %s", err.c_str());
    s.world.external = &bridge;
    AutoDriver ad;
    ad.setPlan(AutoDriverPlan::fromLessonJson(Json::loadFile(kData + "/lessons/basic_moveoff_stop.json")["autodriver"])[0]);
    int ticks = 0;
    double maxX = -1e9;
    bool sawLeftSignal = false;
    for (; ticks < 6000 && !s.finished() && bridge.ok(); ++ticks) {
        DriverInputs in = ad.update(*s.world.vehicles[0], World::kControlDt);
        s.tick(in);
        maxX = std::max(maxX, s.world.vehicles[0]->position().x);
        std::lock_guard<std::mutex> lock(mock.mu);
        if (!mock.vehicles.empty() && mock.vehicles[0].leftSignal) sawLeftSignal = true;
    }
    CHECK(bridge.ok(), "bridge error: %s", bridge.error().c_str());
    CHECK(mock.spawns == 1 && mock.steps == ticks, "spawned once, stepped every tick (%d vs %d)", mock.steps.load(), ticks);
    {
        std::lock_guard<std::mutex> lock(mock.mu);
        CHECK(mock.vehicles.size() == 1 && mock.vehicles[0].model == bridge.config().choiceFor("toyota_hilux").model, "spawned model");
        const MockVehicle& mv = mock.vehicles[0];
        const Vehicle& v = *s.world.vehicles[0];
        CHECK(std::fabs(v.position().x - (mv.x - 1000)) < 1e-6 && std::fabs(v.position().y - (mv.y - 2000)) < 1e-6, "IDS vehicle follows BeamNG pose");
        CHECK(mv.controls == ticks, "one Control per tick");
    }
    CHECK(maxX > 50, "the auto-driver drove the BeamNG vehicle down the training ground (max x %.1f)", maxX);
    CHECK(sawLeftSignal, "the move-off signal reached BeamNG as SetLights");
    std::printf("  lesson %s after %.1f s, score %.1f, max x %.1f\n", s.finished() ? "finished" : "running", s.world.time(), s.assessor.score(), maxX);

    // instructor restart: the BeamNG vehicle goes back to the start, nothing is spawned again
    s.command("reset");
    s.tick(DriverInputs{});
    CHECK(mock.spawns == 1 && mock.teleports == 1, "reset teleports (spawns %d teleports %d)", mock.spawns.load(), mock.teleports.load());
    {
        std::lock_guard<std::mutex> lock(mock.mu);
        CHECK(std::fabs(mock.vehicles[0].x - (1000 - 60)) < 0.5, "back at the lesson start (%f)", mock.vehicles[0].x);
    }

    // instructor puncture fault -> DeflateTire
    s.command("fault puncture 0");
    s.tick(DriverInputs{});
    { std::lock_guard<std::mutex> lock(mock.mu); CHECK(mock.vehicles[0].deflated == 0, "puncture forwarded (%d)", mock.vehicles[0].deflated); }

    // a crash in BeamNG reaches the assessor as a collision
    { std::lock_guard<std::mutex> lock(mock.mu); mock.vehicles[0].damage += 500; }
    s.tick(DriverInputs{});
    s.tick(DriverInputs{});
    bool collisionLogged = false;
    for (auto& l : s.log) if (l.find("collision") != std::string::npos) collisionLogged = true;
    CHECK(collisionLogged, "collision scored");
    CHECK(s.finished(), "a critical collision ends the lesson as it does with IDS physics");

    bridge.close();
    mock.stop();
}

static void testInputsFromBeamng() {
    std::printf("trainee drives in BeamNG (input_source beamng, realtime)\n");
    MockBeamng mock;
    mock.freeRun = true;
    CHECK(mock.start(), "mock listening");
    BeamngConfig c = mockConfig(mock);
    c.inputSource = "beamng"; c.lockstep = false;
    BeamngBridge bridge(c);
    std::string err;
    CHECK(bridge.connect(&err), "connect: %s", err.c_str());
    CHECK(mock.pauses == 0, "realtime does not pause BeamNG");
    Session s;
    CHECK(s.load(kData + "/lessons/basic_moveoff_stop.json", kData, &err), "load: %s", err.c_str());
    s.world.external = &bridge;
    s.tick(DriverInputs{});
    { std::lock_guard<std::mutex> lock(mock.mu); auto& v = mock.vehicles[0]; v.traineeDrives = true; v.tThrottle = 0.6; v.tSteer = 0.2; v.gear = 1; }
    for (int i = 0; i < 200; ++i) s.tick(bridge.driverInputs(0));
    DriverInputs got = bridge.driverInputs(0);
    CHECK(std::fabs(got.throttle - 0.6) < 1e-9 && got.steeringWheelDeg < 0, "inputs read back (thr %.2f steer %.1f)", got.throttle, got.steeringWheelDeg);
    CHECK(std::fabs(s.lastInputsOf(0).throttle - 0.6) < 1e-9, "recorded inputs are the trainee's");
    { std::lock_guard<std::mutex> lock(mock.mu); CHECK(mock.vehicles[0].controls == 0, "no Control sent when BeamNG owns the inputs"); }
    CHECK(s.world.vehicles[0]->telemetry().speed > 1, "moving (%.2f)", s.world.vehicles[0]->telemetry().speed);
    bridge.close();
}

static void testErrors() {
    std::printf("errors\n");
    MockBeamng mock;
    mock.protocol = "v9.99";
    CHECK(mock.start(), "mock listening");
    BeamngBridge bridge(mockConfig(mock));
    std::string err;
    CHECK(!bridge.connect(&err) && err.find("v9.99") != std::string::npos, "protocol mismatch reported: %s", err.c_str());
    mock.stop();

    BeamngConfig c; c.port = 1; c.timeoutMs = 500;
    BeamngBridge none(c);
    CHECK(!none.connect(&err) && err.find("cannot reach BeamNG.tech") != std::string::npos, "no BeamNG running: %s", err.c_str());

    // attach mode with a vehicle that does not exist: the session keeps running, the bridge reports
    MockBeamng m2;
    CHECK(m2.start(), "mock listening");
    BeamngConfig ac = mockConfig(m2); ac.vehicleMode = "attach"; ac.attachVids = {"no_such_car"};
    BeamngBridge attach(ac);
    CHECK(attach.connect(&err), "connect: %s", err.c_str());
    Session s;
    s.load(kData + "/lessons/basic_moveoff_stop.json", kData, &err);
    s.world.external = &attach;
    s.tick(DriverInputs{});
    CHECK(!attach.ok() && attach.error().find("no_such_car") != std::string::npos, "attach failure: %s", attach.error().c_str());
}

int main() {
    testMsgpack();
    testConfigAndMapping();
    testSessionLockstep();
    testInputsFromBeamng();
    testErrors();
    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
