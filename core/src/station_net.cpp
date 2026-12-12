#include "ids/station_net.h"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <thread>
#include "ids/session.h"

namespace ids {

static double nowS() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

StationInputPacket encodeInputs(const DriverInputs& in, std::uint32_t seq, std::uint32_t generation) {
    StationInputPacket p{};
    std::memcpy(p.magic, "IDSI", 4);
    p.sequence = seq; p.generation = generation;
    p.steeringWheelDeg = static_cast<float>(in.steeringWheelDeg);
    p.throttle = static_cast<float>(in.throttle); p.brake = static_cast<float>(in.brake);
    p.clutch = static_cast<float>(in.clutch); p.handbrake = static_cast<float>(in.handbrake);
    p.gear = static_cast<std::int8_t>(in.gear);
    p.autoSelector = in.autoSelector;
    std::uint16_t b = 0;
    bool bits[15] = {in.shiftUp, in.shiftDown, in.ignition, in.starter, in.indicatorLeft, in.indicatorRight, in.horn, in.hazard,
                     in.seatbelt, in.mirrorCheckLeft, in.mirrorCheckRight, in.mirrorCheckCentre, in.headlights, in.highBeam, in.fogLights};
    for (int i = 0; i < 15; ++i) if (bits[i]) b |= static_cast<std::uint16_t>(1u << i);
    p.buttons = b;
    p.wipers = static_cast<std::uint8_t>(std::max(0, std::min(3, in.wipers)));
    p.lights2 = static_cast<std::uint8_t>((in.blackout ? 1u : 0u) | (in.nightVision ? 2u : 0u) |
                                          (static_cast<unsigned>(std::max(-1, std::min(2, in.transfer)) + 1) << 2) | (in.diffLock ? 16u : 0u));
    return p;
}

DriverInputs decodeInputs(const StationInputPacket& p) {
    DriverInputs in;
    auto c01 = [](float v) { return std::isfinite(v) ? clamp(static_cast<double>(v), 0.0, 1.0) : 0.0; };
    in.steeringWheelDeg = std::isfinite(p.steeringWheelDeg) ? clamp(static_cast<double>(p.steeringWheelDeg), -1800.0, 1800.0) : 0.0;
    in.throttle = c01(p.throttle); in.brake = c01(p.brake); in.clutch = c01(p.clutch); in.handbrake = c01(p.handbrake);
    in.gear = std::max(-1, std::min(8, static_cast<int>(p.gear)));
    char a = p.autoSelector;
    in.autoSelector = (a == 'P' || a == 'R' || a == 'N' || a == 'D') ? a : 0;
    auto bit = [&](int i) { return (p.buttons >> i) & 1u; };
    in.shiftUp = bit(0); in.shiftDown = bit(1); in.ignition = bit(2); in.starter = bit(3);
    in.indicatorLeft = bit(4); in.indicatorRight = bit(5); in.horn = bit(6); in.hazard = bit(7);
    in.seatbelt = bit(8); in.mirrorCheckLeft = bit(9); in.mirrorCheckRight = bit(10); in.mirrorCheckCentre = bit(11); in.headlights = bit(12);
    in.highBeam = bit(13); in.fogLights = bit(14); in.wipers = std::min<int>(p.wipers, 3);
    in.blackout = p.lights2 & 1u; in.nightVision = p.lights2 & 2u;
    in.transfer = static_cast<int>((p.lights2 >> 2) & 3u) - 1; in.diffLock = p.lights2 & 16u;
    return in;
}

template <class T> static void put(std::string& s, const T& v) { s.append(reinterpret_cast<const char*>(&v), sizeof v); }

std::string encodeWorldSnapshot(const Session& s, int receiverSlot, std::uint32_t seq) {
    WorldSnapshotHeader h{};
    std::memcpy(h.magic, "IDSW", 4);
    h.sequence = seq; h.generation = static_cast<std::uint32_t>(s.generation());
    h.tick = static_cast<std::uint32_t>(s.world.tickCount()); h.time = static_cast<float>(s.world.time());
    h.status = (s.paused ? 1u : 0u) | (s.emergencyStop ? 2u : 0u) | (s.finished() ? 4u : 0u) |
               (static_cast<std::uint32_t>(s.world.terrain.controls().mode()) << 3);   // bits 3-4: signal mode
    h.slot = static_cast<std::uint8_t>(receiverSlot); h.slots = static_cast<std::uint8_t>(s.slots());
    std::vector<SnapshotVehicle> cars; std::vector<SnapshotPedestrian> peds;
    for (auto& c : s.traffic.vehicles()) {
        if (!c.active) continue;
        SnapshotVehicle v{};
        v.id = static_cast<std::uint16_t>(c.id); v.kind = static_cast<std::uint8_t>(c.kind);
        v.flags = static_cast<std::uint8_t>((c.crashed ? 1 : 0) | (c.accel < -1.0 ? 2 : 0) | ((c.colour & 15) << 4));
        v.x = float(c.pos.x); v.y = float(c.pos.y); v.z = float(c.pos.z); v.yaw = float(c.yaw); v.speed = float(c.speed);
        v.trailerYaw = float(c.trailerYaw);
        cars.push_back(v);
    }
    for (auto& p : s.traffic.pedestrians()) {
        if (!p.active) continue;
        SnapshotPedestrian q{};
        q.id = static_cast<std::uint16_t>(p.id); q.state = static_cast<std::uint8_t>(p.state); q.colour = static_cast<std::uint8_t>(p.colour);
        q.x = float(p.pos.x); q.y = float(p.pos.y); q.z = float(p.pos.z); q.yaw = float(p.yaw);
        peds.push_back(q);
    }
    h.vehicles = static_cast<std::uint16_t>(cars.size()); h.pedestrians = static_cast<std::uint16_t>(peds.size());
    const Environment& e = s.env;
    h.timeOfDay = float(e.timeOfDay); h.rain = float(e.rain); h.fogM = float(e.fogM); h.hazeM = float(e.hazeM);
    h.wetness = float(e.wetness); h.waterFilmMm = float(e.waterFilmMm()); h.dayOfYear = static_cast<std::uint16_t>(e.dayOfYear);
    h.envFlags = static_cast<std::uint8_t>((e.streetLights ? 1 : 0) | (s.traffic.headlightsOn() ? 2 : 0));
    h.moon = static_cast<std::uint8_t>(std::lround(clamp(e.moonlight, 0.0, 1.0) * 255.0));
    std::string out;
    out.reserve(sizeof h + cars.size() * sizeof(SnapshotVehicle) + peds.size() * sizeof(SnapshotPedestrian));
    put(out, h);
    for (auto& c : cars) put(out, c);
    for (auto& p : peds) put(out, p);
    return out;
}

std::string encodeVehicleState(const Session& s, int slot, std::uint32_t seq) {
    const Vehicle& v = *s.world.vehicles[static_cast<std::size_t>(slot)];
    const auto& ps = v.powertrain().state();
    const auto& in = s.lastInputsOf(slot);
    const Assessor& a = s.assessorOf(slot);
    VehicleStatePacketHeader h{};
    std::memcpy(h.magic, "IDSB", 4);
    h.sequence = seq; h.generation = static_cast<std::uint32_t>(s.generation());
    h.slot = static_cast<std::uint8_t>(slot);
    const Vehicle* tr = v.trailer();
    h.wheels = static_cast<std::uint8_t>(v.wheels().size() + (tr ? tr->wheels().size() : 0));
    h.nodes = static_cast<std::uint16_t>(v.body().nodes.size() + (tr ? tr->body().nodes.size() : 0));
    const HitchState& hs = v.hitch();
    bool f[19] = {a.finished(), a.passed(), s.inputFaultOf(slot), ps.ignition, ps.running, ps.springBrakesApplied, ps.lowAirWarning,
                  v.faults().absFailure, v.faults().oilPressureWarning, v.faults().overheatWarning, in.handbrake > 0.5, in.seatbelt,
                  in.indicatorLeft, in.indicatorRight, in.hazard,
                  tr && hs.coupled, tr && hs.linesConnected, tr && hs.trailerBrake, tr && hs.dropped};
    for (int i = 0; i < 19; ++i) if (f[i]) h.flags |= 1u << i;
    h.legs = static_cast<std::uint8_t>(std::lround(clamp(hs.legs, 0.0, 1.0) * 255));
    const DriverInputs& lamps = v.lastInputs();   // the lamps as lit (the blackout switch keeps the white ones dark)
    if (lamps.headlights) h.flags |= 1u << 19;
    if (lamps.highBeam) h.flags |= 1u << 20;
    if (lamps.fogLights) h.flags |= 1u << 21;
    h.flags |= static_cast<std::uint32_t>(std::max(0, std::min(3, in.wipers))) << 22;
    if (in.horn) h.flags |= 1u << 24;
    if (!s.examOf(slot).empty()) h.flags |= 1u << 25;
    if (in.blackout) h.flags |= 1u << 26;
    if (in.nightVision) h.flags |= 1u << 27;
    h.score = float(a.score()); h.passMark = float(s.lessonOf(slot).passMark);
    h.payloadKg = float(v.payload()); h.airPressureBar = float(ps.airPressureBar);
    h.autoMode = ps.autoMode;
    h.surface = static_cast<std::uint8_t>(v.wheels().empty() ? 0 : static_cast<int>(v.wheels()[0].surface));
    if (v.profile().transfer.present)   // four-wheel drive: bit 7 present, bits 0-1 mode, bit 2 rear diff locked, bit 3 change pending
        h.pad = static_cast<std::uint8_t>(0x80u | static_cast<unsigned>(v.transfer().mode & 3) | (v.transfer().rearLocked ? 4u : 0u) | (v.transfer().pending ? 8u : 0u));
    TelemetryPacketV1 tel = s.telemetryPacket(slot);
    std::string out;
    out.reserve(sizeof h + sizeof tel + v.body().nodes.size() * 12 + v.wheels().size() * 12);
    put(out, h); put(out, tel);
    for (auto& n : v.body().nodes) { put(out, float(n.pos.x)); put(out, float(n.pos.y)); put(out, float(n.pos.z)); }
    if (tr) for (auto& n : tr->body().nodes) { put(out, float(n.pos.x)); put(out, float(n.pos.y)); put(out, float(n.pos.z)); }
    for (auto& w : v.wheels()) { put(out, float(w.steerAngle)); put(out, float(std::fmod(w.spinAngle, 2 * kPi))); put(out, float(w.compression)); }
    if (tr) for (auto& w : tr->wheels()) { put(out, float(w.steerAngle)); put(out, float(std::fmod(w.spinAngle, 2 * kPi))); put(out, float(w.compression)); }
    return out;
}

// ---------------------------------------------------------------- station client

bool StationClient::connect(const std::string& host, int port) {
    host_ = host; port_ = port;
    return sock_.open();
}

void StationClient::sendInputs(const DriverInputs& in) {
    StationInputPacket p = encodeInputs(in, ++seq_, generation_);
    sock_.sendTo(host_, port_, &p, sizeof p);
}

Json StationClient::request(const std::string& cmd, double timeoutS) {
    sock_.sendTo(host_, port_, cmd.data(), cmd.size());
    double t0 = nowS();
    static thread_local std::vector<char> buf(65536);
    while (nowS() - t0 < timeoutS) {
        std::string from; int fp = 0;
        int n = sock_.receive(buf.data(), buf.size() - 1, &from, &fp);
        if (n > 0 && buf[0] == '{') {
            try { return Json::parse(std::string(buf.data(), static_cast<std::size_t>(n))); } catch (const std::exception&) {}
        }
        if (n <= 0) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    Json r = Json::object(); r["ok"] = false; r["error"] = "no reply from host";
    return r;
}

void StationClient::requestLog() {
    std::string cmd = "log " + std::to_string(logNext_);
    sock_.sendTo(host_, port_, cmd.data(), cmd.size());
}

bool StationClient::connected() const { return nowS() - lastPacket_ < 1.0; }

bool StationClient::poll(Session& mirror) {
    static thread_local std::vector<char> buf(65536);
    bool any = false;
    std::string from; int fp = 0;
    for (int n; (n = sock_.receive(buf.data(), buf.size(), &from, &fp)) > 0;) {
        const char* b = buf.data();
        if (b[0] == '{') {
            try {
                Json j = Json::parse(std::string(b, static_cast<std::size_t>(n)));
                if (j.has("lines")) {
                    double gen = j.get("generation", 0.0);
                    std::size_t fromIdx = static_cast<std::size_t>(j.get("from", 0.0));
                    if (gen != logGeneration_ || fromIdx == 0) { if (fromIdx == 0) log_.clear(); logGeneration_ = gen; }
                    if (fromIdx == log_.size()) for (auto& l : j["lines"].items()) log_.push_back(l.str());
                    logNext_ = log_.size();
                }
            } catch (const std::exception&) {}
            continue;
        }
        if (n >= static_cast<int>(sizeof(WorldSnapshotHeader)) && std::memcmp(b, "IDSW", 4) == 0) {
            WorldSnapshotHeader h; std::memcpy(&h, b, sizeof h);
            std::size_t need = sizeof h + h.vehicles * sizeof(SnapshotVehicle) + h.pedestrians * sizeof(SnapshotPedestrian);
            if (static_cast<std::size_t>(n) < need) continue;
            if (h.generation != generation_) { if (generation_ != 0) generationChanged_ = true; generation_ = h.generation; }
            slot_ = h.slot; hostTime_ = h.time; status_ = h.status;
            lastPacket_ = nowS();
            if (slotStatus_.size() != h.slots) { slotStatus_.resize(h.slots); payload_.resize(h.slots); }
            std::vector<TrafficVehicle> cars; std::vector<Pedestrian> peds;
            const char* p = b + sizeof h;
            for (int i = 0; i < h.vehicles; ++i, p += sizeof(SnapshotVehicle)) {
                SnapshotVehicle sv; std::memcpy(&sv, p, sizeof sv);
                TrafficVehicle c; TrafficSystem::setKind(c, sv.kind);
                c.id = sv.id; c.active = true; c.crashed = sv.flags & 1; c.accel = (sv.flags & 2) ? -2.0 : 0.0; c.colour = sv.flags >> 4;
                c.pos = {sv.x, sv.y, sv.z}; c.yaw = sv.yaw; c.speed = sv.speed; c.trailerYaw = sv.trailerYaw;
                cars.push_back(c);
            }
            for (int i = 0; i < h.pedestrians; ++i, p += sizeof(SnapshotPedestrian)) {
                SnapshotPedestrian sp; std::memcpy(&sp, p, sizeof sp);
                Pedestrian q; q.id = sp.id; q.active = true; q.state = static_cast<Pedestrian::State>(std::min<int>(sp.state, 3)); q.colour = sp.colour;
                q.pos = {sp.x, sp.y, sp.z}; q.yaw = sp.yaw;
                peds.push_back(q);
            }
            mirror.traffic.setRemote(cars, peds);
            mirror.traffic.setRemoteHeadlights(h.envFlags & 2u);
            Environment& e = mirror.env;
            e.timeOfDay = h.timeOfDay; e.rain = h.rain; e.fogM = h.fogM; e.hazeM = h.hazeM; e.wetness = h.wetness;
            e.dayOfYear = h.dayOfYear; e.streetLights = h.envFlags & 1u; e.moonlight = h.moon / 255.0;
            mirror.world.terrain.setWetness(h.wetness); mirror.world.terrain.setWaterFilm(h.waterFilmMm);
            mirror.paused = h.status & 3u;
            mirror.emergencyStop = h.status & 2u;
            mirror.world.terrain.controls().setMode(static_cast<SignalMode>(std::min<std::uint32_t>((h.status >> 3) & 3u, 2u)));
            any = true;
            continue;
        }
        if (n >= static_cast<int>(sizeof(VehicleStatePacketHeader) + sizeof(TelemetryPacketV1)) && std::memcmp(b, "IDSB", 4) == 0) {
            VehicleStatePacketHeader h; std::memcpy(&h, b, sizeof h);
            if (h.generation != generation_ || h.slot >= mirror.world.vehicles.size()) continue;
            std::size_t need = sizeof h + sizeof(TelemetryPacketV1) + h.nodes * 12u + h.wheels * 12u;
            if (static_cast<std::size_t>(n) < need) continue;
            Vehicle& v = *mirror.world.vehicles[h.slot];
            std::size_t wantNodes = v.body().nodes.size() + (v.trailer() ? v.trailer()->body().nodes.size() : 0);
            std::size_t wantWheels = v.wheels().size() + (v.trailer() ? v.trailer()->wheels().size() : 0);
            if (h.nodes != wantNodes || h.wheels != wantWheels) continue;   // different vehicle data on this PC
            TelemetryPacketV1 t; std::memcpy(&t, b + sizeof h, sizeof t);
            const char* p = b + sizeof h + sizeof t;
            std::vector<Vec3> nodes(h.nodes);
            for (auto& q : nodes) { float f[3]; std::memcpy(f, p, 12); p += 12; q = {f[0], f[1], f[2]}; }
            std::vector<std::array<double, 3>> wheels(h.wheels);
            for (auto& w : wheels) { float f[3]; std::memcpy(f, p, 12); p += 12; w = {f[0], f[1], f[2]}; }
            VehicleTelemetry vt;
            vt.time = t.time;
            vt.position = {t.position[0], t.position[1], t.position[2]};
            vt.velocity = {t.velocity[0], t.velocity[1], t.velocity[2]};
            vt.yaw = t.yaw; vt.pitch = t.pitch; vt.roll = t.roll;
            vt.accelBody = {t.accelBody[0], t.accelBody[1], t.accelBody[2]};
            vt.angVelBody = {t.angVelBody[0], t.angVelBody[1], t.angVelBody[2]};
            vt.speed = t.speed; vt.speedKph = t.speed * 3.6;
            vt.forwardSpeed = vt.velocity.x * std::cos(vt.yaw) + vt.velocity.y * std::sin(vt.yaw);
            vt.steeringWheelDeg = t.steeringWheelDeg; vt.ffbTorqueNm = t.ffbTorqueNm;
            DriverInputs in;
            in.throttle = t.throttle; in.brake = t.brake; in.clutch = t.clutch;
            in.handbrake = (h.flags >> 10) & 1u ? 1.0 : 0.0; in.seatbelt = (h.flags >> 11) & 1u;
            in.indicatorLeft = (h.flags >> 12) & 1u; in.indicatorRight = (h.flags >> 13) & 1u; in.hazard = (h.flags >> 14) & 1u;
            in.headlights = (h.flags >> 19) & 1u; in.highBeam = (h.flags >> 20) & 1u; in.fogLights = (h.flags >> 21) & 1u;
            in.wipers = static_cast<int>((h.flags >> 22) & 3u); in.horn = (h.flags >> 24) & 1u;
            in.blackout = (h.flags >> 26) & 1u; in.nightVision = (h.flags >> 27) & 1u;
            v.applyRemoteState(nodes, wheels, vt, in);
            if (h.pad & 0x80u) v.setRemoteTransfer(h.pad & 3u, (h.pad & 4u) != 0);
            auto& ps = v.powertrain().state();
            ps.engineRpm = t.engineRpm; ps.gear = t.gear; ps.autoMode = h.autoMode;
            ps.ignition = (h.flags >> 3) & 1u; ps.running = (h.flags >> 4) & 1u; ps.springBrakesApplied = (h.flags >> 5) & 1u;
            ps.lowAirWarning = (h.flags >> 6) & 1u; ps.airPressureBar = h.airPressureBar;
            v.faults().absFailure = (h.flags >> 7) & 1u; v.faults().oilPressureWarning = (h.flags >> 8) & 1u; v.faults().overheatWarning = (h.flags >> 9) & 1u;
            if (v.trailer()) {
                HitchState& hs = v.hitch();
                hs.coupled = (h.flags >> 15) & 1u; hs.linesConnected = (h.flags >> 16) & 1u; hs.trailerBrake = (h.flags >> 17) & 1u;
                hs.dropped = (h.flags >> 18) & 1u; hs.legs = hs.legsTarget = h.legs / 255.0;
            }
            if (h.slot < slotStatus_.size()) { slotStatus_[h.slot].score = h.score; slotStatus_[h.slot].passMark = h.passMark; slotStatus_[h.slot].flags = h.flags; payload_[h.slot] = h.payloadKg; }
            if (h.slot == slot_) mirror.setInputFault(h.slot, (h.flags >> 2) & 1u);
            any = true;
        }
    }
    return any;
}

}  // namespace ids
