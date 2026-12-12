#include "ids/fourwd.h"
#include <cmath>
#include <cstdio>
#include "ids/assessment.h"
#include "ids/vehicle.h"

namespace ids {

FourWdRules FourWdRules::fromJson(const Json& j) {
    FourWdRules r;
    if (!j.isObject()) return r;
    r.enabled = j.getBool("enabled", true);
    r.start = j.get("start", "");
    const Json& w = j["wind_up"];
    r.windUpPenalty = w.get("penalty", r.windUpPenalty); r.windUpGrace = w.get("grace_s", r.windUpGrace);
    const Json& d = j["diff_lock"];
    r.diffLockPenalty = d.get("penalty", r.diffLockPenalty); r.diffLockGrace = d.get("grace_s", r.diffLockGrace);
    r.refusedPenalty = j["refused"].get("penalty", r.refusedPenalty);
    const Json& s = j["soft_ground_2wd"];
    r.soft2wdPenalty = s.get("penalty", r.soft2wdPenalty); r.soft2wdGrace = s.get("grace_s", r.soft2wdGrace);
    return r;
}

void FourWdMonitor::begin(const FourWdRules& r, int vehicle) {
    *this = FourWdMonitor{};
    r_ = r; vehicle_ = vehicle;
}

void FourWdMonitor::update(const World& world, const std::vector<SimEvent>& events, Assessor& a) {
    if (vehicle_ < 0 || static_cast<std::size_t>(vehicle_) >= world.vehicles.size()) return;
    const Vehicle& v = *world.vehicles[static_cast<std::size_t>(vehicle_)];
    const TransferSpec& T = v.profile().transfer;
    if (!T.present) return;
    const TransferState& x = v.transfer();
    const double dt = World::kControlDt, t = world.time();
    const double kph = std::fabs(v.telemetry().forwardSpeed) * 3.6;
    const bool moving = kph > 3.0;
    if (moving) { modeS_[std::max(0, std::min(2, x.mode))] += dt; if (x.rearLocked) lockS_ += dt; }
    if (!r_.enabled) return;
    // ground under the wheels: every wheel on a dry sealed road / any wheel on soft ground
    bool sealedDry = !v.wheels().empty(), soft = false;
    for (const auto& w : v.wheels()) {
        bool sealed = w.surface == Surface::Asphalt || w.surface == Surface::Concrete;
        if (!sealed || world.terrain.isWet(w.contactPoint.x, w.contactPoint.y)) sealedDry = false;
        if (surfaceProps(w.surface).sinkage >= 0.05) soft = true;
    }
    char b[200];
    for (const auto& e : events) {
        if (e.vehicle != vehicle_ || e.type != "transfer_refused") continue;
        ++faults_;
        if (r_.refusedPenalty > 0) a.addEvent(e.time, "four_wd_selector", "4x4 selector forced: " + e.detail, r_.refusedPenalty, false);
    }
    // driveline wind-up: front and rear shafts locked together on a dry sealed road
    if (moving && x.centreLocked && sealedDry) {
        windT_ += dt;
        if (!windScored_ && windT_ >= r_.windUpGrace) {
            windScored_ = true; ++faults_;
            std::snprintf(b, sizeof b, "%s on a dry sealed road: select %s (front and rear shafts locked together wind up the driveline and scrub the tyres in turns)",
                          T.modeName(x.mode), T.modeName(0));
            if (r_.windUpPenalty > 0) a.addEvent(t, "four_wd_wind_up", b, r_.windUpPenalty, false);
        }
    } else if (!x.centreLocked || !sealedDry) { windT_ = 0; windScored_ = false; }
    // rear differential lock on a hard road: the vehicle will not steer properly
    if (moving && x.rearLocked && sealedDry) {
        lockT_ += dt;
        if (!lockScored_ && lockT_ >= r_.diffLockGrace) {
            lockScored_ = true; ++faults_;
            if (r_.diffLockPenalty > 0) a.addEvent(t, "four_wd_diff_lock", "rear differential lock left engaged on a sealed road: release it once through the soft ground", r_.diffLockPenalty, false);
        }
    } else if (!x.rearLocked || !sealedDry) { lockT_ = 0; lockScored_ = false; }
    // optional: two-wheel drive in sand or mud
    if (r_.soft2wdPenalty > 0 && moving && soft && !T.fullTime && x.mode == 0) {
        softT_ += dt;
        if (!softScored_ && softT_ >= r_.soft2wdGrace) {
            softScored_ = true; ++faults_;
            a.addEvent(t, "four_wd_soft_ground", "driving on sand or mud in 2H: select 4H (or 4L) before the soft ground", r_.soft2wdPenalty, false);
        }
    } else if (!soft || x.mode != 0) { softT_ = 0; softScored_ = false; }
}

}  // namespace ids
