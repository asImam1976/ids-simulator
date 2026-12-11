#include "ids/interaction.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace ids {

InteractionRules InteractionRules::fromJson(const Json& j) {
    InteractionRules r;
    if (!j.isObject()) return r;
    r.enabled = j.getBool("enabled", true);
    const Json& f = j["following"];
    r.minHeadway = f.get("min_headway_s", r.minHeadway);
    r.heavyHeadway = f.get("heavy_headway_s", r.heavyHeadway);
    r.heavyMassKg = f.get("heavy_mass_kg", r.heavyMassKg);
    r.followMinKph = f.get("min_speed_kph", r.followMinKph);
    r.followMinDuration = f.get("min_duration_s", r.followMinDuration);
    r.followPenalty = f.get("penalty", r.followPenalty);
    const Json& g = j["give_way"];
    r.giveWayPenalty = g.get("penalty", r.giveWayPenalty);
    r.giveWayCritical = g.getBool("critical", r.giveWayCritical);
    const Json& p = j["pedestrians"];
    r.pedClearance = p.get("clearance_m", r.pedClearance);
    r.pedMinKph = p.get("min_speed_kph", r.pedMinKph);
    r.pedPenalty = p.get("penalty", r.pedPenalty);
    r.pedCritical = p.getBool("critical", r.pedCritical);
    return r;
}

void InteractionAssessor::begin(const InteractionRules& rules, int vehicle) {
    r_ = rules; vehicle_ = vehicle;
    belowTimer_ = clearTimer_ = 0; followActive_ = false; minHeadway_ = 1e9; timeBelow_ = 0;
    giveWayCount_ = pedCount_ = followCount_ = 0; pedScored_.clear();
}

bool InteractionAssessor::leader(const World& world, const TrafficSystem& traffic, int vi, double& gap, double& leaderSpeed, std::string& who) {
    const Vehicle& v = *world.vehicles[static_cast<std::size_t>(vi)];
    Vec3 p = v.position();
    double yaw = std::atan2(v.frame().c0.y, v.frame().c0.x);
    double cs = std::cos(yaw), sn = std::sin(yaw);
    double L = v.profile().length, W = v.profile().width;
    gap = 1e9; leaderSpeed = 0;
    auto consider = [&](const Vec3& c, double oyaw, double olen, double ow, double ospeed, const std::string& name) {
        double dx = c.x - p.x, dy = c.y - p.y;
        double x = dx * cs + dy * sn, y = -dx * sn + dy * cs;
        if (x <= 0 || x > 150) return;
        if (std::fabs(wrapAngle(oyaw - yaw)) > deg2rad(35)) return;     // same direction of travel only
        if (std::fabs(y) > (W + ow) * 0.5 * 0.8) return;                 // in our lane
        double g = x - L * 0.5 - olen * 0.5;
        if (g < gap) { gap = std::max(0.0, g); leaderSpeed = ospeed * std::cos(wrapAngle(oyaw - yaw)); who = name; }
    };
    for (auto& c : traffic.vehicles())
        if (c.active) consider(c.pos, c.yaw, c.length, c.width, c.speed, "traffic vehicle " + std::to_string(c.id));
    for (std::size_t k = 0; k < world.vehicles.size(); ++k) {
        if (static_cast<int>(k) == vi) continue;
        const Vehicle& o = *world.vehicles[k];
        consider(o.position(), std::atan2(o.frame().c0.y, o.frame().c0.x), o.profile().length, o.profile().width,
                 std::max(0.0, o.telemetry().forwardSpeed), "trainee vehicle " + std::to_string(k + 1));
    }
    return gap < 1e8;
}

void InteractionAssessor::update(const World& world, const TrafficSystem& traffic, const std::vector<TrafficNotice>& notices, Assessor& a) {
    if (!r_.enabled || a.finished() || vehicle_ >= static_cast<int>(world.vehicles.size())) return;
    const Vehicle& v = *world.vehicles[static_cast<std::size_t>(vehicle_)];
    const double dt = World::kControlDt, t = world.time();
    double speed = std::max(0.0, v.telemetry().forwardSpeed), kph = speed * 3.6;

    // 1. following distance (time gap to the vehicle ahead in the same lane)
    double need = (v.profile().curbMass + v.payload() > r_.heavyMassKg ? r_.heavyHeadway : r_.minHeadway) * headwayScale_;
    double gap, ls; std::string who;
    bool have = leader(world, traffic, vehicle_, gap, ls, who);
    double headway = have && speed > 0.5 ? gap / speed : 1e9;
    if (kph >= r_.followMinKph && headway < need) {
        belowTimer_ += dt; timeBelow_ += dt; clearTimer_ = 0;
        minHeadway_ = std::min(minHeadway_, headway);
        if (!followActive_ && belowTimer_ >= r_.followMinDuration) {
            followActive_ = true; ++followCount_;
            char b[160]; std::snprintf(b, sizeof b, "following too closely: %.1f s gap to %s at %.0f km/h (keep at least %g s)", headway, who.c_str(), kph, std::round(need * 10) / 10);
            a.addEvent(t, "following_distance", b, r_.followPenalty, false);
        }
    } else {
        clearTimer_ += dt;
        if (clearTimer_ > 3.0) { belowTimer_ = 0; followActive_ = false; }
    }

    // 2. give way: traffic had to brake hard because the trainee pulled out, cut in or blocked a junction
    for (auto& n : notices) {
        if (n.trainee != vehicle_) continue;
        ++giveWayCount_;
        char b[160];
        if (n.type == "junction_conflict") std::snprintf(b, sizeof b, "failed to give way at a junction: traffic vehicle %d braked at %.1f m/s2", n.entity, n.value);
        else std::snprintf(b, sizeof b, "pulled out or cut in: traffic vehicle %d had to brake at %.1f m/s2", n.entity, n.value);
        a.addEvent(n.time, "give_way", b, r_.giveWayPenalty, r_.giveWayCritical);
    }

    // 3. pedestrians crossing: passing close to someone on the carriageway without stopping
    if (kph >= r_.pedMinKph) {
        const Mat3& F = v.frame();
        Vec3 p = v.position();
        double hl = v.profile().length * 0.5, hw = v.profile().width * 0.5;
        for (auto& ped : traffic.pedestrians()) {
            if (!ped.active || ped.state != Pedestrian::State::Cross) continue;
            if (std::find(pedScored_.begin(), pedScored_.end(), ped.id) != pedScored_.end()) continue;
            Vec3 lp = F.transposeMul(ped.pos - p);
            double ex = std::max(0.0, std::fabs(lp.x) - hl), ey = std::max(0.0, std::fabs(lp.y) - hw);
            double clearance = std::hypot(ex, ey);
            if (clearance < r_.pedClearance) {
                pedScored_.push_back(ped.id); ++pedCount_;
                char b[160]; std::snprintf(b, sizeof b, "did not give way to pedestrian %d crossing (%.1f m clearance at %.0f km/h)", ped.id, clearance, kph);
                a.addEvent(t, "pedestrian_give_way", b, r_.pedPenalty, r_.pedCritical);
            }
        }
    }
    a.setMetric("min_headway_s", minHeadway_ < 1e8 ? std::round(minHeadway_ * 100) / 100 : -1.0);
    a.setMetric("time_too_close_s", std::round(timeBelow_ * 10) / 10);
    a.setMetric("give_way_faults", giveWayCount_);
    a.setMetric("pedestrian_faults", pedCount_);
}

}  // namespace ids
