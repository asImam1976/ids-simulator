#include "ids/recovery.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include "ids/world.h"

namespace ids {

static std::string joinDir(const std::string& dir, const std::string& rel) {
    if (rel.empty() || rel[0] == '/' || (rel.size() > 1 && rel[1] == ':')) return rel;
    return dir + "/" + rel;
}

WinchSpec WinchSpec::fromJson(const Json& j, const WinchSpec& d) {
    WinchSpec w = d;
    if (!j.isObject()) return w;
    w.fitted = j.getBool("fitted", true);
    w.ratedKg = j.get("rated_kg", d.ratedKg);
    w.cableM = j.get("cable_m", d.cableM);
    w.lineSpeedNoLoad = j.get("line_speed_no_load_mps", d.lineSpeedNoLoad);
    w.lineSpeedFull = j.get("line_speed_full_load_mps", d.lineSpeedFull);
    w.x = j.get("x", d.x);
    w.height = j.get("height", d.height);
    w.reserveM = j.get("reserve_m", d.reserveM);
    w.breakFactor = j.get("break_factor", d.breakFactor);
    w.cableEA = j.get("cable_ea_n", d.cableEA);
    w.status = j.get("status", d.status.c_str());
    return w;
}

void Recovery::clear() { *this = Recovery{}; }

void Recovery::event(World& w, const std::string& type, const std::string& detail, double value) {
    w.pushEvent({w.time(), type, detail, value, trainee_});
}

double Recovery::fairleadX(const Vehicle& v) const {
    return winch_.x < 1e8 ? winch_.x : v.profile().length * 0.5 - 0.1;
}

bool Recovery::setup(const Json& b, World& world, const std::string& dataDir, int trainee, std::string* error) {
    clear();
    if (!b.isObject() || static_cast<int>(world.vehicles.size()) <= trainee) return true;
    enabled_ = true;
    trainee_ = trainee;
    Vehicle& tv = *world.vehicles[static_cast<std::size_t>(trainee)];
    // winch: the vehicle profile's block, overridden by the lesson's
    winch_ = WinchSpec::fromJson(tv.profile().raw["winch"], WinchSpec{});
    if (b.has("winch")) winch_ = WinchSpec::fromJson(b["winch"], winch_);
    maxAngleDeg_ = b["winch"].get("max_fleet_angle_deg", 15.0);
    if (winch_.fitted) fairleadNodes_ = tv.nearestChassisNodes({fairleadX(tv), 0, winch_.height}, 4);
    for (auto& a : b["anchors"].items()) {
        RecoveryAnchor A;
        A.id = a.get("id", ("anchor" + std::to_string(anchors_.size() + 1)).c_str());
        A.kind = a.get("kind", "tree");
        A.x = a["position"][0].num(); A.y = a["position"][1].num();
        A.height = a.get("height", 0.6);
        A.ratedKg = a.get("rated_kg", 0.0);
        anchors_.push_back(A);
    }
    // casualty and tow line
    const Json& c = b["casualty"];
    if (c.isObject()) {
        casualtyPath_ = joinDir(dataDir, c.get("vehicle", "vehicles/toyota_hilux.json"));
        VehicleProfile p;
        try { p = VehicleProfile::loadFile(casualtyPath_); }
        catch (const std::exception& e) { if (error) *error = std::string("recovery casualty: ") + e.what(); enabled_ = false; return false; }
        casualty_ = std::make_unique<Vehicle>(p);
        casualty_->spawn(world.terrain, c["position"][0].num(), c["position"][1].num(), deg2rad(c.get("heading_deg", 0.0)));
        bool anyFault = false;
        for (auto& f : c["faults"].items()) {
            std::string fs = f.str("");
            anyFault = true;
            if (fs == "engine_failure") casualty_->faults().engineFailure = true;
            else if (fs == "brake_failure") casualty_->faults().brakeFailure = true;
            else if (fs == "assist_loss") casualty_->faults().steeringAssistLoss = true;
            else if (fs.rfind("puncture", 0) == 0) casualty_->puncture(std::atoi(fs.c_str() + 8));
        }
        if (!anyFault && !c.has("faults")) casualty_->faults().engineFailure = true;   // a broken-down vehicle
        steersmanReaction_ = c.get("steersman_reaction_s", 0.6);
        const VehicleProfile& cp = casualty_->profile();
        towNodesA_ = tv.nearestChassisNodes({-tv.profile().length * 0.5 + 0.1, 0, 0.5}, 4);
        towNodesB_ = casualty_->nearestChassisNodes({cp.length * 0.5 - 0.1, 0, 0.5}, 4);
    }
    const Json& t = b["tow"];
    tow_.type = t.get("type", tow_.type.c_str());
    tow_.lengthM = t.get("length_m", tow_.type == "bar" ? 2.5 : tow_.lengthM);
    tow_.breakingKg = t.get("breaking_kg", tow_.breakingKg);
    tow_.snatchFraction = t.get("snatch_fraction", tow_.snatchFraction);
    tow_.stretchAtBreak = t.get("stretch_at_break", tow_.stretchAtBreak);
    if (casualty_ && t.getBool("attached", false)) {
        towOn_ = true;
        barRest_ = (nodesPos(tv, towNodesA_) - nodesPos(*casualty_, towNodesB_)).length();
        casualty_->powertrain().state().ignition = true;
    }
    return true;
}

Vec3 Recovery::nodesPos(const Vehicle& v, const std::vector<int>& n) const {
    Vec3 p; for (int i : n) p += v.body().nodes[static_cast<std::size_t>(i)].pos;
    return n.empty() ? v.position() : p / static_cast<double>(n.size());
}

Vec3 Recovery::nodesVel(const Vehicle& v, const std::vector<int>& n) const {
    Vec3 p; for (int i : n) p += v.body().nodes[static_cast<std::size_t>(i)].vel;
    return n.empty() ? Vec3{} : p / static_cast<double>(n.size());
}

Vec3 Recovery::anchorPoint(const World& w, const RecoveryAnchor& a) const {
    return {a.x, a.y, w.terrain.height(a.x, a.y) + a.height};
}

// ------------------------------------------------------------------ commands

bool Recovery::command(const std::string& cmd, const std::string& args, World& world, std::string* error) {
    auto fail = [&](const std::string& e) { if (error) *error = e; return false; };
    if (!enabled_ || static_cast<int>(world.vehicles.size()) <= trainee_) return fail("this lesson has no recovery equipment");
    Vehicle& tv = *world.vehicles[static_cast<std::size_t>(trainee_)];
    std::istringstream is(args);
    std::string a; is >> a;
    double speed = tv.telemetry().speed;
    if (cmd == "winch") {
        if (!winch_.fitted) return fail("no winch fitted");
        if (a == "attach") {
            if (winchOn_) return fail("winch already attached");
            if (speed > 0.3) return fail("stop the vehicle before the crew rigs the winch");
            std::string id, opt; is >> id >> opt;
            if (id == "block") { opt = id; id.clear(); }
            bool block = opt == "block";
            Vec3 f = nodesPos(tv, fairleadNodes_);
            double usable = winch_.cableM - winch_.reserveM;
            int best = -1; double bestD = 1e18;
            for (std::size_t i = 0; i < anchors_.size(); ++i) {
                if (!id.empty() && anchors_[i].id != id) continue;
                double d = (anchorPoint(world, anchors_[i]) - f).length();
                if (d < bestD) { bestD = d; best = static_cast<int>(i); }
            }
            if (best < 0) return fail(id.empty() ? "no anchor on this map" : "no anchor " + id);
            double need = bestD * (block ? 2 : 1);
            if (need > usable) {
                char b[160]; std::snprintf(b, sizeof b, "anchor %s out of reach: needs %.1f m of cable, %.1f m usable", anchors_[static_cast<std::size_t>(best)].id.c_str(), need, usable);
                return fail(b);
            }
            winchOn_ = true; doubled_ = block; anchor_ = best;
            cableOut_ = need + 0.2;   // laid out with a little slack
            winchMode_ = "hold";
            stallFlag_ = angleFlag_ = overrunFlag_ = engineFlag_ = drumFlag_ = false;
            event(world, "winch_attached", anchors_[static_cast<std::size_t>(best)].id + (block ? " through a snatch block" : ""), bestD);
            return true;
        }
        if (!winchOn_) return fail("winch not attached");
        if (a == "in" || a == "out" || a == "stop" || a == "hold") { winchMode_ = a == "stop" ? "hold" : a; return true; }
        if (a == "detach") {
            if (winchT_ > 0.05 * winch_.ratedKg * kGravity) return fail("cable still under load: pay out (winch out) first");
            if (speed > 0.3) return fail("stop the vehicle before the crew unhooks the cable");
            winchOn_ = false; winchMode_ = "hold"; winchT_ = 0;
            event(world, "winch_detached", anchors_[static_cast<std::size_t>(anchor_)].id, 0);
            anchor_ = -1;
            return true;
        }
        return fail("winch attach [ANCHOR] [block] | in | out | stop | detach");
    }
    if (cmd == "tow") {
        if (!casualty_) return fail("no casualty vehicle in this lesson");
        if (a == "attach") {
            if (towOn_) return fail("tow already attached");
            if (speed > 0.3) return fail("stop the vehicle before the crew attaches the tow");
            double d = (nodesPos(tv, towNodesA_) - nodesPos(*casualty_, towNodesB_)).length();
            char b[160];
            if (tow_.type == "bar" && std::fabs(d - tow_.lengthM) > 0.5) {
                std::snprintf(b, sizeof b, "towing eyes %.1f m apart: the %.1f m bar needs them %.1f to %.1f m apart", d, tow_.lengthM, tow_.lengthM - 0.5, tow_.lengthM + 0.5);
                return fail(b);
            }
            if (tow_.type != "bar" && d > tow_.lengthM) {
                std::snprintf(b, sizeof b, "towing eyes %.1f m apart: reverse closer, the rope is %.1f m", d, tow_.lengthM);
                return fail(b);
            }
            towOn_ = true; snatchFlag_ = bumpFlag_ = false;
            barRest_ = d;   // the pins go in where the eyes are (adjustable A-frame)
            brakeDelay_.clear();
            event(world, "tow_attached", tow_.type, d);
            return true;
        }
        if (a == "detach") {
            if (!towOn_) return fail("tow not attached");
            if (speed > 0.3 || casualty_->telemetry().speed > 0.3) return fail("stop both vehicles before the crew detaches the tow");
            towOn_ = false; towT_ = 0;
            event(world, "tow_detached", tow_.type, 0);
            return true;
        }
        return fail("tow attach | detach");
    }
    return fail("unknown recovery command");
}

// ------------------------------------------------------------------ control rate

void Recovery::control(World& world, double dt) {
    if (!enabled_ || static_cast<int>(world.vehicles.size()) <= trainee_) return;
    Vehicle& tv = *world.vehicles[static_cast<std::size_t>(trainee_)];
    const double rated = winch_.ratedKg * kGravity;

    if (winchOn_) {
        const RecoveryAnchor& A = anchors_[static_cast<std::size_t>(anchor_)];
        Vec3 f = nodesPos(tv, fairleadNodes_), ap = anchorPoint(world, A);
        double d = (ap - f).length();
        double used = d * (doubled_ ? 2 : 1);
        bool running = tv.powertrain().state().running;
        if (winchMode_ == "in") {
            // An electric winch on battery alone slows and flattens it: the engine must run.
            double v = winch_.lineSpeedNoLoad - (winch_.lineSpeedNoLoad - winch_.lineSpeedFull) * std::min(1.0, winchT_ / rated);
            if (!running) {
                v *= 0.5;
                if (!engineFlag_) { engineFlag_ = true; event(world, "winch_no_engine", "winching with the engine off", 0); }
            }
            if (winchT_ >= rated) {
                v = 0;
                if (!stallFlag_) { stallFlag_ = true; event(world, "winch_stall", "winch stalled at its rated pull", winchT_ / kGravity); }
            } else if (winchT_ < 0.8 * rated) stallFlag_ = false;
            cableOut_ = std::max(doubled_ ? 2.0 : 1.0, cableOut_ - v * dt);
            if (cableOut_ <= (doubled_ ? 2.0 : 1.0) + 1e-9) winchMode_ = "hold";   // hook at the fairlead
            // fleet angle: the cable should leave the fairlead nearly straight ahead
            Vec3 u = ap - f; u.z = 0;
            Vec3 hx = tv.frame().c0; hx.z = 0;
            if (u.length2() > 1e-6 && hx.length2() > 1e-6 && winchT_ > 0.1 * rated) {
                double ang = rad2deg(std::acos(clamp(u.normalized().dot(hx.normalized()), -1.0, 1.0)));
                if (ang > maxAngleDeg_ && !angleFlag_) {
                    angleFlag_ = true;
                    char b[96]; std::snprintf(b, sizeof b, "winching at %.0f deg off the vehicle's line", ang);
                    event(world, "winch_angle", b, ang);
                } else if (ang < maxAngleDeg_ - 3) angleFlag_ = false;
            }
        } else if (winchMode_ == "out") {
            cableOut_ += winch_.lineSpeedNoLoad * dt;
            if (cableOut_ > winch_.cableM - winch_.reserveM && !drumFlag_) {
                drumFlag_ = true; event(world, "winch_drum_low", "fewer than five wraps left on the drum", cableOut_);
            }
            if (cableOut_ >= winch_.cableM) { cableOut_ = winch_.cableM; winchMode_ = "hold"; }
        }
        // overrun: the vehicle driven up on the cable, which then snatches when it comes taut
        if (used < cableOut_ - 0.6 && tv.telemetry().speed > 0.2 && winchMode_ != "out") {
            if (!overrunFlag_) { overrunFlag_ = true; event(world, "winch_overrun", "vehicle drove ahead of the winch: cable slack", cableOut_ - used); }
        } else if (used > cableOut_ - 0.1) overrunFlag_ = false;
    }

    if (casualty_) {
        // Steersman: brakes with the towing vehicle after a reaction delay, keeps a rope taut, and
        // steers the casualty's front towards the towing eye.
        Vehicle& cv = *casualty_;
        DriverInputs in;
        in.ignition = true;   // key on (steering lock off); engine as its faults allow
        in.gear = 0; in.autoSelector = 'N'; in.clutch = 0;
        if (!towOn_) { in.handbrake = 1; in.brake = 0.3; }
        else {
            brakeDelay_.push_back(tv.lastInputs().brake);
            std::size_t lag = static_cast<std::size_t>(std::max(1.0, steersmanReaction_ / dt));
            while (brakeDelay_.size() > lag) brakeDelay_.pop_front();
            double brake = brakeDelay_.size() >= lag ? brakeDelay_.front() * 0.8 : 0.0;
            Vec3 pa = nodesPos(tv, towNodesA_), pb = nodesPos(cv, towNodesB_);
            double d = (pa - pb).length();
            Vec3 u = (pa - pb).normalized();
            double closing = (nodesVel(cv, towNodesB_) - nodesVel(tv, towNodesA_)).dot(u);
            if (tow_.type != "bar" && d < tow_.lengthM - 0.4 && closing > 0.2) brake = std::max(brake, std::min(0.7, 0.3 + closing * 0.3));
            in.brake = brake;
            // pure pursuit from the casualty's rear axle to the towing eye
            Vec3 rear = cv.bodyToWorld({cv.rearAxleX(), 0, 0});
            Vec3 to = pa - rear; to.z = 0;
            double hd = std::atan2(cv.frame().c0.y, cv.frame().c0.x);
            double alpha = std::atan2(to.y, to.x) - hd;
            while (alpha > kPi) alpha -= 2 * kPi;
            while (alpha < -kPi) alpha += 2 * kPi;
            double wb = std::max(0.5, cv.frontAxleX() - cv.rearAxleX());
            double ld = std::max(1.0, to.length());
            double delta = std::atan(2 * wb * std::sin(alpha) / ld);
            const auto& S = cv.profile().steering;
            double ratio = (S.lockToLockDeg / 2) / std::max(1.0, S.maxRoadWheelDeg);
            in.steeringWheelDeg = clamp(rad2deg(delta) * ratio, -S.lockToLockDeg / 2, S.lockToLockDeg / 2);
        }
        cv.controlUpdate(dt, in, world.time());
    }
}

// ------------------------------------------------------------------ physics rate

void Recovery::applyForces(World& world, double dt) {
    (void)dt;
    if (!enabled_ || static_cast<int>(world.vehicles.size()) <= trainee_) return;
    Vehicle& tv = *world.vehicles[static_cast<std::size_t>(trainee_)];
    auto spread = [](Vehicle& v, const std::vector<int>& nodes, const Vec3& f) {
        if (nodes.empty()) return;
        Vec3 each = f / static_cast<double>(nodes.size());
        for (int n : nodes) v.addExternalForce(n, each);
    };

    if (winchOn_) {
        const RecoveryAnchor& A = anchors_[static_cast<std::size_t>(anchor_)];
        Vec3 f = nodesPos(tv, fairleadNodes_), ap = anchorPoint(world, A);
        Vec3 dv = ap - f;
        double d = dv.length();
        Vec3 u = d > 1e-6 ? dv / d : Vec3{};
        double k2 = doubled_ ? 2.0 : 1.0;
        double used = d * k2;
        double stretch = used - cableOut_;
        double T = 0;
        if (stretch > 0) {
            double k = winch_.cableEA / std::max(1.0, cableOut_);
            double m = tv.profile().curbMass + tv.payload();
            double c = 0.4 * std::sqrt(k * m);
            double rate = -nodesVel(tv, fairleadNodes_).dot(u) * k2;   // d(used)/dt
            T = std::max(0.0, k * stretch + c * rate);
        }
        winchT_ = T;
        spread(tv, fairleadNodes_, u * (T * k2));
        // cable or anchor failure
        const double rated = winch_.ratedKg * kGravity;
        bool broke = T > winch_.breakFactor * rated;
        bool uprooted = A.ratedKg > 0 && T * k2 > A.ratedKg * kGravity;
        if (broke || uprooted) {
            char b[120];
            if (broke) std::snprintf(b, sizeof b, "winch cable broke at %.0f kg", T / kGravity);
            else std::snprintf(b, sizeof b, "anchor %s gave way at %.0f kg", A.id.c_str(), T * k2 / kGravity);
            event(world, broke ? "winch_cable_break" : "winch_anchor_failed", b, T / kGravity);
            winchOn_ = false; winchMode_ = "hold"; winchT_ = 0; anchor_ = -1;
        }
    } else winchT_ = 0;

    if (casualty_ && towOn_) {
        Vehicle& cv = *casualty_;
        Vec3 pa = nodesPos(tv, towNodesA_), pb = nodesPos(cv, towNodesB_);
        Vec3 dv = pa - pb;
        double d = dv.length();
        Vec3 u = d > 1e-6 ? dv / d : Vec3{1, 0, 0};   // casualty -> towing vehicle
        double rate = (nodesVel(tv, towNodesA_) - nodesVel(cv, towNodesB_)).dot(u);   // d(d)/dt
        double m1 = tv.profile().curbMass + tv.payload(), m2 = cv.profile().curbMass + cv.payload();
        double mr = m1 * m2 / (m1 + m2);
        double breaking = tow_.breakingKg * kGravity;
        double T = 0;
        if (tow_.type == "bar") {
            double k = 2.0e6;
            T = k * (d - barRest_) + 0.4 * std::sqrt(k * mr) * rate;
        } else {
            double k = breaking / std::max(0.05, tow_.stretchAtBreak * tow_.lengthM);
            double stretch = d - tow_.lengthM;
            if (stretch > 0) T = std::max(0.0, k * stretch + 0.3 * std::sqrt(k * mr) * rate);
            // slack rope: the casualty can run into the towing vehicle (bumpers 0.4 m apart at the eyes)
            if (d < 0.4) {
                double kc = 4.0e5;
                T = -(kc * (0.4 - d) - 0.4 * std::sqrt(kc * mr) * rate);
                T = std::min(0.0, T);
                if (!bumpFlag_ && -rate > 0.25) { bumpFlag_ = true; event(world, "tow_bump", "casualty ran into the towing vehicle", -rate); }
            } else if (d > 1.0) bumpFlag_ = false;
        }
        towT_ = T;
        spread(tv, towNodesA_, u * (-T));
        spread(cv, towNodesB_, u * T);
        if (std::fabs(T) > breaking) {
            char b[96]; std::snprintf(b, sizeof b, "tow %s failed at %.0f kg", tow_.type.c_str(), std::fabs(T) / kGravity);
            event(world, "tow_break", b, std::fabs(T) / kGravity);
            towOn_ = false; towT_ = 0;
        } else if (T > tow_.snatchFraction * breaking) {
            if (!snatchFlag_) {
                snatchFlag_ = true;
                char b[96]; std::snprintf(b, sizeof b, "snatched the tow: %.0f kg peak", T / kGravity);
                event(world, "tow_snatch", b, T / kGravity);
            }
        } else if (T < 0.25 * breaking) snatchFlag_ = false;
    } else towT_ = 0;
}

void Recovery::stepCasualty(World& world, double dt) {
    if (casualty_) casualty_->physicsStep(dt, world.terrain);
}

// ------------------------------------------------------------------ queries

std::vector<RecoveryLine> Recovery::lines(const World& world) const {
    std::vector<RecoveryLine> out;
    if (!enabled_ || static_cast<int>(world.vehicles.size()) <= trainee_) return out;
    const Vehicle& tv = *world.vehicles[static_cast<std::size_t>(trainee_)];
    if (winchOn_) {
        RecoveryLine l; l.kind = 2; l.doubled = doubled_;
        l.a = nodesPos(tv, fairleadNodes_); l.b = anchorPoint(world, anchors_[static_cast<std::size_t>(anchor_)]);
        l.tensionFrac = winchT_ / (winch_.ratedKg * kGravity);
        out.push_back(l);
    }
    if (casualty_ && towOn_) {
        RecoveryLine l; l.kind = tow_.type == "bar" ? 1 : 0;
        l.a = nodesPos(tv, towNodesA_); l.b = nodesPos(*casualty_, towNodesB_);
        l.tensionFrac = towT_ / (tow_.breakingKg * kGravity);
        out.push_back(l);
    }
    return out;
}

Json Recovery::status(const World& world) const {
    Json r = Json::object();
    r["enabled"] = enabled_;
    if (!enabled_) return r;
    Json w = Json::object();
    w["fitted"] = winch_.fitted;
    if (winch_.fitted) {
        w["attached"] = winchOn_;
        w["anchor"] = winchOn_ ? anchors_[static_cast<std::size_t>(anchor_)].id : std::string();
        w["snatch_block"] = doubled_;
        w["mode"] = winchMode_;
        w["cable_out_m"] = std::round(cableOut_ * 10) / 10;
        w["cable_m"] = winch_.cableM;
        w["tension_kg"] = std::round(winchT_ / kGravity);
        w["rated_kg"] = winch_.ratedKg;
        w["status"] = winch_.status;
    }
    r["winch"] = w;
    Json an = Json::array();
    for (auto& a : anchors_) {
        Json j = Json::object(); j["id"] = a.id; j["kind"] = a.kind;
        Json p = Json::array(); p.push(a.x); p.push(a.y); j["position"] = p;
        an.push(j);
    }
    r["anchors"] = an;
    if (casualty_) {
        Json c = Json::object();
        c["vehicle"] = casualty_->profile().id; c["vehicle_name"] = casualty_->profile().name;
        c["speed_kph"] = std::round(casualty_->telemetry().speedKph * 10) / 10;
        c["tow_attached"] = towOn_; c["tow_type"] = tow_.type; c["tow_length_m"] = tow_.lengthM;
        c["tow_tension_kg"] = std::round(towT_ / kGravity);
        c["tow_breaking_kg"] = tow_.breakingKg;
        if (static_cast<int>(world.vehicles.size()) > trainee_) {
            const Vehicle& tv = *world.vehicles[static_cast<std::size_t>(trainee_)];
            c["gap_m"] = std::round((nodesPos(tv, towNodesA_) - nodesPos(*casualty_, towNodesB_)).length() * 10) / 10;
        }
        r["casualty"] = c;
    }
    return r;
}

std::uint64_t Recovery::stateHash() const {
    std::uint64_t h = 1469598103934665603ULL;
    auto mix = [&](double d) { std::uint64_t u; std::memcpy(&u, &d, 8); for (int i = 0; i < 8; ++i) { h ^= (u >> (i * 8)) & 0xFF; h *= 1099511628211ULL; } };
    mix(cableOut_); mix(winchOn_ ? 1 : 0); mix(towOn_ ? 1 : 0); mix(static_cast<double>(anchor_));
    if (casualty_) { std::uint64_t c = casualty_->stateHash(); double cd; std::memcpy(&cd, &c, 8); mix(cd); }
    return h;
}

}  // namespace ids
