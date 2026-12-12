#include "ids/autodriver.h"

namespace ids {

std::vector<AutoDriverPlan> AutoDriverPlan::fromLessonJson(const Json& legs) {
    std::vector<AutoDriverPlan> out;
    for (auto& l : legs.items()) {
        AutoDriverPlan p;
        for (auto& pt : l["path"].items()) {
            p.path.push_back({pt[0].num(), pt[1].num(), 0});
            p.pointKph.push_back(pt[2].num(0)); p.pointMaxGear.push_back(static_cast<int>(pt[3].num(0)));
        }
        // optional arc helper: {"arc": {"center":[x,y], "radius":r, "from_deg":a, "to_deg":b, "step_deg":5}}
        if (l.has("arc")) {
            const Json& a = l["arc"];
            double cx = a["center"][0].num(), cy = a["center"][1].num(), r = a.get("radius", 6.0);
            double a0 = a.get("from_deg", 0.0), a1 = a.get("to_deg", 90.0), st = a.get("step_deg", 5.0);
            int n = std::max(2, static_cast<int>(std::fabs(a1 - a0) / st));
            std::vector<Vec3> arc;
            for (int i = 0; i <= n; ++i) { double t = deg2rad(a0 + (a1 - a0) * i / n); arc.push_back({cx + r * std::cos(t), cy + r * std::sin(t), 0}); }
            std::vector<Vec3> merged;
            for (auto& pt : l["path_before"].items()) merged.push_back({pt[0].num(), pt[1].num(), 0});
            merged.insert(merged.end(), arc.begin(), arc.end());
            for (auto& pt : p.path) merged.push_back(pt);
            p.path = merged;
        }
        p.cruiseKph = l.get("cruise_kph", 25.0);
        p.maxGear = static_cast<int>(l.get("max_gear", 0.0));
        p.stopAtEnd = l.getBool("stop_at_end", true);
        if (l.has("stop_point")) { p.hasStopPoint = true; p.stopPoint = {l["stop_point"][0].num(), l["stop_point"][1].num(), 0}; }
        p.stopHoldSeconds = l.get("stop_hold_s", 2.0);
        p.reverse = l.getBool("reverse", false);
        p.doProcedure = l.getBool("procedure", true);
        p.brakeDecel = l.get("brake_decel", 1.8);
        p.hazardWhenStopped = l.getBool("hazard_when_stopped", false);
        p.joinNearest = l.getBool("join_nearest", false);
        p.holdHandbrakeS = l.get("hold_handbrake_s", 0.0);
        p.cornerLatAccel = l.get("corner_lat_accel", 0.0);
        for (auto& c : l["commands"].items()) p.commands.push_back(c.str());
        p.untilCoupled = l.getBool("until_coupled", false);
        p.tugTest = l.getBool("tug_test", false);
        p.pauseSeconds = l.get("pause_s", 0.0);
        p.transfer = l.get("transfer", "");
        out.push_back(p);
    }
    return out;
}

Vec3 AutoDriver::lookahead(const Vec3& ref, double Ld, double& distToEnd) {
    const auto& P = plan_.path;
    // Lookahead point: furthest intersection of the lookahead circle with the path, searching
    // forward from the current segment. Falls back to the path end.
    Vec3 look = P.back();
    bool found = false;
    for (std::size_t i = target_ > 0 ? target_ - 1 : 0; i + 1 < P.size() && !found; ++i) {
        Vec3 a = P[i], b = P[i + 1];
        a.z = b.z = 0;
        Vec3 r0{ref.x, ref.y, 0};
        Vec3 d = b - a, f = a - r0;
        double A = d.dot(d), B = 2 * f.dot(d), C = f.dot(f) - Ld * Ld;
        double disc = B * B - 4 * A * C;
        if (A < 1e-9 || disc < 0) continue;
        double t2 = (-B + std::sqrt(disc)) / (2 * A);
        if (t2 >= 0 && t2 <= 1) { look = a + d * t2; found = true; }
    }
    if (!found && P.size() >= 2) {
        // beyond the end: extend the last segment so the vehicle keeps tracking the final heading
        Vec3 a = P[P.size() - 2], b = P.back(); a.z = b.z = 0;
        Vec3 dir = (b - a).normalized();
        Vec3 r0{ref.x, ref.y, 0};
        double along = (r0 - b).dot(dir);
        look = b + dir * (std::max(0.0, along) + Ld);
    }
    Vec3 dd = P.back() - ref; dd.z = 0;
    distToEnd = dd.length();
    return look;
}

double AutoDriver::trailerReverseSteer(const Vehicle& v, double& distToEnd) {
    // Reversing an articulated vehicle: pure pursuit for the trailer's axle group (the kingpin is
    // its "steering"), giving a wanted articulation angle, which the tractor steering holds.
    const auto& P = plan_.path;
    const Vehicle& tr = *v.trailer();
    Vec3 ref = tr.bodyToWorld({tr.axleGroupX(), 0, 0});
    while (target_ + 1 < P.size()) {
        Vec3 d = P[target_] - ref; d.z = 0;
        Vec3 seg = P[target_ + 1] - P[target_]; seg.z = 0;
        if (d.length() < 2.0 || d.dot(seg) < 0) ++target_; else break;
    }
    double speed = std::fabs(v.telemetry().forwardSpeed);
    double Ld = clamp(5.0 + 1.0 * speed, 5.5, 12.0);
    Vec3 look = lookahead(ref, Ld, distToEnd);
    Vec3 lb = tr.frame().transposeMul(look - ref);
    double alphaTravel = std::atan2(-lb.y, std::max(0.1, -lb.x));     // in the travel (rearward) frame
    double kappa = 2.0 * std::sin(alphaTravel) / Ld;
    double L = std::max(1.0, tr.profile().coupling.kingpinX - tr.axleGroupX());
    double phiDes = clamp(std::asin(clamp(-L * kappa, -0.95, 0.95)), deg2rad(-45.0), deg2rad(45.0));
    double phi = v.hitch().articulation;
    double wb = v.frontAxleX() - v.rearAxleX();
    double delta = std::atan(wb * (std::sin(phi) / L - 0.6 * (phiDes - phi)));
    const auto& S = v.profile().steering;
    double ratio = (S.lockToLockDeg / 2) / S.maxRoadWheelDeg;
    return clamp(rad2deg(delta) * ratio, -S.lockToLockDeg / 2, S.lockToLockDeg / 2);
}

double AutoDriver::pursuitSteer(const Vehicle& v, double& distToEnd) {
    const auto& P = plan_.path;
    distToEnd = 0;
    if (P.empty()) return 0;
    bool rev = plan_.reverse;
    if (rev && v.trailer() && v.hitch().coupled) return trailerReverseSteer(v, distToEnd);
    // Pure pursuit on the rear (non-steered) axle; when reversing the lookahead point lies behind.
    Vec3 ref = v.bodyToWorld({v.rearAxleX(), 0, 0});
    // advance target index past points that are behind / close
    while (target_ + 1 < P.size()) {
        Vec3 d = P[target_] - ref; d.z = 0;
        Vec3 seg = P[target_ + 1] - P[target_]; seg.z = 0;
        if (d.length() < 2.0 || d.dot(seg) < 0) ++target_; else break;
    }
    double speed = std::fabs(v.telemetry().forwardSpeed);
    double Ld = clamp(3.0 + 0.6 * speed, 3.5, 20.0);
    Vec3 look = lookahead(ref, Ld, distToEnd);
    Vec3 lb = v.frame().transposeMul(look - ref);
    double alpha = std::atan2(lb.y, std::max(0.1, rev ? -lb.x : lb.x));
    double wb = v.frontAxleX() - v.rearAxleX();
    double delta = std::atan(2.0 * wb * std::sin(alpha) / Ld);
    const auto& S = v.profile().steering;
    double ratio = (S.lockToLockDeg / 2) / S.maxRoadWheelDeg;
    return clamp(rad2deg(delta) * ratio, -S.lockToLockDeg / 2, S.lockToLockDeg / 2);
}

DriverInputs AutoDriver::update(const Vehicle& v, double dt) {
    const auto& ps = v.powertrain().state();
    if (plan_.joinNearest && !joined_ && plan_.path.size() > 1) {
        // start part-way along the path: aim for the first point ahead of the nearest one
        joined_ = true;
        Vec3 p = v.position();
        double best = 1e18;
        for (std::size_t i = 0; i < plan_.path.size(); ++i) { Vec3 d = plan_.path[i] - p; d.z = 0; if (d.dot(d) < best) { best = d.dot(d); target_ = i; } }
        if (target_ + 1 < plan_.path.size()) ++target_;
    }
    bool manual = v.profile().gearbox.type == TransmissionType::Manual;
    double fwd = v.telemetry().forwardSpeed;
    double speed = std::fabs(fwd);
    timer_ += dt;
    out_.shiftUp = out_.shiftDown = false;
    out_.autoSelector = 0;
    out_.mirrorCheckLeft = out_.mirrorCheckRight = out_.mirrorCheckCentre = false;
    int driveGear = plan_.reverse ? -1 : 1;

    switch (phase_) {
        case Phase::Start:
            if (timer_ < pause_ || plan_.path.empty()) {
                if (plan_.path.empty() && timer_ >= pause_) { phase_ = Phase::Done; break; }   // a wait-only leg
                // parked wait before this leg (lets trailer legs wind, gives the trainee time to observe)
                out_.handbrake = 1; out_.brake = 0.3; out_.throttle = 0; out_.clutch = manual ? 1.0 : 0.0;
                out_.ignition = true; out_.starter = false;
                break;
            }
            out_ = DriverInputs{};
            out_.handbrake = 1; out_.brake = 0.3; out_.clutch = 1; out_.seatbelt = plan_.doProcedure;
            out_.ignition = true;
            out_.steeringWheelDeg = v.telemetry().steeringWheelDeg;
            if (ps.running) { phase_ = Phase::Prepare; timer_ = 0; }
            else { phase_ = Phase::Crank; timer_ = 0; }
            break;
        case Phase::Crank:
            out_.starter = !ps.running && timer_ < 3.0;
            if (ps.running && timer_ > 0.5) { out_.starter = false; phase_ = Phase::Prepare; timer_ = 0; }
            break;
        case Phase::Prepare: {
            out_.clutch = 1; out_.brake = 0.4;
            const TransferSpec& T = v.profile().transfer;
            if (T.present && timer_ < dt * 1.5) {
                if (!plan_.transfer.empty()) { int m = T.modeFromName(plan_.transfer); if (m >= 0) { xferWant_ = m; xferAuto_ = false; } }
            }
            // a range change needs the selector in N on an automatic; wait for the transfer to engage
            bool xferPending = T.present && xferWant_ >= 0 && xferWant_ != v.transfer().mode;
            if (xferPending && !manual) { out_.autoSelector = 'N'; if (timer_ > 0.2) timer_ = 0.2; }
            if (timer_ > 0.3 && timer_ < 0.6) out_.mirrorCheckRight = true;
            if (timer_ > 0.6 && timer_ < 0.9) out_.mirrorCheckCentre = true;
            if (plan_.doProcedure && !plan_.reverse) out_.indicatorLeft = timer_ > 0.5 && timer_ < 4.0;  // pull out to the left lane side
            if (manual) out_.gear = driveGear;
            else if (timer_ > 0.2) out_.autoSelector = plan_.reverse ? 'R' : 'D';
            if (timer_ > 1.5) { out_.handbrake = 0; }
            if (xferPending && timer_ > 1.4) timer_ = 1.4;
            if (timer_ > 2.0) { phase_ = plan_.tugTest ? Phase::Tug : Phase::Launch; timer_ = 0; integ_ = 0; }
            break;
        }
        case Phase::Tug: {
            // Tug test: bring the clutch up gently against the trailer brake; the combination must
            // not move. Hold the pull for 2 s, then declutch and park.
            out_.handbrake = 0; out_.brake = 0;
            double pull = v.trailer() ? v.hitch().forceLong : 0.0;
            if (manual) {
                out_.gear = 1;
                double idle = v.profile().engine.idleRpm;
                out_.throttle = 0.2;
                if (ps.engineRpm < 0.75 * idle || pull > 12000) out_.clutch = std::min(1.0, out_.clutch + dt * 1.5);
                else if (pull < 9000 && ps.engineRpm > 0.85 * idle) out_.clutch = std::max(0.0, out_.clutch - dt * 0.35);
            } else { out_.autoSelector = timer_ < 0.1 ? 'D' : 0; out_.throttle = 0.15; }
            if (pull > 6000) integ_ += dt;
            if (integ_ > 2.0 || speed > 0.3 || timer_ > 12.0) { out_.clutch = 1; out_.throttle = 0; out_.brake = 0.6; phase_ = Phase::Parking; timer_ = 0; }
            break;
        }
        case Phase::Launch: {
            out_.handbrake = 0;
            out_.brake = 0;
            double dist; out_.steeringWheelDeg = pursuitSteer(v, dist);
            if (manual) {
                // Biting point management: hold rpm around 1.6x idle while the clutch comes up.
                // A launch that drags on (soft sand, mud, uphill with a load) gets more revs and throttle
                // after 3 s, as a driver would give it, instead of creeping on a slipping clutch.
                double idle = v.profile().engine.idleRpm;
                double extra = clamp((timer_ - 3.0) * 0.25, 0.0, 1.0);
                double rpmErr = ((1.7 + 0.8 * extra) * idle - ps.engineRpm) / idle;
                out_.throttle = clamp(0.18 + 0.6 * rpmErr, 0.05, 0.6 + 0.3 * extra);
                double rate = ps.engineRpm > 1.3 * idle ? -0.9 : (ps.engineRpm < 1.1 * idle ? 0.6 : -0.15);
                out_.clutch = clamp(out_.clutch + dt * rate, 0.0, 1.0);
                if (out_.clutch <= 0.0 || speed > 2.5) { out_.clutch = 0; phase_ = Phase::Drive; timer_ = 0; }
            } else {
                out_.throttle = 0.25 + 0.45 * clamp((timer_ - 3.0) * 0.25, 0.0, 1.0);   // more throttle for a dragging launch (sand, mud)
                if (speed > 1.0) { phase_ = Phase::Drive; timer_ = 0; }
            }
            if (timer_ > 1.0) out_.indicatorLeft = false;
            break;
        }
        case Phase::Drive:
        case Phase::Stopping: {
            if (!ps.running && !ps.cranking && capUsed_) {
                // stalled in traffic: restart the engine and move off again
                trafficHold_ = false; phase_ = Phase::Start; timer_ = 0;
                break;
            }
            out_.indicatorLeft = false;
            double distEnd;
            out_.steeringWheelDeg = pursuitSteer(v, distEnd);
            if (plan_.untilCoupled && v.trailer() && v.hitch().coupled) { out_.throttle = 0; out_.brake = 0.6; out_.clutch = 1; phase_ = Phase::Parking; timer_ = 0; break; }
            if (trafficHold_) {
                // waiting for traffic: hold on the footbrake, move off again once the way is clear
                if (capMps_ > 2.0) {
                    trafficHold_ = false; timer_ = 0; integ_ = 0; phase_ = Phase::Launch; holdT_ = 0;
                    if (manual) { out_.gear = driveGear; out_.clutch = 1; }
                } else {
                    out_.brake = 0.5; out_.throttle = 0; out_.clutch = manual ? 1.0 : 0.0;
                    holdT_ += dt;
                    if (plan_.holdHandbrakeS > 0 && holdT_ >= plan_.holdHandbrakeS) out_.handbrake = 1;   // long halt: secure the vehicle
                    break;
                }
            }
            double cruise = std::min(plan_.cruiseKph, condMaxKph_) / 3.6;
            if (target_ < plan_.pointKph.size() && plan_.pointKph[target_] > 0) cruise = std::min(cruise, plan_.pointKph[target_] / 3.6);
            // stopping distance targets (front bumper at stop point / path end)
            double stopPointDist = 1e9, endDist = 1e9;
            if (plan_.hasStopPoint && !stopDone_) {
                Vec3 f = v.bodyToWorld({plan_.reverse ? -v.profile().length / 2 : v.profile().length / 2, 0, 0});
                Vec3 d = plan_.stopPoint - f; d.z = 0;
                Vec3 h = v.frame().c0 * (plan_.reverse ? -1.0 : 1.0);
                stopPointDist = d.dot(h);
            }
            if (plan_.stopAtEnd) {
                // distance from the reference axle to the leading bumper in the direction of travel
                double extra = plan_.reverse ? (v.rearAxleX() + v.profile().length / 2) : (v.profile().length / 2 - v.rearAxleX());
                if (plan_.reverse && v.trailer() && v.hitch().coupled) extra = v.trailer()->axleGroupX() + v.trailer()->profile().length / 2;
                endDist = distEnd - extra;
            }
            double stopDist = std::min(stopPointDist, endDist);
            double vDes = cruise;
            if (stopDist < 1e8) vDes = std::min(cruise, std::sqrt(std::max(0.0, 2 * plan_.brakeDecel * std::max(0.0, stopDist - 0.15))));
            if (plan_.cornerLatAccel > 0) {
                // Corner speed: estimate curvature from heading change over 6 m chords ahead and
                // brake early enough (plan deceleration) to reach each corner at its limit speed.
                const auto& P = plan_.path;
                double ahead = 0;
                for (std::size_t i = target_; i + 2 < P.size() && ahead < 60; ++i) {
                    Vec3 a = P[i], b = P[i + 1];
                    double seg = std::hypot(b.x - a.x, b.y - a.y);
                    std::size_t j = i + 1; double len = seg;
                    while (j + 1 < P.size() && len < 6.0) { len += std::hypot(P[j + 1].x - P[j].x, P[j + 1].y - P[j].y); ++j; }
                    if (len < 1.0) { ahead += seg; continue; }
                    double h0 = std::atan2(b.y - a.y, b.x - a.x), h1 = std::atan2(P[j].y - P[j - 1].y, P[j].x - P[j - 1].x);
                    double k = std::fabs(wrapAngle(h1 - h0)) / len;
                    if (k > 1e-3) {
                        double vc = std::max(2.5, std::sqrt(plan_.cornerLatAccel / k));
                        vDes = std::min(vDes, std::sqrt(vc * vc + 2 * plan_.brakeDecel * ahead));
                    }
                    ahead += seg;
                }
            }
            // Traffic cap: follow drops in it at a comfortable rate unless the drop is an emergency.
            {
                double prev = std::min(capRamp_, speed + 0.5);
                if (!capUrgent_ && capMps_ < prev && prev - capMps_ < 6.0) capRamp_ = std::max(capMps_, prev - 2.5 * dt);
                else capRamp_ = capMps_;
            }
            if (capRamp_ < vDes) {
                vDes = std::max(0.0, capRamp_);
                if (capMps_ < 0.5 && speed < 0.6) trafficHold_ = true;
            }
            if (manual && capUsed_ && !plan_.reverse && speed < 1.5 && vDes > speed + 1.0 && ps.gear != driveGear && pendingGear_ == 0) {
                // crawled almost to a stop for traffic in a high gear: move off again from first
                out_.gear = driveGear; out_.clutch = 1; out_.throttle = 0; phase_ = Phase::Launch; timer_ = 0; integ_ = 0;
                break;
            }
            double err = vDes - speed;
            integ_ = clamp(integ_ + err * dt, -3, 3);
            double cmd = 0.25 * err + 0.05 * integ_;
            // Flagged steep sections (max_gear set): feed forward the grade so the climb does not bog down.
            if (maxGearNow() > 0) cmd += clamp(std::sin(v.telemetry().pitch) * (plan_.reverse ? -1.5 : 1.5), -0.6, 0.6);
            out_.throttle = cmd > 0 ? clamp(cmd, 0.0, 0.85) : 0;
            out_.brake = cmd < -0.05 ? clamp(-cmd * 0.8, 0.0, 1.0) : 0;
            if (stopDist < 0.6 && speed < 1.5) { out_.brake = std::max(out_.brake, 0.5); out_.throttle = 0; }
            {   // soft ground (sand, mud): ease off when the driven wheels spin, as a driver feels it
                double spin = 0; int nd = 0; bool softGround = false;
                for (const auto& w : v.wheels()) if (w.driven) {
                    spin += w.omega * w.tyre.radius; ++nd;
                    if (surfaceProps(w.surface).sinkage >= 0.05) softGround = true;
                }
                if (softGround && nd > 0 && spin / nd - speed > std::max(1.5, 0.3 * speed)) out_.throttle *= 0.6;
            }
            fourWheelDrive(v, dt, speed);
            if (phase_ == Phase::Prepare) break;   // stopping to select low range
            if (manual) {
                double idle = v.profile().engine.idleRpm, red = v.profile().engine.redlineRpm;
                shiftTimer_ = std::max(0.0, shiftTimer_ - dt);
                if (pendingGear_ != 0) {
                    out_.clutch = 1; out_.throttle = 0;
                    if (shiftTimer_ < 0.25) out_.gear = pendingGear_;
                    if (shiftTimer_ <= 0) { pendingGear_ = 0; }
                } else {
                    out_.clutch = (speed < 2.0 && out_.brake > 0) ? 1.0 : std::max(0.0, out_.clutch - dt * 2.0);
                    // braking hard for traffic: declutch before the engine labours below idle
                    if (capUsed_ && out_.brake > 0.2 && ps.gear > 0 && ps.engineRpm < v.profile().engine.idleRpm * 1.2) out_.clutch = 1.0;
                    int g = ps.gear;
                    sinceShift_ += dt;
                    const auto& R = v.profile().gearbox.forward;
                    bool settled = out_.clutch <= 0.0 && sinceShift_ > 1.2;
                    double rpmAfterUp = (g > 0 && g < static_cast<int>(R.size())) ? ps.engineRpm * R[static_cast<std::size_t>(g)] / R[static_cast<std::size_t>(g - 1)] : 0;
                    // soft sand or mud: the revs come from wheelspin and a gear change loses the
                    // momentum, so hold the low gear until the vehicle itself is moving (docs/SEASONS.md)
                    bool soft = false;
                    for (const auto& w : v.wheels()) if (w.driven && surfaceProps(w.surface).sinkage >= 0.05) soft = true;
                    if (soft && speed < 4.0 * g) rpmAfterUp = 0;
                    if (settled && !plan_.reverse && g > 0 && g < (maxGearNow() > 0 ? std::min(maxGearNow(), v.powertrain().forwardGears()) : v.powertrain().forwardGears()) && ps.engineRpm > std::min(0.62 * red, 2300.0)
                        && rpmAfterUp > 1.5 * idle && out_.throttle > 0.05) { pendingGear_ = g + 1; shiftTimer_ = 0.5; sinceShift_ = 0; }
                    else if (settled && !plan_.reverse && g > 1 && ps.engineRpm < idle * 1.35) { pendingGear_ = g - 1; shiftTimer_ = 0.5; sinceShift_ = 0; }
                    else if (settled && !plan_.reverse && maxGearNow() > 0 && g > maxGearNow()) { pendingGear_ = g - 1; shiftTimer_ = 0.5; sinceShift_ = 0; }
                    if (ps.gear == 0 && speed < 1.0 && out_.brake == 0 && !(stopDist < 1.0)) { out_.gear = driveGear; out_.clutch = 1; phase_ = Phase::Launch; }
                }
            }
            if (stopDist < 0.8 && speed < 0.05) {
                phase_ = stopPointDist <= endDist ? Phase::Hold : Phase::Parking;
                timer_ = 0;
            }
            break;
        }
        case Phase::Hold:
            out_.brake = 0.5; out_.throttle = 0; out_.clutch = manual ? 1.0 : 0.0; out_.hazard = plan_.hazardWhenStopped;
            if (timer_ > plan_.stopHoldSeconds) {
                stopDone_ = true;
                if (manual) { out_.gear = driveGear; phase_ = Phase::Launch; out_.clutch = 1; } else phase_ = Phase::Launch;
                timer_ = 0;
            }
            break;
        case Phase::Parking:
            // stopped with the clutch down: leave a low range the driver chose for the ground
            if (xferAuto_ && xferWant_ == 2) {
                bool soft = false;
                for (const auto& w : v.wheels()) if (surfaceProps(w.surface).sinkage >= 0.05) soft = true;
                if (!soft) xferWant_ = 0;
            }
            out_.brake = 0.6; out_.throttle = 0; out_.handbrake = 1; out_.hazard = plan_.hazardWhenStopped;
            if (manual) { out_.clutch = 1; if (timer_ > 0.5) out_.gear = 0; if (timer_ > 1.0) out_.clutch = 0; }
            else if (timer_ > 0.5) out_.autoSelector = 'P';
            if (timer_ > 1.5) { out_.brake = 0; phase_ = Phase::Done; }
            break;
        case Phase::Done:
            out_.handbrake = 1; out_.throttle = 0; out_.brake = 0; out_.hazard = plan_.hazardWhenStopped;
            break;
    }
    out_.headlights = condLights_; out_.fogLights = condFog_; out_.wipers = condWipers_;
    out_.blackout = condBlackout_; out_.nightVision = condNvg_;
    out_.transfer = v.profile().transfer.present ? xferWant_ : -1;
    out_.diffLock = false;
    return out_;
}

// The reference driver's use of a part-time 4x4 (docs/FOURWD.md): 4H on reaching sand or mud
// (shift on the move), back to 2H after a while on sealed road; if it bogs down in 4H it stops,
// selects 4L with the clutch down and moves off again.
void AutoDriver::fourWheelDrive(const Vehicle& v, double dt, double speed) {
    const TransferSpec& T = v.profile().transfer;
    if (!T.present || T.fullTime || !plan_.transfer.empty()) return;
    bool soft = false, sealed = true;
    for (const auto& w : v.wheels()) {
        if (surfaceProps(w.surface).sinkage >= 0.05) soft = true;
        if (w.surface != Surface::Asphalt && w.surface != Surface::Concrete) sealed = false;
    }
    int mode = v.transfer().mode;
    if (soft && mode == 0 && speed * 3.6 < T.highShiftMaxKph) { xferWant_ = 1; xferAuto_ = true; }
    sealedT_ = sealed ? sealedT_ + dt : 0;
    if (xferAuto_ && mode == 1 && sealedT_ > 5.0) xferWant_ = 0;
    if (soft && mode == 1 && speed < 0.5 && out_.throttle > 0.3) stuckT_ += dt; else stuckT_ = std::max(0.0, stuckT_ - dt);
    if (stuckT_ > 4.0) {
        stuckT_ = 0; xferWant_ = 2; xferAuto_ = true;
        out_.throttle = 0; out_.brake = 0.4; out_.clutch = 1;
        phase_ = Phase::Prepare; timer_ = 0; pendingGear_ = 0;
    }
}

}  // namespace ids
