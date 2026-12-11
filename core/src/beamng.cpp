// IDS Engine - optional BeamNG.tech bridge (see beamng.h and docs/BEAMNG.md).
#include "ids/beamng.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include "ids/msgpack.h"

namespace ids {

namespace {

Vec3 vecFrom(const Json& j, const Vec3& def = {}) {
    if (j.isArray() && j.size() >= 3) return {j[0].num(), j[1].num(), j[2].num()};
    if (j.isObject()) return {j.get("x", def.x), j.get("y", def.y), j.get("z", def.z)};
    return def;
}
Json vecJson(const Vec3& v) { Json a = Json::array(); a.push(v.x); a.push(v.y); a.push(v.z); return a; }

double clamp01(double v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }
double clampN(double v) { return v < -1 ? -1 : (v > 1 ? 1 : v); }
double halfLockDeg(const VehicleProfile& p) { return std::max(1.0, p.steering.lockToLockDeg * 0.5); }
double steerRatio(const VehicleProfile& p) { return halfLockDeg(p) / std::max(1.0, p.steering.maxRoadWheelDeg); }

// electrics values arrive as numbers or booleans depending on the vehicle; treat both alike
double ev(const Json& e, const char* key, double def = 0) {
    if (!e.has(key)) return def;
    const Json& v = e[key];
    if (v.isNumber() || v.type() == Json::Type::Bool) return v.num(def);
    return def;
}
bool eb(const Json& e, const char* key) { return ev(e, key, 0) > 0.5; }

}  // namespace

// ------------------------------------------------------------------------------------------------
// configuration

BeamngConfig BeamngConfig::fromJson(const Json& j) {
    BeamngConfig c;
    c.host = j.get("host", c.host.c_str());
    c.port = static_cast<int>(j.get("port", static_cast<double>(c.port)));
    c.timeoutMs = static_cast<int>(j.get("timeout_ms", static_cast<double>(c.timeoutMs)));
    c.protocolVersion = j.get("protocol_version", c.protocolVersion.c_str());
    c.lockstep = j.get("mode", c.lockstep ? "lockstep" : "realtime") != std::string("realtime");
    c.inputSource = j.get("input_source", c.inputSource.c_str());
    c.vehicleMode = j.get("vehicle_mode", c.vehicleMode.c_str());
    if (j.has("attach_vids")) for (const auto& v : j["attach_vids"].items()) c.attachVids.push_back(v.str());
    if (j.has("vehicles"))
        for (const auto& kv : j["vehicles"].members()) {
            if (!kv.second.isObject()) continue;
            c.vehicles[kv.first] = {kv.second.get("model", ""), kv.second.get("part_config", "")};
        }
    c.origin = vecFrom(j["origin"]);
    c.headingOffsetDeg = j.get("heading_offset_deg", c.headingOffsetDeg);
    c.refOffset = vecFrom(j["ref_offset"]);
    c.steeringSign = j.get("steering_sign", c.steeringSign) < 0 ? -1.0 : 1.0;
    c.safeSpawn = j.getBool("safe_spawn", c.safeSpawn);
    c.teleportOnReset = j.getBool("teleport_on_reset", c.teleportOnReset);
    if (j.has("auto_gears"))
        for (const auto& kv : j["auto_gears"].members())
            if (!kv.first.empty()) c.autoGears[kv.first[0]] = static_cast<int>(kv.second.num(0));
    c.parkAppliesParkingBrake = j.getBool("park_applies_parkingbrake", c.parkAppliesParkingBrake);
    c.collisionDamage = j.get("collision_damage", c.collisionDamage);
    if (c.inputSource != "ids" && c.inputSource != "beamng") throw std::runtime_error("beamng: input_source must be \"ids\" or \"beamng\"");
    if (c.vehicleMode != "spawn" && c.vehicleMode != "attach") throw std::runtime_error("beamng: vehicle_mode must be \"spawn\" or \"attach\"");
    return c;
}

BeamngConfig BeamngConfig::loadFile(const std::string& path) { return fromJson(Json::loadFile(path)); }

Json BeamngConfig::toJson() const {
    Json j = Json::object();
    j["host"] = host; j["port"] = port; j["timeout_ms"] = timeoutMs; j["protocol_version"] = protocolVersion;
    j["mode"] = lockstep ? "lockstep" : "realtime";
    j["input_source"] = inputSource; j["vehicle_mode"] = vehicleMode;
    Json av = Json::array(); for (auto& v : attachVids) av.push(v);
    j["attach_vids"] = av;
    Json vs = Json::object();
    for (auto& kv : vehicles) { Json o = Json::object(); o["model"] = kv.second.model; if (!kv.second.partConfig.empty()) o["part_config"] = kv.second.partConfig; vs[kv.first] = o; }
    j["vehicles"] = vs;
    j["origin"] = vecJson(origin); j["ref_offset"] = vecJson(refOffset);
    j["heading_offset_deg"] = headingOffsetDeg; j["steering_sign"] = steeringSign;
    j["safe_spawn"] = safeSpawn; j["teleport_on_reset"] = teleportOnReset;
    Json ag = Json::object(); for (auto& kv : autoGears) ag[std::string(1, kv.first)] = kv.second;
    j["auto_gears"] = ag;
    j["park_applies_parkingbrake"] = parkAppliesParkingBrake;
    j["collision_damage"] = collisionDamage;
    return j;
}

BeamngVehicleChoice BeamngConfig::choiceFor(const std::string& profileId) const {
    auto it = vehicles.find(profileId);
    if (it != vehicles.end() && !it->second.model.empty()) return it->second;
    it = vehicles.find("default");
    if (it != vehicles.end()) return it->second;
    return {};
}

// ------------------------------------------------------------------------------------------------
// mapping

Json beamngControlMessage(const DriverInputs& in, const VehicleProfile& prof, const BeamngConfig& cfg, char autoSelector) {
    Json m = Json::object();
    m["type"] = "Control";
    m["steering"] = clampN(cfg.steeringSign * in.steeringWheelDeg / halfLockDeg(prof));
    m["throttle"] = clamp01(in.throttle);
    m["brake"] = clamp01(in.brake);
    double park = clamp01(in.handbrake);
    if (prof.gearbox.type == TransmissionType::Automatic) {
        auto it = cfg.autoGears.find(autoSelector);
        m["gear"] = it != cfg.autoGears.end() ? it->second : 0;
        if (autoSelector == 'P' && cfg.parkAppliesParkingBrake) park = 1;
    } else {
        m["clutch"] = clamp01(in.clutch);
        m["gear"] = in.gear;
    }
    m["parkingbrake"] = park;
    return m;
}

Json beamngLightsMessage(const DriverInputs& in) {
    Json m = Json::object();
    m["type"] = "SetLights";
    m["leftSignal"] = in.indicatorLeft && !in.hazard;
    m["rightSignal"] = in.indicatorRight && !in.hazard;
    m["hazardSignal"] = in.hazard;
    m["headLights"] = in.headlights ? 1 : 0;
    return m;
}

DriverInputs inputsFromBeamngElectrics(const Json& e, const VehicleProfile& prof, const BeamngConfig& cfg) {
    DriverInputs d;
    d.steeringWheelDeg = cfg.steeringSign * clampN(ev(e, "steering_input")) * halfLockDeg(prof);
    d.throttle = clamp01(ev(e, "throttle_input"));
    d.brake = clamp01(ev(e, "brake_input"));
    d.clutch = clamp01(ev(e, "clutch_input"));
    d.handbrake = clamp01(ev(e, "parkingbrake_input"));
    if (prof.gearbox.type == TransmissionType::Automatic) {
        std::string g = e.has("gear") && e["gear"].isString() ? e["gear"].str() : std::string();
        if (!g.empty() && (g[0] == 'P' || g[0] == 'R' || g[0] == 'N' || g[0] == 'D')) d.autoSelector = g[0];
        else if (!g.empty() && g[0] >= '1' && g[0] <= '9') d.autoSelector = 'D';
    } else {
        d.gear = static_cast<int>(std::lround(ev(e, "gearIndex")));
    }
    d.indicatorLeft = eb(e, "signal_left_input");
    d.indicatorRight = eb(e, "signal_right_input");
    d.hazard = eb(e, "hazard_enabled");
    d.headlights = ev(e, "lights_state") > 0.5;
    d.horn = eb(e, "horn");
    d.ignition = e.has("ignition") ? eb(e, "ignition") : eb(e, "running");
    return d;
}

Json beamngRotation(double heading, const BeamngConfig& cfg) {
    double a = heading + deg2rad(cfg.headingOffsetDeg);
    Json q = Json::array();
    q.push(0.0); q.push(0.0); q.push(std::sin(a * 0.5)); q.push(std::cos(a * 0.5));
    return q;
}

Vec3 idsToBeamng(const Vec3& p, const Mat3& frame, const BeamngConfig& cfg) {
    return p + frame * cfg.refOffset + cfg.origin;
}

BeamngVehicleState BeamngVehicleState::fromSensor(const Json& s) {
    BeamngVehicleState st;
    if (!s.isObject() || !s.has("pos")) return st;
    st.valid = true;
    st.time = s.get("time", 0.0);
    st.pos = vecFrom(s["pos"]);
    st.dir = vecFrom(s["dir"], {1, 0, 0});
    st.up = vecFrom(s["up"], {0, 0, 1});
    st.vel = vecFrom(s["vel"]);
    return st;
}

void applyBeamngState(World& world, int vi, const BeamngVehicleState& st, const Json& e, double damage,
                      const DriverInputs& in, const BeamngConfig& cfg, BeamngTrack& tr, double dt) {
    if (!st.valid || vi < 0 || vi >= static_cast<int>(world.vehicles.size())) return;
    Vehicle& v = *world.vehicles[static_cast<std::size_t>(vi)];
    const VehicleProfile& prof = v.profile();

    // pose: BeamNG forward/up vectors -> IDS body frame (x forward, y left, z up)
    Mat3 F;
    F.c0 = st.dir.normalized();
    if (F.c0.length2() < 0.5) F.c0 = {1, 0, 0};
    Vec3 up = st.up - F.c0 * F.c0.dot(st.up);
    F.c2 = up.length2() > 1e-9 ? up.normalized() : Vec3{0, 0, 1};
    F.c1 = F.c2.cross(F.c0);
    Vec3 pos = st.pos - cfg.origin - F * cfg.refOffset;

    // move the IDS lattice rigidly to the BeamNG pose so views, mirrors and assessors see it there
    const Mat3 F0 = v.frame();
    const Vec3 p0 = v.position();
    std::vector<Vec3> nodes;
    nodes.reserve(v.body().nodes.size());
    for (const auto& n : v.body().nodes) nodes.push_back(pos + F * F0.transposeMul(n.pos - p0));

    VehicleTelemetry t = v.telemetry();
    t.time = world.time() + dt;
    t.position = pos;
    t.velocity = st.vel;
    t.speed = st.vel.length();
    t.speedKph = t.speed * 3.6;
    t.forwardSpeed = st.vel.dot(F.c0);
    t.yaw = std::atan2(F.c0.y, F.c0.x);
    t.pitch = std::asin(std::max(-1.0, std::min(1.0, F.c0.z)));
    t.roll = std::atan2(F.c1.z, F.c2.z);
    if (tr.have && dt > 0) {
        Vec3 aw = (st.vel - tr.prevVel) / dt + Vec3{0, 0, 9.81};   // specific force
        t.accelBody = t.accelBody * 0.7 + F.transposeMul(aw) * 0.3;
        Vec3 w = (tr.prevFrame.c0.cross(F.c0) + tr.prevFrame.c1.cross(F.c1) + tr.prevFrame.c2.cross(F.c2)) * (0.5 / dt);
        t.angVelBody = t.angVelBody * 0.7 + F.transposeMul(w) * 0.3;
    } else {
        t.accelBody = F.transposeMul(Vec3{0, 0, 9.81});
        t.angVelBody = {};
    }
    t.steeringWheelDeg = e.has("steering") ? cfg.steeringSign * ev(e, "steering") : in.steeringWheelDeg;
    t.roadWheelDeg = t.steeringWheelDeg / steerRatio(prof);
    t.ffbTorqueNm = 0; t.ffbNormalized = 0;   // force feedback comes from BeamNG when it owns the wheel

    // wheels: steer angle and spin for drawing (BeamNG keeps the real tyre state)
    std::vector<std::array<double, 3>> wheels;
    double wheelSpeed = e.has("wheelspeed") ? ev(e, "wheelspeed") : t.forwardSpeed;
    for (std::size_t w = 0; w < v.wheels().size(); ++w) {
        const Wheel& wh = v.wheels()[w];
        double& spin = tr.spin[w % 8];
        spin += wheelSpeed / std::max(0.1, wh.tyre.radius) * dt;
        wheels.push_back({wh.steer ? deg2rad(t.roadWheelDeg) : 0.0, spin, 0.0});
    }
    v.applyRemoteState(nodes, wheels, t, in);

    // engine and gearbox, so procedure rules (stall, gear, engine running) score as usual
    auto& ps = v.powertrain().state();
    bool running = e.has("running") ? eb(e, "running") : (e.has("engineRunning") ? eb(e, "engineRunning") : ps.running);
    ps.ignition = e.has("ignition") ? eb(e, "ignition") : (ps.ignition || running);
    ps.running = running;
    ps.cranking = false;
    ps.engineRpm = ev(e, "rpm", ps.engineRpm);
    ps.engineOmega = ps.engineRpm * 2 * kPi / 60;
    ps.throttleEff = clamp01(ev(e, "throttle", in.throttle));
    ps.brakePressure = clamp01(ev(e, "brake", in.brake));
    if (e.has("gearIndex")) ps.gear = static_cast<int>(std::lround(ev(e, "gearIndex")));
    if (prof.gearbox.type == TransmissionType::Automatic && e.has("gear") && e["gear"].isString() && !e["gear"].str().empty()) {
        char g = e["gear"].str()[0];
        ps.autoMode = (g >= '1' && g <= '9') ? 'D' : g;
    }
    ps.gearGrind = false;
    if (tr.have && tr.wasRunning && !running && ps.ignition)
        world.pushEvent({world.time(), "stall", "engine stalled (BeamNG)", ps.engineRpm, vi});
    tr.wasRunning = running;

    // collisions: a jump in BeamNG's accumulated damage
    if (damage >= 0) {
        if (tr.lastDamage >= 0 && damage - tr.lastDamage >= cfg.collisionDamage && world.time() - tr.lastCollisionTime > 1.0) {
            world.pushEvent({world.time(), "collision", "object (BeamNG damage)", t.speed, vi});
            tr.lastCollisionTime = world.time();
        }
        tr.lastDamage = damage;
    }
    tr.prevVel = st.vel;
    tr.prevFrame = F;
    tr.have = true;
}

// ------------------------------------------------------------------------------------------------
// protocol

bool BeamngConnection::open(const std::string& host, int port, int timeout, std::string* error) {
    timeoutMs = timeout;
    early_.clear();
    return tcp_.connect(host, port, timeout, error);
}

bool BeamngConnection::hello(const std::string& version, std::string* error) {
    Json m = Json::object();
    m["type"] = "Hello";
    m["protocolVersion"] = version;
    Json r = request(m, "Hello", error);
    if (r.isNull()) return false;
    std::string theirs = r.get("protocolVersion", "");
    if (theirs != version) {
        if (error) *error = "BeamNG.tech speaks protocol " + theirs + " but this bridge is set to " + version +
                            " (set \"protocol_version\" in the bridge config to match your BeamNG.tech/BeamNGpy pair)";
        return false;
    }
    return true;
}

Json BeamngConnection::request(Json msg, const std::string& expectType, std::string* error) {
    if (!tcp_.valid()) { if (error) *error = "not connected to BeamNG.tech"; return Json(); }
    long long id = nextId_++;
    msg["_id"] = id;
    std::string type = msg.get("type", "");
    if (!tcp_.sendFrame(msgpack::encode(msg), timeoutMs)) { if (error) *error = "send failed (" + type + ")"; tcp_.close(); return Json(); }
    Json reply;
    auto it = early_.find(id);
    if (it != early_.end()) { reply = it->second; early_.erase(it); }
    while (reply.isNull()) {
        std::string frame;
        int rc = tcp_.recvFrame(frame, timeoutMs);
        if (rc == 0) { if (error) *error = "BeamNG.tech did not answer " + type + " within " + std::to_string(timeoutMs) + " ms"; return Json(); }
        if (rc < 0) { if (error) *error = "BeamNG.tech closed the connection (" + type + ")"; tcp_.close(); return Json(); }
        Json m;
        try { m = msgpack::decode(frame); } catch (const std::exception& ex) { if (error) *error = std::string("bad reply: ") + ex.what(); return Json(); }
        if (!m.isObject() || !m.has("_id")) { if (error) *error = "reply without _id: BeamNG.tech version does not match this bridge"; return Json(); }
        long long rid = static_cast<long long>(m["_id"].num(-1));
        if (rid == id) reply = m;
        else early_[rid] = m;
    }
    if (reply.has("bngError") || reply.has("bngValueError")) {
        const Json& e = reply.has("bngError") ? reply["bngError"] : reply["bngValueError"];
        if (error) *error = "BeamNG.tech error on " + type + ": " + (e.isString() ? e.str() : e.dump());
        return Json();
    }
    if (!expectType.empty() && reply.get("type", "") != expectType) {
        if (error) *error = "BeamNG.tech answered " + type + " with " + reply.get("type", "?") + ", expected " + expectType;
        return Json();
    }
    return reply;
}

// ------------------------------------------------------------------------------------------------
// bridge

static Json msgOf(const char* type) { Json m = Json::object(); m["type"] = type; return m; }

bool BeamngBridge::connect(std::string* error) {
    std::string err;
    if (!game_.open(cfg_.host, cfg_.port, cfg_.timeoutMs, &err) || !game_.hello(cfg_.protocolVersion, &err)) {
        if (error) *error = "cannot reach BeamNG.tech at " + cfg_.host + ":" + std::to_string(cfg_.port) + ": " + err;
        game_.close();
        return false;
    }
    if (cfg_.lockstep) {
        Json m = msgOf("SetPhysicsDeterministic");
        m["speedFactor"] = Json();
        Json fps = msgOf("FPSLimit");
        fps["fps"] = static_cast<int>(std::lround(1.0 / World::kControlDt));
        if (game_.request(m, "SetPhysicsDeterministic", &err).isNull() || game_.request(fps, "SetFPSLimit", &err).isNull() ||
            game_.request(msgOf("Pause"), "Paused", &err).isNull()) {
            if (error) *error = err;
            return false;
        }
    }
    error_.clear();
    bound_ = false;
    return true;
}

Json BeamngBridge::currentVehicles(std::string* error) {
    Json m = msgOf("GetCurrentVehicles");
    m["include_config"] = false;
    Json r = game_.request(m, "", error);
    return r.isNull() ? Json() : (r.has("result") ? r["result"] : Json::object());
}

void BeamngBridge::fail(const std::string& why) {
    if (!error_.empty()) return;
    error_ = why;
}

bool BeamngBridge::openVehicle(Slot& s) {
    std::string err;
    Json m = msgOf("StartVehicleConnection");
    m["vid"] = s.vid;
    Json r = game_.request(m, "StartVehicleConnection", &err);
    if (r.isNull()) { fail("cannot connect to BeamNG vehicle '" + s.vid + "': " + err); return false; }
    int port = static_cast<int>(r["result"].isString() ? std::atof(r["result"].str().c_str()) : r["result"].num(0));
    if (port <= 0) { fail("BeamNG gave no port for vehicle '" + s.vid + "'"); return false; }
    s.conn.reset(new BeamngConnection());
    if (!s.conn->open(cfg_.host, port, cfg_.timeoutMs, &err) || !s.conn->hello(cfg_.protocolVersion, &err)) {
        fail("cannot open vehicle '" + s.vid + "' on port " + std::to_string(port) + ": " + err);
        return false;
    }
    return true;
}

bool BeamngBridge::bind(World& world) {
    std::string err;
    const std::size_t n = world.vehicles.size();
    if (slots_.size() != n) slots_.resize(n);
    Json existing = Json::object();
    if (cfg_.vehicleMode == "spawn") {
        existing = currentVehicles(&err);
        if (existing.isNull()) { fail("cannot list BeamNG vehicles: " + err); return false; }
    }
    for (std::size_t i = 0; i < n; ++i) {
        Slot& s = slots_[i];
        Vehicle& v = *world.vehicles[i];
        const VehicleProfile& prof = v.profile();
        if (cfg_.vehicleMode == "attach") {
            if (i >= cfg_.attachVids.size()) { fail("attach_vids has no vehicle for slot " + std::to_string(i)); return false; }
            s.vid = cfg_.attachVids[i];
        } else {
            s.vid = "ids_slot" + std::to_string(i);
        }
        double heading = std::atan2(v.frame().c0.y, v.frame().c0.x);
        Vec3 bpos = idsToBeamng(v.position(), v.frame(), cfg_);
        bool exists = s.spawned || existing.has(s.vid);
        if (cfg_.vehicleMode == "spawn" && !exists) {
            BeamngVehicleChoice c = cfg_.choiceFor(prof.id);
            if (c.model.empty()) { fail("no BeamNG model set for vehicle '" + prof.id + "' (add it, or \"default\", under \"vehicles\" in the bridge config)"); return false; }
            Json m = msgOf("SpawnVehicle");
            m["name"] = s.vid;
            m["model"] = c.model;
            if (!c.partConfig.empty()) m["partConfig"] = c.partConfig;
            m["licenseText"] = "IDS " + std::to_string(i + 1);
            m["pos"] = vecJson(bpos);
            m["rot"] = beamngRotation(heading, cfg_);
            m["safe_spawn"] = cfg_.safeSpawn;
            m["safeSpawn"] = cfg_.safeSpawn;
            m["autoEnterVehicle"] = i == 0;
            Json r = game_.request(m, "VehicleSpawned", &err);
            if (r.isNull() || !r.getBool("success", false)) { fail("BeamNG could not spawn '" + c.model + "' for slot " + std::to_string(i) + (err.empty() ? "" : ": " + err)); return false; }
            s.spawned = true;
        } else if (cfg_.teleportOnReset) {
            Json m = msgOf("Teleport");
            m["vehicle"] = s.vid;
            m["pos"] = vecJson(bpos);
            m["rot"] = beamngRotation(heading, cfg_);
            m["reset"] = true;
            m["safe_spawn"] = cfg_.safeSpawn;
            Json r = game_.request(m, "Teleported", &err);
            if (r.isNull()) { fail("cannot move BeamNG vehicle '" + s.vid + "' to the lesson start: " + err); return false; }
        }
        if (!s.conn && !openVehicle(s)) return false;
        if (cfg_.inputSource == "ids") {
            Json m = msgOf("SetShiftMode");
            m["mode"] = prof.gearbox.type == TransmissionType::Automatic ? 3 : 0;   // realistic_automatic / realistic_manual
            if (s.conn->request(m, "ShiftModeSet", &err).isNull()) { fail("SetShiftMode failed for '" + s.vid + "': " + err); return false; }
        }
        s.track = BeamngTrack{};
        s.lightsSent.clear();
        s.selector = v.powertrain().state().autoMode ? v.powertrain().state().autoMode : 'P';
        s.punctured.assign(v.wheels().size(), false);
        s.fromBeamng = DriverInputs{};
    }
    bound_ = true;
    return true;
}

void BeamngBridge::step(World& world, const std::vector<DriverInputs>& inputs, double dt) {
    if (!ok()) return;
    if (!bound_ || world.tickCount() == 0 || slots_.size() != world.vehicles.size()) {
        if (!bind(world)) return;
    }
    std::string err;
    const std::size_t n = slots_.size();
    for (std::size_t i = 0; i < n; ++i) {
        Slot& s = slots_[i];
        Vehicle& v = *world.vehicles[i];
        const DriverInputs in = i < inputs.size() ? inputs[i] : DriverInputs{};
        if (in.autoSelector) s.selector = in.autoSelector;
        if (cfg_.inputSource == "ids") {
            if (s.conn->request(beamngControlMessage(in, v.profile(), cfg_, s.selector), "Controlled", &err).isNull()) { fail("Control failed for '" + s.vid + "': " + err); return; }
            Json lights = beamngLightsMessage(in);
            std::string ld = lights.dump();
            if (ld != s.lightsSent) {
                if (s.conn->request(lights, "LightsSet", &err).isNull()) { fail("SetLights failed for '" + s.vid + "': " + err); return; }
                s.lightsSent = ld;
            }
        }
        // instructor puncture fault -> deflate that tyre in BeamNG
        for (std::size_t w = 0; w < v.wheels().size() && w < s.punctured.size(); ++w) {
            if (v.wheels()[w].punctured && !s.punctured[w]) {
                Json m = msgOf("DeflateTire");
                m["wheelId"] = static_cast<int>(w);
                if (s.conn->request(m, "CompletedDeflateTire", &err).isNull()) { fail("DeflateTire failed: " + err); return; }
            }
            s.punctured[w] = v.wheels()[w].punctured;
        }
    }
    if (cfg_.lockstep) {
        Json m = msgOf("Step");
        m["count"] = 1;
        m["ack"] = true;
        if (game_.request(m, "Stepped", &err).isNull()) { fail("Step failed: " + err); return; }
    }
    for (std::size_t i = 0; i < n; ++i) {
        Slot& s = slots_[i];
        Json sensors = Json::object();
        sensors["state"] = msgOf("State");
        sensors["electrics"] = msgOf("Electrics");
        sensors["damage"] = msgOf("Damage");
        Json m = msgOf("SensorRequest");
        m["sensors"] = sensors;
        Json r = s.conn->request(m, "SensorData", &err);
        if (r.isNull()) { fail("SensorRequest failed for '" + s.vid + "': " + err); return; }
        const Json& d = r["data"];
        const Json& stj = d["state"].has("state") ? d["state"]["state"] : d["state"];
        const Json& el = d["electrics"].has("values") ? d["electrics"]["values"] : d["electrics"];
        double damage = -1;
        if (d["damage"].isNumber()) damage = d["damage"].num();
        else if (d["damage"].has("damage")) damage = d["damage"]["damage"].num(-1);
        Vehicle& v = *world.vehicles[i];
        s.fromBeamng = inputsFromBeamngElectrics(el, v.profile(), cfg_);
        const DriverInputs in = i < inputs.size() ? inputs[i] : DriverInputs{};
        applyBeamngState(world, static_cast<int>(i), BeamngVehicleState::fromSensor(stj), el, damage, in, cfg_, s.track, dt);
    }
}

DriverInputs BeamngBridge::driverInputs(int slot) const {
    if (slot < 0 || slot >= static_cast<int>(slots_.size())) return DriverInputs{};
    return slots_[static_cast<std::size_t>(slot)].fromBeamng;
}

void BeamngBridge::close() {
    std::string err;
    if (game_.valid() && cfg_.lockstep) game_.request(msgOf("Resume"), "Resumed", &err);
    for (auto& s : slots_) if (s.conn) s.conn->close();
    slots_.clear();
    game_.close();
    bound_ = false;
}

}  // namespace ids
