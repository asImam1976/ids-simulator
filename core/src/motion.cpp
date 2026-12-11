// IDS Engine - motion platform output: classical washout cueing and the vendor-neutral UDP feed (motion.h).
#include "ids/motion.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include "ids/math.h"

namespace ids {

static const char* kDofNames[kMotionDofs] = {"surge", "sway", "heave", "roll", "pitch", "yaw"};
const char* motionDofName(int dof) { return dof >= 0 && dof < kMotionDofs ? kDofNames[dof] : "?"; }

// ---------------------------------------------------------------- configuration

MotionConfig MotionConfig::fromJson(const Json& j, std::string* error) {
    MotionConfig c;
    auto fail = [&](const std::string& e) { if (error && error->empty()) *error = e; };
    c.name = j.get("name", c.name.c_str());
    c.tuningStatus = j.get("tuning_status", c.tuningStatus.c_str());
    c.slot = static_cast<int>(j.get("slot", 0.0));
    c.rateHz = clamp(j.get("rate_hz", c.rateHz), 1.0, 100.0);
    const Json& axes = j["axes"];
    for (int d = 0; d < kMotionDofs; ++d) {
        if (!axes.has(kDofNames[d])) continue;
        const Json& a = axes[kDofNames[d]];
        c.enabled[d] = a.getBool("enabled", c.enabled[d]);
        c.invert[d] = a.getBool("invert", c.invert[d]);
        if (d < 3) {
            c.limit[d] = a.get("limit_m", c.limit[d]);
            TranslationChannel& t = c.trans[d];
            t.scale = a.get("scale", t.scale); t.hpOmega = a.get("hp_omega", t.hpOmega);
            t.hpZeta = a.get("hp_zeta", t.hpZeta); t.returnOmega = a.get("return_omega", t.returnOmega);
            if (t.hpOmega <= 0 || t.hpZeta <= 0 || t.returnOmega <= 0) fail(std::string(kDofNames[d]) + ": hp_omega, hp_zeta and return_omega must be > 0");
        } else {
            c.limit[d] = deg2rad(a.get("limit_deg", rad2deg(c.limit[d])));
            RotationChannel& r = c.rot[d - 3];
            r.scale = a.get("scale", r.scale); r.hpOmega = a.get("hp_omega", r.hpOmega); r.hpZeta = a.get("hp_zeta", r.hpZeta);
            if (r.hpOmega <= 0 || r.hpZeta <= 0) fail(std::string(kDofNames[d]) + ": hp_omega and hp_zeta must be > 0");
        }
        if (c.limit[d] <= 0) fail(std::string(kDofNames[d]) + ": limit must be > 0");
    }
    if (j.has("tilt_coordination")) {
        const Json& t = j["tilt_coordination"];
        c.tiltCoordination = t.getBool("enabled", c.tiltCoordination);
        c.tiltScale = t.get("scale", c.tiltScale);
        c.tiltOmega = t.get("omega", c.tiltOmega);
        c.tiltZeta = t.get("zeta", c.tiltZeta);
        c.tiltRateLimit = deg2rad(t.get("rate_limit_deg_s", rad2deg(c.tiltRateLimit)));
        c.tiltMax = deg2rad(t.get("max_deg", rad2deg(c.tiltMax)));
        if (c.tiltOmega <= 0 || c.tiltZeta <= 0) fail("tilt_coordination: omega and zeta must be > 0");
    }
    if (j.has("input")) {
        const Json& i = j["input"];
        c.inputLowpassHz = i.get("lowpass_hz", c.inputLowpassHz);
        c.inputClampG = i.get("clamp_g", c.inputClampG);
        c.roadFeel = i.get("road_feel", c.roadFeel);
        if (c.inputLowpassHz <= 0 || c.inputClampG <= 0) fail("input: lowpass_hz and clamp_g must be > 0");
    }
    if (j.has("safety")) {
        const Json& s = j["safety"];
        c.startRampS = std::max(0.05, s.get("start_ramp_s", c.startRampS));
        c.stopRampS = std::max(0.05, s.get("stop_ramp_s", c.stopRampS));
        c.settleS = std::max(0.0, s.get("settle_s", c.settleS));
        c.softLimit = clamp(s.get("soft_limit", c.softLimit), 0.1, 1.0);
    }
    for (const Json& o : j["outputs"].items()) {
        MotionOutputSpec s;
        s.format = o.get("format", s.format.c_str());
        s.host = o.get("host", s.host.c_str());
        s.port = static_cast<int>(o.get("port", static_cast<double>(s.port)));
        s.separator = o.get("separator", s.separator.c_str());
        s.prefix = o.get("prefix", s.prefix.c_str());
        s.suffix = o.get("suffix", s.suffix.c_str());
        s.decimals = static_cast<int>(clamp(o.get("decimals", static_cast<double>(s.decimals)), 0.0, 9.0));
        for (const Json& f : o["fields"].items()) s.fields.push_back(f.str());
        if (s.format != "idsm" && s.format != "text") fail("outputs: format must be \"idsm\" or \"text\", not \"" + s.format + "\"");
        if (s.port <= 0 || s.port > 65535) fail("outputs: port must be 1..65535");
        if (s.format == "text") {
            if (s.fields.empty()) fail("outputs: a text output needs a \"fields\" list");
            const auto& names = motionFieldNames();
            for (auto& f : s.fields)
                if (std::find(names.begin(), names.end(), f) == names.end()) fail("outputs: unknown field \"" + f + "\"");
        }
        c.outputs.push_back(s);
    }
    if (c.outputs.empty()) fail("no \"outputs\": say where the motion packets go");
    if (c.slot < 0) fail("slot must be >= 0");
    return c;
}

MotionConfig MotionConfig::loadFile(const std::string& path, std::string* error) {
    try {
        return fromJson(Json::loadFile(path), error);
    } catch (const std::exception& e) {
        if (error) *error = path + ": " + e.what();
        return MotionConfig{};
    }
}

// ---------------------------------------------------------------- filters (Tustin)

static void designHp2(MotionCueing::Biquad& f, double w, double z, double dt) {
    double k = 2.0 / dt, a0 = k * k + 2 * z * w * k + w * w;
    f.b0 = k * k / a0; f.b1 = -2 * k * k / a0; f.b2 = k * k / a0;
    f.a1 = (2 * w * w - 2 * k * k) / a0; f.a2 = (k * k - 2 * z * w * k + w * w) / a0;
}
static void designLp2(MotionCueing::Biquad& f, double w, double z, double dt) {
    double k = 2.0 / dt, a0 = k * k + 2 * z * w * k + w * w;
    f.b0 = w * w / a0; f.b1 = 2 * w * w / a0; f.b2 = w * w / a0;
    f.a1 = (2 * w * w - 2 * k * k) / a0; f.a2 = (k * k - 2 * z * w * k + w * w) / a0;
}
static void designLp1(MotionCueing::FirstOrder& f, double w, double dt) {
    double k = 2.0 / dt, a0 = k + w;
    f.b0 = w / a0; f.b1 = w / a0; f.a1 = (w - k) / a0;
}
static void designHp1(MotionCueing::FirstOrder& f, double w, double dt) {
    double k = 2.0 / dt, a0 = k + w;
    f.b0 = k / a0; f.b1 = -k / a0; f.a1 = (w - k) / a0;
}
// Steady state for a constant input x: a high-pass outputs 0, a low-pass outputs x.
static void primeHp(MotionCueing::Biquad& f, double x) { f.x1 = f.x2 = x; f.y1 = f.y2 = 0; }
static void primeLp(MotionCueing::Biquad& f, double x) { f.x1 = f.x2 = f.y1 = f.y2 = x; }
static void primeHp(MotionCueing::FirstOrder& f, double x) { f.x1 = x; f.y1 = 0; }
static void primeLp(MotionCueing::FirstOrder& f, double x) { f.x1 = f.y1 = x; }

// ---------------------------------------------------------------- cueing

MotionCueing::MotionCueing(const MotionConfig& cfg) : cfg_(cfg) { reset(); }

void MotionCueing::reset() {
    for (auto& f : pre_) f.clear();
    for (auto& f : transHp_) f.clear();
    for (auto& f : transRet_) f.clear();
    for (auto& f : rotHp_) f.clear();
    for (auto& f : tiltLp_) f.clear();
    roadHp_.clear();
    vel_ = {}; pos_ = {}; ang_ = {}; tilt_ = {}; pose_ = {};
    gain_ = 0; held_ = 0; primed_ = false;
}

void MotionCueing::design(double dt) {
    dt_ = dt;
    double wIn = 2 * kPi * cfg_.inputLowpassHz;
    for (auto& f : pre_) designLp1(f, wIn, dt);
    for (int i = 0; i < 3; ++i) {
        designHp2(transHp_[i], cfg_.trans[i].hpOmega, cfg_.trans[i].hpZeta, dt);
        designHp1(transRet_[i], cfg_.trans[i].returnOmega, dt);
        designHp2(rotHp_[i], cfg_.rot[i].hpOmega, cfg_.rot[i].hpZeta, dt);
    }
    for (auto& f : tiltLp_) designLp2(f, cfg_.tiltOmega, cfg_.tiltZeta, dt);
    designHp2(roadHp_, 15.0, 0.7, dt);
}

static double softClip(double x, double limit, double knee) {
    double k = knee * limit, a = std::fabs(x);
    if (a <= k || limit - k <= 1e-9) return clamp(x, -limit, limit);
    double y = k + (limit - k) * std::tanh((a - k) / (limit - k));
    return x < 0 ? -y : y;
}

void MotionCueing::step(double dt, const MotionInput& in, bool active) {
    if (dt <= 0) return;
    if (std::fabs(dt - dt_) > 1e-12) design(dt);
    if (!active) {
        // Hold the last cue and fade it out; once at neutral, forget the filter history.
        gain_ = std::max(0.0, gain_ - dt / cfg_.stopRampS);
        if (gain_ <= 0) reset();
    } else {
        gain_ = std::min(1.0, gain_ + dt / cfg_.startRampS);
    }
    if (active) {
        const double gmax = cfg_.inputClampG * kGravity;
        double raw[7] = {clamp(in.specificForce[0], -gmax, gmax), clamp(in.specificForce[1], -gmax, gmax),
                         clamp(in.specificForce[2] - kGravity, -gmax, gmax),
                         in.angularVelocity[0], -in.angularVelocity[1], in.angularVelocity[2],   // roll, pitch (nose up), yaw rates
                         in.suspension};
        if (!primed_) {
            for (int i = 0; i < 7; ++i) primeLp(pre_[i], raw[i]);
            for (int i = 0; i < 3; ++i) {
                primeHp(transHp_[i], cfg_.trans[i].scale * raw[i]); primeHp(transRet_[i], 0);
                primeHp(rotHp_[i], cfg_.rot[i].scale * raw[3 + i]);
            }
            primeLp(tiltLp_[0], cfg_.tiltScale * raw[1]);
            primeLp(tiltLp_[1], cfg_.tiltScale * raw[0]);
            primeHp(roadHp_, raw[6]);
            vel_ = {}; pos_ = {}; ang_ = {}; tilt_ = {};
            primed_ = true;
        }
        double x[7];
        for (int i = 0; i < 7; ++i) x[i] = pre_[i].run(raw[i]);
        // translational channels: 3rd-order high-pass, then double integration to a displacement
        for (int i = 0; i < 3; ++i) {
            double a = transRet_[i].run(transHp_[i].run(cfg_.trans[i].scale * x[i]));
            vel_[i] += a * dt;
            pos_[i] += vel_[i] * dt;
            if (!cfg_.enabled[i]) { vel_[i] = 0; pos_[i] = 0; }
        }
        // rotational channels: 2nd-order high-pass on the rate, integrated to an angle
        for (int i = 0; i < 3; ++i) {
            ang_[i] += rotHp_[i].run(cfg_.rot[i].scale * x[3 + i]) * dt;
            if (!cfg_.enabled[3 + i]) ang_[i] = 0;
        }
        // tilt coordination: low-passed sway force -> roll, surge force -> pitch, rate limited
        for (int i = 0; i < 2; ++i) {
            double f = tiltLp_[i].run(cfg_.tiltScale * (i == 0 ? x[1] : x[0]));
            double target = cfg_.tiltCoordination ? clamp(std::asin(clamp(f / kGravity, -1.0, 1.0)), -cfg_.tiltMax, cfg_.tiltMax) : 0.0;
            double maxStep = cfg_.tiltRateLimit * dt;
            tilt_[i] += clamp(target - tilt_[i], -maxStep, maxStep);
        }
        double road = cfg_.roadFeel * roadHp_.run(x[6]);
        std::array<double, kMotionDofs> p{{pos_[0], pos_[1], pos_[2] + road, ang_[0] + tilt_[0], ang_[1] + tilt_[1], ang_[2]}};
        if (!cfg_.enabled[kHeave]) p[kHeave] = 0;
        if (!cfg_.enabled[kRoll]) p[kRoll] = 0;
        if (!cfg_.enabled[kPitch]) p[kPitch] = 0;
        for (int d = 0; d < kMotionDofs; ++d) pose_[d] = softClip(p[d], cfg_.limit[d], cfg_.softLimit);
    }
    // fade: smoothstep of the gain so the platform eases in and out
    double s = gain_ * gain_ * (3 - 2 * gain_);
    if (!active && gain_ <= 0) pose_ = {};
    held_ = s;
}

std::array<double, kMotionDofs> MotionCueing::output() const {
    std::array<double, kMotionDofs> o{};
    for (int d = 0; d < kMotionDofs; ++d) o[d] = (cfg_.invert[d] ? -1.0 : 1.0) * pose_[d] * held_;
    return o;
}

std::array<double, kMotionDofs> MotionCueing::normalized() const {
    auto o = output();
    for (int d = 0; d < kMotionDofs; ++d) o[d] = cfg_.limit[d] > 0 ? clamp(o[d] / cfg_.limit[d], -1.0, 1.0) : 0.0;
    return o;
}

// ---------------------------------------------------------------- packets

const std::vector<std::string>& motionFieldNames() {
    static const std::vector<std::string> n = {
        "surge", "sway", "heave", "roll", "pitch", "yaw",
        "surge_n", "sway_n", "heave_n", "roll_n", "pitch_n", "yaw_n",
        "accel_x", "accel_y", "accel_z", "roll_rate", "pitch_rate", "yaw_rate",
        "vehicle_roll", "vehicle_pitch", "vehicle_yaw", "speed_kph", "rpm", "gear", "gain", "status", "sequence", "time"};
    return n;
}

std::string motionTextLine(const MotionOutputSpec& spec, const MotionCueing& cue, const MotionFrame& f, std::uint32_t seq) {
    auto p = cue.output();
    auto n = cue.normalized();
    std::string out = spec.prefix;
    char b[64];
    for (std::size_t i = 0; i < spec.fields.size(); ++i) {
        const std::string& k = spec.fields[i];
        double v = 0; bool integer = false;
        if (k == "surge") v = p[kSurge]; else if (k == "sway") v = p[kSway]; else if (k == "heave") v = p[kHeave];
        else if (k == "roll") v = rad2deg(p[kRoll]); else if (k == "pitch") v = rad2deg(p[kPitch]); else if (k == "yaw") v = rad2deg(p[kYaw]);
        else if (k == "surge_n") v = n[kSurge]; else if (k == "sway_n") v = n[kSway]; else if (k == "heave_n") v = n[kHeave];
        else if (k == "roll_n") v = n[kRoll]; else if (k == "pitch_n") v = n[kPitch]; else if (k == "yaw_n") v = n[kYaw];
        else if (k == "accel_x") v = f.input.specificForce[0]; else if (k == "accel_y") v = f.input.specificForce[1];
        else if (k == "accel_z") v = f.input.specificForce[2];
        else if (k == "roll_rate") v = rad2deg(f.input.angularVelocity[0]);
        else if (k == "pitch_rate") v = -rad2deg(f.input.angularVelocity[1]);
        else if (k == "yaw_rate") v = rad2deg(f.input.angularVelocity[2]);
        else if (k == "vehicle_roll") v = rad2deg(f.attitude[0]); else if (k == "vehicle_pitch") v = rad2deg(f.attitude[1]);
        else if (k == "vehicle_yaw") v = rad2deg(f.attitude[2]);
        else if (k == "speed_kph") v = f.speed * 3.6; else if (k == "rpm") v = f.engineRpm;
        else if (k == "gear") { v = f.gear; integer = true; }
        else if (k == "gain") v = cue.gain();
        else if (k == "status") { v = f.status; integer = true; }
        else if (k == "sequence") { v = seq; integer = true; }
        else if (k == "time") v = f.time;
        if (integer) std::snprintf(b, sizeof b, "%lld", static_cast<long long>(v));
        else std::snprintf(b, sizeof b, "%.*f", spec.decimals, v);
        if (i) out += spec.separator;
        out += b;
    }
    out += spec.suffix;
    return out;
}

MotionPacketV1 motionPacket(const MotionCueing& cue, const MotionFrame& f, std::uint32_t seq) {
    MotionPacketV1 m{};
    std::memcpy(m.magic, "IDSM", 4);
    m.sequence = seq;
    m.status = f.status | (cue.gain() < 1.0 ? 16u : 0u);
    m.time = float(f.time);
    auto p = cue.output();
    auto n = cue.normalized();
    for (int d = 0; d < kMotionDofs; ++d) { m.pose[d] = float(p[d]); m.normalized[d] = float(n[d]); }
    for (int i = 0; i < 3; ++i) {
        m.specificForce[i] = float(f.input.specificForce[i]);
        m.angularVelocity[i] = float(f.input.angularVelocity[i]);
        m.vehicleAttitude[i] = float(f.attitude[i]);
    }
    m.speed = float(f.speed); m.engineRpm = float(f.engineRpm); m.gear = float(f.gear);
    m.gain = float(cue.gain());
    return m;
}

// ---------------------------------------------------------------- link

MotionLink::MotionLink(const MotionConfig& cfg) : cfg_(cfg), cue_(cfg) {}

MotionLink::~MotionLink() {
    if (socks_.empty()) return;
    // Tell the motion software the station is closing; the pose is neutral. It must park the platform.
    MotionCueing parked(cfg_);
    MotionFrame f = last_;
    f.status |= 32u;
    send(f, &parked);
}

bool MotionLink::open(std::string* error) {
    socks_.clear();
    for (std::size_t i = 0; i < cfg_.outputs.size(); ++i) {
        auto s = std::make_unique<UdpSocket>();
        if (!s->open()) { if (error) *error = "cannot open a UDP socket for motion output"; return false; }
        socks_.push_back(std::move(s));
    }
    return true;
}

void MotionLink::step(double dt, const MotionFrame& f, bool active) {
    cue_.step(dt, f.input, active);
    last_ = f;
    sendAccum_ += dt;
    double period = 1.0 / cfg_.rateHz;
    if (sendAccum_ + 1e-9 >= period) {
        sendAccum_ = std::fmod(sendAccum_ + 1e-9, period);
        send(f, &cue_);
    }
}

void MotionLink::send(const MotionFrame& f, const MotionCueing* cue) {
    for (std::size_t i = 0; i < cfg_.outputs.size() && i < socks_.size(); ++i) {
        const MotionOutputSpec& o = cfg_.outputs[i];
        if (o.format == "idsm") {
            MotionPacketV1 m = motionPacket(*cue, f, seq_);
            socks_[i]->sendTo(o.host, o.port, &m, sizeof m);
        } else {
            std::string line = motionTextLine(o, *cue, f, seq_);
            socks_[i]->sendTo(o.host, o.port, line.data(), line.size());
        }
    }
    ++seq_;
}

}  // namespace ids
