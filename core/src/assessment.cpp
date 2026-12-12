#include "ids/assessment.h"
#include <cstdio>
#include "ids/roadnet.h"

namespace ids {

static OrientedRect rectJ(const Json& j) {
    OrientedRect r;
    r.center = {j["center"][0].num(), j["center"][1].num(), 0};
    r.heading = deg2rad(j.get("heading_deg", 0.0));
    r.length = j.get("length", 5.0);
    r.width = j.get("width", 5.0);
    return r;
}

static std::string joinPath(const std::string& dir, const std::string& rel) {
    if (rel.empty() || rel[0] == '/' || (rel.size() > 1 && rel[1] == ':')) return rel;
    return dir + "/" + rel;
}

Lesson Lesson::loadFile(const std::string& path, const std::string& dataDir) {
    const Json j = Json::loadFile(path);
    Lesson L;
    L.id = j.get("id", "lesson");
    L.title = j["title"].str(L.id);
    L.level = j.get("level", "basic");
    L.description = j.get("description", "");
    L.mapPath = joinPath(dataDir, j.get("map", "maps/training_ground.json"));
    L.vehiclePath = joinPath(dataDir, j.get("vehicle", "vehicles/toyota_hilux.json"));
    L.map = loadMapFile(L.mapPath, dataDir);  // .json, or .xodr/.osm imported on load
    // "map_additions": objects this lesson adds to the map's arrays (cones, barriers, surface patches ...)
    // without changing the shared map file (Scenario Editor, docs/SCENARIOS.md).
    for (auto& kv : j["map_additions"].members()) {
        if (!kv.second.isArray()) continue;
        if (!L.map[kv.first].isNull() && !L.map[kv.first].isArray()) throw std::runtime_error("map_additions: map key '" + kv.first + "' is not a list");
        for (auto& item : kv.second.items()) L.map[kv.first].push(item);
    }
    L.startX = j["start"]["position"][0].num(); L.startY = j["start"]["position"][1].num();
    L.startHeadingDeg = j["start"].get("heading_deg", 0.0);
    L.payloadKg = j.get("payload_kg", 0.0);
    L.wet = j.getBool("wet", false);
    L.environment = j["environment"];
    L.conditions = j["conditions"];
    L.hazards = j["hazards"];
    L.hazardScoring = j["hazard_scoring"];
    L.engineRunning = j["start"].getBool("engine_running", false);
    L.timeLimit = j.get("time_limit_s", 600.0);
    L.passMark = j.get("pass_mark", 70.0);
    L.rules = j["rules"];
    for (auto& e : j["events"].items()) {
        ScriptedEvent se; se.id = e.get("id", "event"); se.command = e.get("command", "");
        se.atTime = e.get("at_time", -1.0);
        if (e.has("area")) { se.hasArea = true; se.area = rectJ(e["area"]); }
        L.scripted.push_back(se);
    }
    if (j.has("finish")) {
        L.hasFinish = true; L.finish = rectJ(j["finish"]);
        L.finishNeedsHandbrake = j["finish"].getBool("handbrake", false);
        if (j["finish"].has("coupled")) L.finishCoupled = j["finish"].getBool("coupled", true) ? 1 : 0;
        L.finishUsesTrailer = j["finish"].getBool("trailer", false);
    }
    L.recovery = j["recovery"];
    L.predrive = j["predrive"];
    L.fuel = j["fuel"];
    L.fourWd = j["four_wd"];
    if (j.has("trailer")) {
        const Json& t = j["trailer"];
        L.trailer.present = true;
        L.trailer.vehiclePath = joinPath(dataDir, t.get("vehicle", "vehicles/semitrailer_flatbed_12m_triaxle.json"));
        L.trailer.coupled = t.getBool("coupled", true);
        L.trailer.x = t["position"][0].num(); L.trailer.y = t["position"][1].num();
        L.trailer.headingDeg = t.get("heading_deg", L.startHeadingDeg);
        L.trailer.kingpinHeight = t.get("kingpin_height", -1.0);
        L.trailer.payloadKg = t.get("payload_kg", 0.0);
        if (t.has("lines_connected")) L.trailer.linesConnected = t.getBool("lines_connected", true) ? 1 : 0;
        if (t.has("trailer_brake")) L.trailer.trailerBrake = t.getBool("trailer_brake", false) ? 1 : 0;
        if (t.has("legs_down")) L.trailer.legsDown = t.getBool("legs_down", false) ? 1 : 0;
    }
    return L;
}

void Assessor::begin(const Lesson& lesson, const World& world) {
    lesson_ = &lesson;
    events_.clear();
    finished_ = false; finishReason_.clear();
    passMark_ = lesson.passMark;
    rs_.assign(lesson.rules.size(), RuleState{});
    prevSpeed_ = 0; movedOff_ = false; lastMirrorCheck_ = -1e9; lastIndicator_ = -1e9;
    maxSpeed_ = 0; distance_ = 0; laneOffsetSq_ = 0; laneSamples_ = 0; stoppedTimer_ = 0;
    measured_ = Json::object();
    if (static_cast<int>(world.vehicles.size()) > vehicle_) prevPos_ = world.vehicles[static_cast<std::size_t>(vehicle_)]->position();
}

void Assessor::add(double t, const std::string& rule, const std::string& msg, double pen, bool crit) {
    events_.push_back({t, rule, msg, pen, crit});
}

void Assessor::instructorPenalty(double t, double points, const std::string& reason, bool critical) {
    add(t, "instructor", reason, points, critical);
}

static bool footprintInside(const Vehicle& v, const OrientedRect& r);
static bool comboInside(const Vehicle& v, const OrientedRect& r, bool trailer) {
    return trailer && v.trailer() ? footprintInside(*v.trailer(), r) : footprintInside(v, r);
}
static bool footprintInside(const Vehicle& v, const OrientedRect& r) {
    double hl = v.profile().length / 2, hw = v.profile().width / 2;
    for (double sx : {-1.0, 1.0}) for (double sy : {-1.0, 1.0}) {
        Vec3 c = v.bodyToWorld({sx * hl, sy * hw, 0});
        if (!r.contains(c.x, c.y)) return false;
    }
    return true;
}

void Assessor::update(const World& world, const std::vector<SimEvent>& simEvents) {
    if (!lesson_ || finished_ || static_cast<int>(world.vehicles.size()) <= vehicle_) return;
    const Vehicle& v = *world.vehicles[static_cast<std::size_t>(vehicle_)];
    const auto& tel = v.telemetry();
    const auto& in = v.lastInputs();
    const auto& ps = v.powertrain().state();
    double t = world.time();
    double dt = World::kControlDt;
    double speed = tel.speed, kph = tel.speedKph;
    bool still = std::fabs(tel.forwardSpeed) < 0.1;  // stationary (ignores body bounce after stopping)
    Vec3 pos = v.position();

    maxSpeed_ = std::max(maxSpeed_, kph);
    distance_ += (Vec3{pos.x, pos.y, 0} - Vec3{prevPos_.x, prevPos_.y, 0}).length();
    if (in.mirrorCheckLeft || in.mirrorCheckRight || in.mirrorCheckCentre) lastMirrorCheck_ = t;
    if (in.indicatorLeft || in.indicatorRight) lastIndicator_ = t;

    bool movingOffNow = !movedOff_ && speed > 0.5;
    if (movingOffNow) movedOff_ = true;

    for (std::size_t i = 0; i < lesson_->rules.size(); ++i) {
        const Json& r = lesson_->rules[i];
        RuleState& s = rs_[i];
        std::string type = r.get("type", "");
        std::string name = r["name"].str(type);
        double pen = r.get("penalty", 5.0);

        if (type == "speed_limit") {
            double lim = r.get("kph", 30.0), tol = r.get("tolerance_kph", 3.0);
            double crit = r.get("critical_over_kph", 1e9);
            if (r.getBool("use_lane_limits", false)) {
                for (auto& ln : world.terrain.lanes()) {
                    double lat, along, hd;
                    if (ln.project(pos.x, pos.y, lat, along, hd) && std::fabs(lat) < ln.width) { lim = ln.speedLimitKph; break; }
                }
                // Critical threshold relative to the posted limit (limits can be up to 200 km/h).
                if (r.has("critical_margin_kph")) crit = lim + r.get("critical_margin_kph", 40.0);
            }
            if (kph > lim + tol) {
                s.timer += dt;
                if (!s.active && s.timer > 1.0) {
                    s.active = true;
                    char b[96]; std::snprintf(b, sizeof b, "exceeded %.0f km/h limit (%.1f km/h)", lim, kph);
                    add(t, name, b, pen, false);
                }
                if (kph > crit && !s.done) { s.done = true; add(t, name, "dangerous speed", 0, true); }
            } else { s.timer = 0; if (kph < lim) s.active = false; }
        } else if (type == "lane_keeping") {
            double best = 1e9; double width = 3.5; double laneHd = 0; double bestAlong = 0, bestLen = 1e9;
            for (auto& ln : world.terrain.lanes()) {
                double lat, along, hd;
                if (ln.project(pos.x, pos.y, lat, along, hd) && std::fabs(lat) < std::fabs(best)) {
                    best = lat; width = ln.width; laneHd = hd; bestAlong = along; bestLen = 0;
                    for (std::size_t k = 1; k < ln.points.size(); ++k) bestLen += std::hypot(ln.points[k].x - ln.points[k - 1].x, ln.points[k].y - ln.points[k - 1].y);
                }
            }
            // Optional: do not judge lane position within this distance of a lane's start or end
            // (junctions on imported road networks, where the turning path leaves the centrelines).
            double endZone = r.get("ignore_lane_ends_m", 0.0);
            if (endZone > 0 && (bestAlong < endZone || bestAlong > bestLen - endZone)) { s.timer = 0; s.active = false; continue; }
            if (std::fabs(best) < 20) {
                laneOffsetSq_ += best * best; ++laneSamples_;
                double margin = width / 2 - v.profile().width / 2;
                double allowed = margin + r.get("tolerance", 0.15);
                (void)laneHd;
                if (std::fabs(best) > allowed && speed > 1.0) {
                    s.timer += dt;
                    if (!s.active && s.timer > r.get("min_duration_s", 0.5)) { s.active = true; add(t, name, "lane departure", pen, false); }
                } else { s.timer = 0; s.active = false; }
            }
        } else if (type == "wrong_way") {
            // Driving forwards against the direction of the nearest lane (wrong side of the road).
            if (s.done && !r.getBool("repeat", false)) continue;
            double best = 1e9, laneHd = 0, laneW = 3.5;
            for (auto& ln : world.terrain.lanes()) {
                double lat, along, hd;
                if (ln.project(pos.x, pos.y, lat, along, hd) && std::fabs(lat) < std::fabs(best)) { best = lat; laneHd = hd; laneW = ln.width; }
            }
            bool against = std::fabs(best) < laneW / 2 + 0.3 && tel.forwardSpeed > 2.0 &&
                           std::fabs(wrapAngle(tel.yaw - laneHd)) > deg2rad(r.get("angle_deg", 120.0));
            if (against) {
                s.timer += dt;
                if (!s.active && s.timer > r.get("min_duration_s", 2.0)) {
                    s.active = true; s.done = true;
                    add(t, name, "driving against the traffic direction", pen, r.getBool("critical", false));
                }
            } else { s.timer = 0; s.active = false; }
        } else if (type == "stop_line") {
            if (s.done) continue;
            OrientedRect line = rectJ(r);  // thin rectangle across the road; length axis = travel direction
            double sl, tl;
            Vec3 f = v.bodyToWorld({v.profile().length / 2, 0, 0});
            line.toLocal(f.x, f.y, sl, tl);
            if (std::fabs(tl) > line.width / 2 + 2) continue;
            double tol = r.get("tolerance", 0.5);
            if (still && sl > -r.get("approach_zone", 8.0) && sl < tol) {
                s.timer += dt;
                if (s.timer > 1.0) {
                    s.done = true;
                    double err = sl;
                    measured_[name + "_error_m"] = err;
                    if (std::fabs(err) > tol) {
                        char b[96]; std::snprintf(b, sizeof b, "stopped %.2f m %s the line", std::fabs(err), err < 0 ? "short of" : "past");
                        add(t, name, b, pen * std::min(3.0, std::fabs(err) / tol), false);
                    } else add(t, name, "accurate stop", 0, false);
                }
            } else s.timer = 0;
            if (sl > tol + 1.0 && speed > 0.5) { s.done = true; add(t, name, "failed to stop at line", r.get("missed_penalty", 20.0), r.getBool("critical_if_missed", false)); }
        } else if (type == "rollback") {
            // Measures distance travelled against the selected direction while in gear.
            double fwd = tel.forwardSpeed;
            int dir = ps.gear > 0 || ps.autoMode == 'D' ? 1 : (ps.gear < 0 || ps.autoMode == 'R' ? -1 : 0);
            if (dir != 0 && fwd * dir < -0.02) {
                s.accum += std::fabs(fwd) * dt;
                double maxM = r.get("max_m", 0.3), critM = r.get("critical_m", 1.0);
                if (!s.active && s.accum > maxM) { s.active = true; char b[64]; std::snprintf(b, sizeof b, "rolled back > %.2f m", maxM); add(t, name, b, pen, false); }
                if (!s.done && s.accum > critM) { s.done = true; add(t, name, "uncontrolled rollback", 0, r.getBool("critical", true)); }
            } else if (fwd * dir > 0.3) { s.accum = 0; s.active = false; }
            measured_[name + "_max_m"] = std::max(measured_[name + "_max_m"].num(0), s.accum);
        } else if (type == "stall") {
            for (auto& e : simEvents) if (e.vehicle == vehicle_ && e.type == "stall") add(e.time, name, "engine stalled", pen, false);
        } else if (type == "gear_grind") {
            for (auto& e : simEvents) if (e.vehicle == vehicle_ && e.type == "gear_grind") add(e.time, name, "gear engaged without clutch", pen, false);
        } else if (type == "collision") {
            for (auto& e : simEvents) {
                if (e.vehicle != vehicle_) continue;
                if (e.type == "cone_hit") add(e.time, name, "struck cone " + e.detail, r.get("penalty_cone", 5.0), false);
                if (e.type == "collision") {
                    char b[96]; std::snprintf(b, sizeof b, "collision with %s at %.1f km/h", e.detail.c_str(), e.value * 3.6);
                    add(e.time, name, b, r.get("penalty_collision", 25.0), r.getBool("critical_collision", true));
                }
            }
        } else if (type == "harsh_braking") {
            double decel = -(speed - prevSpeed_) / dt;
            if (decel > r.get("max_decel_g", 0.45) * kGravity) {
                s.timer += dt;
                if (!s.active && s.timer > 0.3) { s.active = true; add(t, name, "harsh braking", pen, false); }
            } else { s.timer = 0; s.active = false; }
        } else if (type == "stopping_distance") {
            OrientedRect trig = rectJ(r);
            if (!s.active && !s.done && trig.contains(pos.x, pos.y)) {
                s.active = true; s.refPos = pos; s.ref = kph;
                if (kph < r.get("min_entry_kph", 40.0)) { add(t, name, "entry speed too low for test", pen, false); s.done = true; s.active = false; }
            }
            if (s.active && still) {
                s.active = false; s.done = true;
                double d = (pos - s.refPos).length();
                measured_[name + "_m"] = d; measured_[name + "_entry_kph"] = s.ref;
                double maxM = r.get("max_m", 25.0);
                char b[96]; std::snprintf(b, sizeof b, "stopped in %.1f m from %.0f km/h (limit %.1f m)", d, s.ref, maxM);
                add(t, name, b, d > maxM ? pen : 0, d > maxM * 1.5 && r.getBool("critical", false));
            }
        } else if (type == "procedure") {
            // Move-off procedure: seatbelt, mirror check and signal shortly before moving off; handbrake released.
            if (movingOffNow) {
                double win = r.get("window_s", 6.0);
                for (auto& st : r["steps"].items()) {
                    std::string step = st.str();
                    if (step == "seatbelt" && !in.seatbelt) add(t, name, "moved off without seatbelt", pen, false);
                    if (step == "mirror_check" && t - lastMirrorCheck_ > win) add(t, name, "no mirror check before moving off", pen, false);
                    if (step == "signal" && t - lastIndicator_ > win) add(t, name, "no signal before moving off", pen, false);
                    if (step == "handbrake_release" && in.handbrake > 0.2) add(t, name, "moved off with handbrake applied", pen, false);
                }
            }
        } else if (type == "park_bay") {
            if (s.done) continue;
            OrientedRect bay = rectJ(r);
            bool useTrailer = r.getBool("trailer", false) && v.trailer();
            if (still && comboInside(v, bay, useTrailer)) {
                s.timer += dt;
                if (s.timer > 1.0) {
                    s.done = true;
                    double yaw = useTrailer ? std::atan2(v.trailer()->frame().c0.y, v.trailer()->frame().c0.x) : tel.yaw;
                    double herr = std::fabs(rad2deg(wrapAngle(yaw - bay.heading)));
                    if (r.getBool("either_direction", true)) herr = std::min(herr, 180.0 - herr);
                    measured_[name + "_heading_error_deg"] = herr;
                    double tol = r.get("heading_tolerance_deg", 6.0);
                    char b[96]; std::snprintf(b, sizeof b, "parked, heading error %.1f deg", herr);
                    add(t, name, b, herr > tol ? pen : 0, false);
                }
            } else s.timer = 0;
        } else if (type == "coupling" && v.trailer()) {
            // Coupling and uncoupling procedure of an articulated vehicle (docs/ARTICULATED.md).
            enum : unsigned { kTug = 1, kLegsEarly = 2, kLegs = 4, kLines = 8, kPark = 16, kAway = 32, kCoupledOnce = 64 };
            const HitchState& h = v.hitch();
            double tugN = r.get("tug_force_n", 6000.0);
            for (auto& e : simEvents) {
                if (e.vehicle != vehicle_) continue;
                if (e.type == "coupled") { s.flags = (s.flags | kCoupledOnce) & ~static_cast<unsigned>(kTug | kLegsEarly); s.timer = 0; add(e.time, name, "coupled: " + e.detail, 0, false); }
                else if (e.type == "high_hitch") add(e.time, name, "high hitch: " + e.detail, r.get("penalty_high_hitch", 25.0), r.getBool("critical_high_hitch", true));
                else if (e.type == "coupling_strike") add(e.time, name, e.detail, r.get("penalty_strike", 15.0), false);
                else if (e.type == "trailer_dropped") add(e.time, name, e.detail, r.get("penalty_dropped", 30.0), r.getBool("critical_dropped", true));
                else if (e.type == "uncoupled") {
                    if (h.legs < 0.99) add(e.time, name, "uncoupled with the landing legs not fully lowered", pen, false);
                    if (!h.trailerBrake) add(e.time, name, "uncoupled without applying the trailer parking brake", pen, false);
                    if (h.linesConnected) add(e.time, name, "uncoupled with the air lines still connected", pen * 0.5, false);
                    if (in.handbrake < 0.5) add(e.time, name, "uncoupled without the tractor parking brake applied", pen * 0.5, false);
                }
            }
            if (h.coupled) {
                // tug test: pull gently against the trailer brake with the legs still down
                if (!(s.flags & kTug) && h.trailerBrake && h.forceLong > tugN) {
                    s.timer += dt;
                    if (s.timer > 0.5) { s.flags |= kTug; add(t, name, "tug test completed", 0, false); }
                } else if (!(s.flags & kTug)) s.timer = 0;
                if ((s.flags & kCoupledOnce) && !(s.flags & (kTug | kLegsEarly)) && h.legsTarget < 0.5) {
                    s.flags |= kLegsEarly; add(t, name, "landing legs raised before a tug test", pen, false);
                }
                double ts = std::fabs(v.trailer()->telemetry().forwardSpeed);
                if (ts > 0.5) {
                    if (h.legs > 0.01 && !(s.flags & kLegs)) { s.flags |= kLegs; add(t, name, "drove with the landing legs lowered", pen, false); }
                    if (!h.linesConnected && !(s.flags & kLines)) { s.flags |= kLines; add(t, name, "drove without the air lines connected (trailer brakes dragging)", pen, false); }
                    if (h.trailerBrake && h.linesConnected && !(s.flags & kPark)) { s.flags |= kPark; add(t, name, "drove with the trailer parking brake applied", pen, false); }
                }
                if (h.legs < 0.01) s.flags &= ~static_cast<unsigned>(kLegs);
                if (h.linesConnected) s.flags &= ~static_cast<unsigned>(kLines);
                if (!h.trailerBrake) s.flags &= ~static_cast<unsigned>(kPark);
            } else if (h.linesConnected && speed > 0.5 && (v.trailer()->position() - pos).length() > v.trailer()->profile().length / 2 + 3.0 && !(s.flags & kAway)) {
                s.flags |= kAway; add(t, name, "drove away with the air lines still connected", pen, false);
            }
        } else if (type == "articulation" && v.trailer()) {
            // Trailer swing and jack-knife: articulation angle against speed and direction.
            const HitchState& h = v.hitch();
            double art = std::fabs(rad2deg(h.articulation));
            measured_[name + "_max_deg"] = std::max(measured_[name + "_max_deg"].num(0), art);
            double jk = r.get("jackknife_deg", v.trailer()->profile().coupling.jackknifeDeg);
            if (art > jk && h.coupled) {
                if (!s.done) { s.done = true; char b[96]; std::snprintf(b, sizeof b, "jack-knife: articulation %.0f deg", art); add(t, name, b, r.get("penalty_jackknife", 30.0), r.getBool("critical", true)); }
            } else if (art < jk - 10) s.done = false;
            double warn = r.get("swing_deg", 30.0), warnKph = r.get("swing_kph", 25.0);
            bool swing = tel.forwardSpeed > 0 && kph > warnKph && art > warn;
            double revMax = r.get("reverse_max_deg", 55.0);
            bool over = tel.forwardSpeed < -0.1 && art > revMax;
            if (swing || over) {
                if (!s.active) {
                    s.active = true;
                    char b[120];
                    if (swing) std::snprintf(b, sizeof b, "trailer swing: articulation %.0f deg at %.0f km/h", art, kph);
                    else std::snprintf(b, sizeof b, "trailer over-steered while reversing (%.0f deg): stop and pull forward", art);
                    add(t, name, b, pen, false);
                }
            } else if (art < std::min(warn, revMax) - 5 || (tel.forwardSpeed >= 0 && kph < warnKph - 5)) s.active = false;
        } else if (type == "fault_response") {
            // After the fault fires, the trainee must stop within max_s and switch hazards on.
            // "event": the id of a scripted event, or "any" for any fault the instructor injects.
            // Optional (docs/FAULTS.md): "handbrake" and "ignition_off" add steps to the safe stop;
            // "max_decel_g" with "penalty_harsh" scores braking too hard while the fault is live
            // (a blowout or a failed servo is handled with progressive braking, not a stamp).
            if (s.done) continue;
            std::string fid = r.get("event", "");
            if (!s.active) {
                for (auto& se : lesson_->scripted) if (se.id == fid && se.fired) { s.active = true; s.ref = t; }
                if (fid == "any")
                    for (auto& e : simEvents) if (e.vehicle == vehicle_ && e.type == "fault") { s.active = true; s.ref = t; s.flags = 0; }
            } else {
                double decel = -(speed - prevSpeed_) / dt;
                if (r.has("max_decel_g") && !(s.flags & 1u) && speed > 1.0 && decel > r.get("max_decel_g", 0.5) * kGravity) {
                    s.timer += dt;
                    if (s.timer > 0.3) { s.flags |= 1u; add(t, name, "braked too hard after the fault", r.get("penalty_harsh", 10.0), false); }
                } else s.timer = std::max(0.0, s.timer - dt);   // leaky: ABS release dips of a tick or two don't reset a stamp on the brake
                bool hb = !r.getBool("handbrake", false) || in.handbrake > 0.5 || ps.springBrakesApplied;
                bool ign = !r.getBool("ignition_off", false) || !in.ignition;
                if (still && in.hazard && hb && ign) {
                    s.done = true; measured_[name + "_response_s"] = t - s.ref;
                    add(t, name, "stopped safely with hazards after fault", 0, false);
                } else if (t - s.ref > r.get("max_s", 30.0)) {
                    s.done = true;
                    std::string why = "did not respond to fault in time";
                    if (still && in.hazard && !hb) why += " (handbrake not applied)";
                    else if (still && in.hazard && !ign) why += " (ignition left on)";
                    add(t, name, why, pen, r.getBool("critical", false));
                }
            }
        } else if (type == "towing") {
            // Towing a casualty (docs/RECOVERY.md): smooth take-up, towing speed, hazard lights, no
            // casualty run-in; done when the casualty stands in "delivered_area", the tow is off and
            // the towing vehicle's handbrake is on.
            const Recovery& R = world.recovery;
            for (auto& e : simEvents) {
                if (e.vehicle != vehicle_) continue;
                if (e.type == "tow_attached") s.flags |= 1u;
                else if (e.type == "tow_snatch") add(e.time, name, e.detail + ": take up the slack gently", r.get("penalty_snatch", 10.0), false);
                else if (e.type == "tow_break") add(e.time, name, e.detail, r.get("penalty_break", 30.0), r.getBool("critical_break", true));
                else if (e.type == "tow_bump") add(e.time, name, e.detail + ": brake earlier and more gently", r.get("penalty_bump", 15.0), false);
            }
            if (R.towAttached() && speed > 0.5) {
                double maxKph = r.get("max_kph", 25.0);
                if (kph > maxKph + r.get("tolerance_kph", 2.0)) {
                    if (!(s.flags & 2u)) { s.flags |= 2u; char b[80]; std::snprintf(b, sizeof b, "towing faster than %.0f km/h", maxKph); add(t, name, b, r.get("penalty_speed", 5.0), false); }
                } else if (kph < maxKph - 2) s.flags &= ~2u;
                if (r.getBool("hazards", true) && !in.hazard) {
                    s.timer += dt;
                    if (s.timer > r.get("hazards_grace_s", 10.0) && !(s.flags & 4u)) { s.flags |= 4u; add(t, name, "towing without hazard lights", r.get("penalty_hazards", 5.0), false); }
                } else s.timer = 0;
            }
            if (!s.done && (s.flags & 1u) && r.has("delivered_area") && R.casualty() && !R.towAttached() && still && in.handbrake > 0.5) {
                Vec3 cp = R.casualty()->position();
                if (rectJ(r["delivered_area"]).contains(cp.x, cp.y) && R.casualty()->telemetry().speed < 0.2) {
                    s.done = true; add(t, name, "casualty delivered and tow removed", 0, false);
                }
            }
        } else if (type == "winching") {
            // Winch self-recovery (docs/RECOVERY.md): straight pull, no overload, engine running, no
            // driving ahead of the cable, wraps left on the drum; done when the vehicle stands in
            // "recovered_area" with the cable unhooked.
            const Recovery& R = world.recovery;
            for (auto& e : simEvents) {
                if (e.vehicle != vehicle_) continue;
                if (e.type == "winch_attached") s.flags |= 1u;
                else if (e.type == "winch_stall") add(e.time, name, "winch overloaded and stalled: rig a snatch block to double the pull", r.get("penalty_stall", 10.0), false);
                else if (e.type == "winch_angle") add(e.time, name, e.detail + ": align the vehicle with the anchor", r.get("penalty_angle", 5.0), false);
                else if (e.type == "winch_overrun") add(e.time, name, e.detail, r.get("penalty_overrun", 10.0), false);
                else if (e.type == "winch_no_engine") add(e.time, name, "winching with the engine off (flattens the battery)", r.get("penalty_engine", 5.0), false);
                else if (e.type == "winch_drum_low") add(e.time, name, e.detail, r.get("penalty_drum", 10.0), false);
                else if (e.type == "winch_cable_break") add(e.time, name, e.detail, r.get("penalty_break", 30.0), r.getBool("critical_break", true));
                else if (e.type == "winch_anchor_failed") add(e.time, name, e.detail, r.get("penalty_anchor", 20.0), r.getBool("critical_anchor", false));
            }
            if (!s.done && (s.flags & 1u) && r.has("recovered_area") && !R.winchAttached() && still) {
                if (rectJ(r["recovered_area"]).contains(pos.x, pos.y)) { s.done = true; add(t, name, "vehicle recovered and winch cable unhooked", 0, false); }
            }
        } else if (type == "rollover") {
            // Protected / heavy vehicles: rollover (critical) and rollover risk, measured as the lateral
            // load-transfer ratio |Fz_left - Fz_right| / Fz_total (1 = one side's wheels lifted).
            double ltr = v.loadTransferRatio();
            measured_[name + "_max_ltr"] = std::max(measured_[name + "_max_ltr"].num(0), std::round(ltr * 100) / 100);
            double rollDeg = std::fabs(rad2deg(tel.roll));
            if (!s.done && (rollDeg > r.get("angle_deg", 50.0) || v.frame().c2.z < 0.2)) {
                s.done = true; add(t, name, "vehicle rolled over", 0, r.getBool("critical", true));
            }
            if (ltr > r.get("max_ltr", 0.9) && speed > 0.5) {
                s.timer += dt;
                if (!s.active && s.timer > r.get("min_duration_s", 0.3)) {
                    s.active = true;
                    char b[96]; std::snprintf(b, sizeof b, "rollover risk: wheels unloaded on one side (load transfer %.0f %%)", ltr * 100);
                    add(t, name, b, pen, false);
                }
            } else if (ltr < r.get("reset_ltr", 0.6)) { s.timer = 0; s.active = false; }
        } else if (type == "slope_limit") {
            // Side slope and gradient against the vehicle's stated limits (profile "limits") or the rule's.
            double sideMax = r.get("side_slope_percent", v.profile().sideSlopeLimitPct);
            double gradeMax = r.get("gradient_percent", v.profile().gradientLimitPct);
            // Ground slope under the vehicle (terrain normal on the vehicle's heading and lateral axes),
            // so suspension roll does not count against the trainee.
            Vec3 n = world.terrain.normal(pos.x, pos.y);
            double ch = std::cos(tel.yaw), sh = std::sin(tel.yaw);
            double nz = std::max(0.2, n.z);
            double side = std::fabs(-sh * n.x + ch * n.y) / nz * 100, grade = std::fabs(ch * n.x + sh * n.y) / nz * 100;
            measured_[name + "_max_side_slope_pct"] = std::max(measured_[name + "_max_side_slope_pct"].num(0), std::round(side));
            measured_[name + "_max_gradient_pct"] = std::max(measured_[name + "_max_gradient_pct"].num(0), std::round(grade));
            bool over = (sideMax > 0 && side > sideMax) || (gradeMax > 0 && grade > gradeMax);
            if (over) {
                s.timer += dt;
                if (!s.active && s.timer > r.get("min_duration_s", 1.0)) {
                    s.active = true;
                    char b[128];
                    if (sideMax > 0 && side > sideMax) std::snprintf(b, sizeof b, "side slope %.0f %% beyond the vehicle limit of %.0f %%", side, sideMax);
                    else std::snprintf(b, sizeof b, "gradient %.0f %% beyond the vehicle limit of %.0f %%", grade, gradeMax);
                    add(t, name, b, pen, r.getBool("critical", false));
                }
            } else { s.timer = 0; s.active = false; }
        } else if (type == "water_crossing") {
            // Fords (docs/OFFROAD.md): cross at walking pace (bow wave), never deeper than the vehicle's
            // fording depth, do not stop in the water, keep the engine running (air intake), and dry the
            // brakes with light braking soon after leaving the water. Thresholds are PLACEHOLDERS.
            const WaterState& w = v.water();
            if (w.inWater) {
                if (!(s.flags & 1u)) { s.flags |= 1u; s.timer = 0; s.accum = 0; measured_[name + "_crossings"] = measured_[name + "_crossings"].num(0) + 1; }
                measured_[name + "_max_depth_m"] = std::max(measured_[name + "_max_depth_m"].num(0), std::round(w.depth * 100) / 100);
                double maxK = r.get("max_kph", 8.0);
                if (kph > maxK + 1) {
                    s.accum += dt;
                    if (s.accum > r.get("min_duration_s", 1.0) && !(s.flags & 2u)) {
                        s.flags |= 2u;
                        char b[128]; std::snprintf(b, sizeof b, "crossing water at %.0f km/h (max %.0f km/h): the bow wave floods the engine bay", kph, maxK);
                        add(t, name, b, pen, false);
                    }
                }
                double limit = r.get("max_depth_m", v.profile().fordingDepth);
                if (w.depth > limit + 0.02 && !(s.flags & 4u)) {
                    s.flags |= 4u;
                    char b[128]; std::snprintf(b, sizeof b, "entered water %.2f m deep, beyond the vehicle's fording depth of %.2f m", w.depth, limit);
                    add(t, name, b, r.get("depth_penalty", 25.0), r.getBool("critical_depth", true));
                }
                if (still) {
                    s.timer += dt;
                    if (s.timer > r.get("max_stop_s", 5.0) && !(s.flags & 32u)) { s.flags |= 32u; add(t, name, "stopped in the water", r.get("stop_penalty", 5.0), false); }
                } else s.timer = 0;
            } else if (s.flags & 1u) {
                s.flags &= ~(1u | 2u | 32u);
                s.flags |= 16u; s.refPos = pos; s.aux = 0;      // now dry the brakes
            }
            if (w.hydrolocked && !(s.flags & 8u)) {
                s.flags |= 8u;
                add(t, name, "engine drowned: water reached the air intake", r.get("hydrolock_penalty", 30.0), r.getBool("critical_hydrolock", true));
            }
            if (s.flags & 16u) {
                if (in.brake > 0.05 && kph > 3) s.aux += dt;
                if (s.aux > r.get("dry_brake_s", 1.5)) { s.flags &= ~16u; measured_[name + "_brakes_dried"] = true; }
                else if (std::hypot(pos.x - s.refPos.x, pos.y - s.refPos.y) > r.get("dry_within_m", 100.0)) {
                    s.flags &= ~16u;
                    add(t, name, "did not dry the brakes after the water crossing", r.get("dry_penalty", 3.0), false);
                }
            }
        } else if (type == "soft_ground") {
            // Sand and mud: bogging in (wheels or tracks spinning with the vehicle at a standstill).
            Surface sf = world.terrain.surface(pos.x, pos.y);
            bool soft = sf == Surface::Sand || sf == Surface::Mud;
            double spin = 0;
            if (v.tracked()) spin = std::max(std::fabs(v.trackState().omega[0]), std::fabs(v.trackState().omega[1])) * v.profile().tracks.sprocketRadius;
            else for (auto& wh : v.wheels()) if (wh.driven) spin = std::max(spin, std::fabs(wh.omega) * wh.tyre.radius);
            if (soft && speed < 0.3 && spin > r.get("spin_mps", 2.0)) {
                s.timer += dt;
                if (!s.active && s.timer > r.get("min_duration_s", 3.0)) {
                    s.active = true;
                    measured_[name + "_bogged"] = measured_[name + "_bogged"].num(0) + 1;
                    add(t, name, std::string("bogged down: wheelspin on ") + surfaceName(sf) + " (ease off, reverse out, lower tyre pressure)", pen, r.getBool("critical", false));
                }
            } else if (speed > 1.0) { s.timer = 0; s.active = false; }
        } else if (type == "descent_control") {
            // Steep descents: keep the speed down and stay in gear (no coasting with the clutch down or in neutral).
            double grade = -std::tan(tel.pitch) * 100 * (tel.forwardSpeed >= 0 ? 1 : -1);   // + = going downhill
            bool descending = grade > r.get("min_grade_percent", 15.0) && speed > 0.5;
            bool manualBox = v.profile().gearbox.type == TransmissionType::Manual;
            bool coasting = descending && (manualBox ? (ps.gear == 0 || in.clutch > 0.6) : ps.autoMode == 'N');
            bool fast = descending && kph > r.get("kph", 10.0);
            if (fast || coasting) {
                s.timer += dt;
                if (!s.active && s.timer > r.get("min_duration_s", 1.0)) {
                    s.active = true;
                    add(t, name, coasting ? "coasting down a steep slope out of gear" : "descending a steep slope too fast", pen, false);
                }
            } else if (!descending) { s.timer = 0; s.active = false; }
        } else if (type == "pivot_turn") {
            // Tracked vehicles: no pivot (neutral) turns on sealed roads (they tear the surface and
            // the pads); optionally a pivot of at least min_turn_deg must be made inside 'area'.
            bool pivot = v.tracked() && speed < v.profile().tracks.pivotMaxKph / 3.6 &&
                         std::fabs(tel.angVelBody.z) > deg2rad(r.get("min_rate_deg_s", 8.0));
            if (pivot) {
                Surface sf = world.terrain.surface(pos.x, pos.y);
                bool forbidden = false;
                if (r.has("forbidden_surfaces")) { for (auto& f : r["forbidden_surfaces"].items()) if (surfaceFromName(f.str()) == sf) forbidden = true; }
                else forbidden = sf == Surface::Asphalt || sf == Surface::Concrete;
                if (forbidden) {
                    s.timer += dt;
                    if (!s.active && s.timer > 0.5) { s.active = true; add(t, name, std::string("pivot turn on ") + surfaceName(sf) + " (damages the road surface)", pen, false); }
                } else { s.timer = 0; s.active = false; }
                if (r.has("area") && !s.done) {
                    OrientedRect a = rectJ(r["area"]);
                    if (a.contains(pos.x, pos.y)) {
                        s.accum += std::fabs(tel.angVelBody.z) * dt;
                        if (rad2deg(s.accum) >= r.get("min_turn_deg", 90.0)) {
                            s.done = true; measured_[name + "_turn_deg"] = std::round(rad2deg(s.accum));
                            add(t, name, "pivot turn completed in the pivot area", 0, false);
                        }
                    }
                }
            } else { s.timer = 0; s.active = false; }
        }
    }

    // Rules flagged "ends_lesson" complete the lesson when they resolve.
    {
        bool any = false, all = true;
        for (std::size_t i = 0; i < lesson_->rules.size(); ++i)
            if (lesson_->rules[i].getBool("ends_lesson", false)) { any = true; all = all && rs_[i].done; }
        if (any && all && !finished_) { finished_ = true; finishReason_ = "completed"; }
    }
    // Finish conditions.
    if (lesson_->hasFinish) {
        bool hitchOk = lesson_->finishCoupled < 0 || !v.trailer() || v.hitch().coupled == (lesson_->finishCoupled == 1);
        if (still && hitchOk && comboInside(v, lesson_->finish, lesson_->finishUsesTrailer) && (!lesson_->finishNeedsHandbrake || in.handbrake > 0.5)) {
            stoppedTimer_ += dt;
            if (stoppedTimer_ > 1.5) { finished_ = true; finishReason_ = "completed"; }
        } else stoppedTimer_ = 0;
    }
    if (t >= lesson_->timeLimit && !finished_) {
        finished_ = true; finishReason_ = "time_limit";
        if (lesson_->hasFinish) add(t, "time_limit", "lesson not completed within time limit", 20, false);
    }
    // Exercises marked "required" (e.g. the pivot turn) cost their penalty if the lesson ends without them.
    if (finished_) {
        for (std::size_t i = 0; i < lesson_->rules.size(); ++i) {
            const Json& r = lesson_->rules[i];
            if (r.getBool("required", false) && !rs_[i].done)
                add(t, r["name"].str(r.get("type", "")), "required exercise not completed", r.get("penalty_missed", r.get("penalty", 10.0)), false);
        }
    }
    for (auto& e : events_) if (e.critical && !finished_) { finished_ = true; finishReason_ = "critical_error"; }

    prevSpeed_ = speed;
    prevPos_ = pos;
    lastTime_ = t;
}

double Assessor::score() const {
    double s = 100;
    for (auto& e : events_) s -= e.penalty;
    return std::max(0.0, s);
}

bool Assessor::passed() const {
    for (auto& e : events_) if (e.critical) return false;
    return score() >= passMark_;
}

Json Assessor::metrics() const {
    Json m = measured_;
    m["max_speed_kph"] = maxSpeed_;
    m["distance_m"] = distance_;
    m["duration_s"] = lastTime_;
    m["lane_offset_rms_m"] = laneSamples_ ? std::sqrt(laneOffsetSq_ / laneSamples_) : 0.0;
    return m;
}

Json Assessor::report() const {
    Json r = Json::object();
    r["lesson"] = lesson_ ? lesson_->id : std::string();
    r["score"] = std::round(score() * 10) / 10;
    r["pass_mark"] = passMark_;
    r["passed"] = passed();
    r["finished"] = finished_;
    r["finish_reason"] = finishReason_;
    Json ev = Json::array();
    for (auto& e : events_) {
        Json j = Json::object();
        j["t"] = std::round(e.time * 100) / 100; j["rule"] = e.rule; j["message"] = e.message;
        j["penalty"] = e.penalty; j["critical"] = e.critical;
        ev.push(j);
    }
    r["events"] = ev;
    r["metrics"] = metrics();
    return r;
}

}  // namespace ids
