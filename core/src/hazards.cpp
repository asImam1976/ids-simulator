// IDS Engine - hazard perception (docs/HAZARDS.md). See hazards.h.
#include "ids/hazards.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <stdexcept>

namespace ids {

namespace {
Vec3 fwdOf(double hdg) { return {std::cos(hdg), std::sin(hdg), 0}; }
Vec3 leftOf(double hdg) { return {-std::sin(hdg), std::cos(hdg), 0}; }
double dot2(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y; }
double dist2d(const Vec3& a, const Vec3& b) { return std::hypot(a.x - b.x, a.y - b.y); }
bool crossingType(const std::string& t) { return t == "pedestrian" || t == "goats" || t == "cattle"; }
const char* typeText(const std::string& t) {
    return t == "pedestrian" ? "pedestrian stepping out" : t == "goats" ? "goats crossing" : t == "cattle" ? "cattle on the road"
         : t == "pothole" ? "pothole" : t == "checkpoint" ? "checkpoint" : "hazard";
}
}  // namespace

// ------------------------------------------------------------------------------- data

HazardSpec HazardSpec::fromJson(const Json& j) {
    HazardSpec h;
    h.type = j.get("type", "pedestrian");
    if (h.type == "goat") h.type = "goats";
    if (h.type == "cow" || h.type == "cows") h.type = "cattle";
    if (h.type != "pedestrian" && h.type != "goats" && h.type != "cattle" && h.type != "pothole" && h.type != "checkpoint")
        throw std::runtime_error("hazards: unknown type '" + h.type + "' (pedestrian, goats, cattle, pothole, checkpoint)");
    h.id = j.get("id", h.type.c_str());
    const Json& p = j.has("position") ? j["position"] : j["center"];
    h.x = p[0].num(); h.y = p[1].num();
    h.headingDeg = j.get("heading_deg", 0.0);
    h.side = j.get("side", "right") == std::string("left") ? 1 : -1;
    if (h.type == "goats") { h.count = 4; h.speed = 1.0; h.triggerS = 4.0; h.triggerM = 40; h.holdS = 2; }
    if (h.type == "cattle") { h.count = 2; h.speed = 0.7; h.triggerS = 4.0; h.triggerM = 40; h.holdS = 6; }
    if (h.type == "checkpoint") h.holdS = 5;
    h.triggerS = j.get("trigger_s", h.triggerS);
    h.triggerM = j.get("trigger_m", h.triggerM);
    h.speed = std::max(0.2, j.get("speed_mps", h.speed));
    h.fromM = std::max(1.0, j.get("from_m", h.fromM));
    h.count = std::max(1, std::min(12, static_cast<int>(j.get("count", static_cast<double>(h.count)))));
    h.holdS = std::max(0.0, j.get("hold_s", h.holdS));
    h.radius = std::max(0.1, j.get("radius_m", h.radius));
    h.depth = std::max(0.0, j.get("depth_m", h.depth));
    h.approachKph = j.get("approach_kph", h.approachKph);
    h.throughKph = j.get("through_kph", h.throughKph);
    h.laneWidth = std::max(2.8, j.get("lane_width_m", h.laneWidth));
    return h;
}

Json HazardSpec::toJson() const {
    Json j = Json::object();
    j["id"] = id; j["type"] = type;
    Json p = Json::array(); p.push(x); p.push(y); j["position"] = p;
    j["heading_deg"] = headingDeg;
    if (crossingType(type)) { j["side"] = side > 0 ? "left" : "right"; j["trigger_s"] = triggerS; j["trigger_m"] = triggerM; j["speed_mps"] = speed; }
    if (type == "goats" || type == "cattle") { j["count"] = count; j["hold_s"] = holdS; }
    if (type == "pothole") { j["radius_m"] = radius; j["depth_m"] = depth; }
    if (type == "checkpoint") { j["approach_kph"] = approachKph; j["through_kph"] = throughKph; j["hold_s"] = holdS; }
    return j;
}

HazardScoring HazardScoring::fromJson(const Json& j) {
    HazardScoring r;
    r.reactionOkS = j.get("reaction_ok_s", r.reactionOkS);
    r.latePenalty = j.get("late_penalty", r.latePenalty);
    r.noReactionPenalty = j.get("no_reaction_penalty", r.noReactionPenalty);
    r.struckPenalty = j.get("struck_penalty", r.struckPenalty);
    r.struckCritical = j.getBool("struck_critical", r.struckCritical);
    r.slowKph = j.get("slow_kph", r.slowKph);
    r.potholeKph = j.get("pothole_kph", r.potholeKph);
    r.potholePenalty = j.get("pothole_penalty", r.potholePenalty);
    r.punctureKph = j.get("puncture_kph", r.punctureKph);
    r.checkpointZoneM = j.get("checkpoint_zone_m", r.checkpointZoneM);
    r.approachPenalty = j.get("checkpoint_approach_penalty", r.approachPenalty);
    r.noStopPenalty = j.get("checkpoint_no_stop_penalty", r.noStopPenalty);
    r.noStopCritical = j.getBool("checkpoint_no_stop_critical", r.noStopCritical);
    r.movedEarlyPenalty = j.get("checkpoint_moved_early_penalty", r.movedEarlyPenalty);
    r.throughPenalty = j.get("checkpoint_through_penalty", r.throughPenalty);
    r.mainBeamPenalty = j.get("checkpoint_main_beam_penalty", r.mainBeamPenalty);
    return r;
}

double HazardFigure::length() const {
    switch (kind) { case Goat: return 0.9; case Cow: return 2.1; case Drum: return 0.6; case Pole: return 0.15; default: return 0.5; }
}
double HazardFigure::width() const {
    switch (kind) { case Goat: return 0.35; case Cow: return 0.75; case Drum: return 0.6; case Pole: return 4.0; default: return 0.5; }
}
double HazardFigure::height() const {
    switch (kind) { case Goat: return 0.75; case Cow: return 1.4; case Drum: return 0.9; case Pole: return 1.0; default: return 1.7; }
}

// ------------------------------------------------------------------------------- setup

void HazardSystem::build(Hazard& h, World& world) {
    const HazardSpec& s = h.spec;
    double hdg = deg2rad(s.headingDeg);
    Vec3 P{s.x, s.y, 0}, F = fwdOf(hdg), L = leftOf(hdg);
    h.figures.clear();
    auto ground = [&](Vec3 p) { p.z = world.terrain.height(p.x, p.y); return p; };
    if (crossingType(s.type)) {
        int kind = s.type == "pedestrian" ? HazardFigure::Person : s.type == "goats" ? HazardFigure::Goat : HazardFigure::Cow;
        double out = s.fromM + (kind == HazardFigure::Cow ? 1.0 : 0.0);
        // a loose group: each animal a little further along the road and back from the kerb
        static const double kAlong[] = {0.0, 1.6, -1.3, 2.9, -2.4, 0.8, 3.8, -3.3, 1.9, -0.6, 4.6, -4.0};
        static const double kBack[] = {0.0, 0.9, 1.6, 0.4, 2.2, 1.3, 0.2, 2.7, 1.8, 0.6, 1.1, 2.4};
        for (int i = 0; i < s.count; ++i) {
            HazardFigure f; f.kind = kind;
            double along = s.count > 1 ? kAlong[i % 12] * (kind == HazardFigure::Cow ? 1.6 : 1.0) : 0.0;
            double back = s.count > 1 ? kBack[i % 12] : 0.0;
            f.from = ground(P + F * along + L * (s.side * (out + back)));
            f.to = ground(P + F * along - L * (s.side * (out + back)));
            f.pos = f.from;
            f.yaw = std::atan2(f.to.y - f.from.y, f.to.x - f.from.x);
            if (kind != HazardFigure::Person) f.yaw += (i % 2 ? 0.6 : -0.5);   // grazing, not yet facing the road
            f.delay = kind == HazardFigure::Person ? 0.0 : i * (kind == HazardFigure::Cow ? 1.5 : 0.8);
            double len = dist2d(f.from, f.to);
            if (kind == HazardFigure::Cow) { f.stopAt = len * 0.5 + (i % 2 ? 0.8 : -0.8); f.hold = s.holdS; }
            if (kind == HazardFigure::Goat && i == 1) { f.stopAt = len * 0.5; f.hold = s.holdS; }
            f.colour = (i * 7 + static_cast<int>(hz_.size()) * 3) % 5;
            h.figures.push_back(f);
        }
    } else if (s.type == "pothole") {
        Pothole ph; ph.id = "hz_" + std::to_string(&h - hz_.data()) + "_" + s.id;
        ph.center = P; ph.radius = s.radius; ph.depth = s.depth;
        world.terrain.addPothole(ph);
    } else if (s.type == "checkpoint") {
        double half = s.laneWidth * 0.5;
        HazardFigure pole; pole.kind = HazardFigure::Pole; pole.pos = ground(P + F * 1.0); pole.yaw = hdg; h.figures.push_back(pole);
        HazardFigure officer; officer.kind = HazardFigure::Officer; officer.pos = ground(P + F * 0.3 + L * (s.side * (half + 1.6)));
        officer.yaw = hdg + kPi; h.figures.push_back(officer);
        auto drum = [&](double a, double l) { HazardFigure d; d.kind = HazardFigure::Drum; d.pos = ground(P + F * a + L * l); d.yaw = hdg; h.figures.push_back(d); };
        drum(1.0, half + 0.5); drum(1.0, -(half + 0.5));            // barrier posts
        drum(-6.0, half + 0.6); drum(-6.0, -(half + 0.6));          // lead-in
        drum(9.0, half - 0.3); drum(9.0, half + 0.5);               // chicane: from the left ...
        drum(17.0, -(half - 0.3)); drum(17.0, -(half + 0.5));       // ... then from the right
        h.figures[0].colour = 0;
    }
}

void HazardSystem::begin(const std::vector<const Lesson*>& lessons, World& world) {
    hz_.clear(); scoring_.clear(); instructorCount_ = 0;
    world.terrain.removePotholes("hz_");
    for (std::size_t slot = 0; slot < lessons.size(); ++slot) {
        scoring_.push_back(HazardScoring::fromJson(lessons[slot]->hazardScoring));
        for (auto& j : lessons[slot]->hazards.items()) {
            Hazard h; h.spec = HazardSpec::fromJson(j); h.slot = static_cast<int>(slot);
            hz_.push_back(h);
        }
    }
    for (auto& h : hz_) build(h, world);
}

const HazardScoring& HazardSystem::rules(int slot) const {
    static const HazardScoring def;
    return slot >= 0 && slot < static_cast<int>(scoring_.size()) ? scoring_[static_cast<std::size_t>(slot)] : def;
}

void HazardSystem::startHazard(Hazard& h, double t, const Vehicle& v) {
    h.state = Hazard::State::Active;
    h.startTime = t;
    h.startSpeed = v.telemetry().speed;
    h.startThrottle = v.lastInputs().throttle;
    h.timer = 0;
}

// ------------------------------------------------------------------------------- per tick

void HazardSystem::readHits(const World& world) {
    for (const auto& d : world.dynamics) {
        if (d.id < kBodyIdBase || d.hitBy < 0) continue;
        int hi = (d.id - kBodyIdBase) / 32, fi = (d.id - kBodyIdBase) % 32;
        if (hi < 0 || hi >= static_cast<int>(hz_.size())) continue;
        Hazard& h = hz_[static_cast<std::size_t>(hi)];
        if (fi >= static_cast<int>(h.figures.size())) continue;
        HazardFigure& f = h.figures[static_cast<std::size_t>(fi)];
        if (f.kind == HazardFigure::Person || f.kind == HazardFigure::Goat || f.kind == HazardFigure::Cow || f.kind == HazardFigure::Officer) {
            if (!f.down) { f.down = true; f.speed = 0; }
            if (d.hitBy == h.slot) h.struck = true;
        }
    }
}

void HazardSystem::step(World& world) {
    const double dt = World::kControlDt;
    double t = world.time();
    world.dynamics.erase(std::remove_if(world.dynamics.begin(), world.dynamics.end(), [](const DynamicBody& d) { return d.id >= kBodyIdBase; }), world.dynamics.end());
    for (std::size_t hi = 0; hi < hz_.size(); ++hi) {
        Hazard& h = hz_[hi];
        const HazardSpec& s = h.spec;
        double hdg = deg2rad(s.headingDeg);
        Vec3 P{s.x, s.y, 0}, F = fwdOf(hdg);
        if (h.slot >= static_cast<int>(world.vehicles.size())) continue;
        const Vehicle& v = *world.vehicles[static_cast<std::size_t>(h.slot)];
        if (h.state == Hazard::State::Waiting && crossingType(s.type)) {
            Vec3 rel = v.position() - P;
            double front = dot2(rel, F) + v.profile().length * 0.5;
            double lat = dot2(rel, leftOf(hdg));
            double vAlong = dot2(v.body().averageVelocity(), F);
            if (front < 0 && std::fabs(lat) < 15 && vAlong > -0.5) {
                double tta = vAlong > 0.5 ? -front / vAlong : 1e9;
                if (tta <= s.triggerS || -front <= s.triggerM) startHazard(h, t, v);
            }
        }
        if (h.state == Hazard::State::Active && crossingType(s.type)) {
            h.timer += dt;
            bool allDone = true;
            for (auto& f : h.figures) {
                if (f.down) { f.speed = 0; continue; }
                double len = dist2d(f.from, f.to);
                if (h.timer < f.delay || f.s >= len) { f.speed = 0; allDone = allDone && f.s >= len; continue; }
                allDone = false;
                f.yaw = std::atan2(f.to.y - f.from.y, f.to.x - f.from.x);
                if (f.stopAt >= 0 && f.s >= f.stopAt && f.hold > 0) { f.hold -= dt; f.speed = 0; f.yaw += 0.5 * std::sin(h.timer * 0.7); continue; }
                f.speed = s.speed;
                f.s = std::min(len, f.s + f.speed * dt);
                f.pos = f.from + (f.to - f.from) * (f.s / std::max(1e-6, len));
                f.pos.z = world.terrain.height(f.pos.x, f.pos.y);
            }
            if (allDone && h.timer > 2.0) h.state = Hazard::State::Done;
        }
        if (s.type == "checkpoint" && h.cp >= 2 && !h.figures.empty()) h.figures[0].lift = std::min(1.0, h.figures[0].lift + dt / 2.5);
        // bodies
        for (std::size_t fi = 0; fi < h.figures.size() && fi < 32; ++fi) {
            const HazardFigure& f = h.figures[fi];
            if (!f.visible) continue;
            if (f.kind == HazardFigure::Pole && f.lift > 0.3) continue;   // raised: no longer in the way
            if (f.down && f.kind != HazardFigure::Cow) continue;          // a person or goat knocked down is not pushed again
            DynamicBody d;
            d.id = kBodyIdBase + static_cast<int>(hi) * 32 + static_cast<int>(fi);
            d.pedestrian = f.kind == HazardFigure::Person || f.kind == HazardFigure::Officer || f.kind == HazardFigure::Goat;
            d.center = f.pos; d.heading = f.yaw;
            d.length = d.pedestrian ? std::max(f.length(), f.width()) : f.length();
            d.width = d.pedestrian ? d.length : (f.kind == HazardFigure::Pole ? s.laneWidth + 1.0 : f.width());
            d.height = f.height();
            d.velocity = f.speed > 0 ? Vec3{std::cos(f.yaw) * f.speed, std::sin(f.yaw) * f.speed, 0} : Vec3{};
            d.mass = f.kind == HazardFigure::Cow ? 350 : f.kind == HazardFigure::Drum ? 200 : f.kind == HazardFigure::Pole ? 400 : 70;
            static const char* names[] = {"pedestrian (hazard)", "goat", "cow", "checkpoint officer", "checkpoint drum", "checkpoint barrier"};
            d.label = names[f.kind];
            world.dynamics.push_back(d);
        }
        (void)F;
    }
}

void HazardSystem::assess(World& world, int slot, Assessor& a, std::vector<std::string>& log) {
    if (slot >= static_cast<int>(world.vehicles.size())) return;
    Vehicle& v = *world.vehicles[static_cast<std::size_t>(slot)];
    const HazardScoring& R = rules(slot);
    const double dt = World::kControlDt;
    double t = world.time();
    double speed = v.telemetry().speed, kph = speed * 3.6;
    const DriverInputs& in = v.lastInputs();
    int reactions = 0, late = 0, missed = 0, struck = 0, potholes = 0; double reactSum = 0;
    auto say = [&](const std::string& m) { char b[24]; std::snprintf(b, sizeof b, "[%8.2f] ", t); log.push_back(b + m); };
    for (auto& h : hz_) {
        if (h.slot != slot) continue;
        const HazardSpec& s = h.spec;
        double hdg = deg2rad(s.headingDeg);
        Vec3 P{s.x, s.y, 0}, F = fwdOf(hdg), L = leftOf(hdg);
        Vec3 rel = v.position() - P;
        double front = dot2(rel, F) + v.profile().length * 0.5;
        double lat = dot2(rel, L);

        if (crossingType(s.type)) {
            if (h.state != Hazard::State::Waiting && h.startTime >= 0 && !h.scored) {
                if (h.timer <= dt * 1.5) say(std::string("hazard '") + s.id + "': " + typeText(s.type) + " (" + std::to_string(static_cast<int>(std::lround(h.startSpeed * 3.6))) + " km/h)");
                if (h.reaction < 0 && (in.brake > 0.15 || (h.startThrottle > 0.05 && in.throttle < 0.02))) h.reaction = t - h.startTime;
                bool passed = front > 1.0 && std::fabs(lat) < 10;
                bool stopped = speed < 0.3 && h.reaction >= 0;
                if (passed || stopped || h.state == Hazard::State::Done) {
                    h.scored = true;
                    if (h.startSpeed * 3.6 < R.slowKph) {
                        // already slow when it started: nothing to score
                    } else if (h.reaction < 0) {
                        if (passed && kph > R.slowKph) {
                            char b[160]; std::snprintf(b, sizeof b, "no response to %s (passed at %.0f km/h)", typeText(s.type), kph);
                            a.addEvent(t, "hazard_no_reaction", b, R.noReactionPenalty, false);
                        }
                    } else if (h.reaction > R.reactionOkS) {
                        char b[160]; std::snprintf(b, sizeof b, "late response to %s (%.1f s, expected within %.1f s)", typeText(s.type), h.reaction, R.reactionOkS);
                        a.addEvent(t, "hazard_late_reaction", b, R.latePenalty, false);
                    }
                }
            }
            if (h.struck && !h.struckScored) {
                h.struckScored = true;
                char b[160]; std::snprintf(b, sizeof b, "struck %s at %.0f km/h", s.type == "pedestrian" ? "the pedestrian" : s.type == "goats" ? "a goat" : "a cow", kph);
                a.addEvent(t, "hazard_struck", b, R.struckPenalty, R.struckCritical);
            }
        } else if (s.type == "pothole") {
            double R2 = (s.radius + 0.05) * (s.radius + 0.05);
            const auto& wheels = v.wheels();
            int hitWheel = -1;
            for (std::size_t i = 0; i < wheels.size(); ++i) {
                double dx = wheels[i].contactPoint.x - s.x, dy = wheels[i].contactPoint.y - s.y;
                if (dx * dx + dy * dy < R2) { hitWheel = static_cast<int>(i); break; }
            }
            if (hitWheel >= 0 && !h.potholeHit) {
                h.potholeHit = true; h.state = Hazard::State::Active; if (h.startTime < 0) h.startTime = t;
                char b[160]; std::snprintf(b, sizeof b, "hit pothole '%s' at %.0f km/h", s.id.c_str(), kph);
                say(b);
                if (kph > R.potholeKph) a.addEvent(t, "pothole_strike", b, R.potholePenalty, false);
                if (kph > R.punctureKph && s.depth >= 0.08 && !v.tracked() && !v.wheels()[static_cast<std::size_t>(hitWheel)].punctured) {
                    v.puncture(hitWheel);
                    say("tyre " + std::to_string(hitWheel) + " punctured by the pothole");
                }
            }
            if (h.potholeHit && dist2d(v.position(), P) > 12) h.potholeHit = false;   // ready for the next pass
        } else if (s.type == "checkpoint") {
            bool inZone = front > -R.checkpointZoneM && front < 26 && std::fabs(lat) < 10;
            if (!inZone) { if (h.cp == 2 && front >= 26) { h.cp = 3; h.state = Hazard::State::Done; } continue; }
            if (h.state == Hazard::State::Waiting) { h.state = Hazard::State::Active; h.startTime = t; say("checkpoint '" + s.id + "' ahead"); }
            if (h.cp <= 1 && in.highBeam && !h.cpBeamScored) {
                h.cpBeamScored = true;
                a.addEvent(t, "checkpoint_main_beam", "main beam on approaching a checkpoint (dazzles the officers)", R.mainBeamPenalty, false);
            }
            if (h.cp == 0) {
                if (front > -30 && front < 0) h.cpMaxApproach = std::max(h.cpMaxApproach, kph);
                auto scoreApproach = [&]() {
                    if (!h.cpApproachScored && h.cpMaxApproach > s.approachKph + 2) {
                        h.cpApproachScored = true;
                        char b[160]; std::snprintf(b, sizeof b, "approached the checkpoint at %.0f km/h (limit %.0f km/h)", h.cpMaxApproach, s.approachKph);
                        a.addEvent(t, "checkpoint_approach_speed", b, R.approachPenalty, false);
                    }
                };
                if (speed < 0.3 && front > -10 && front <= 0.5) {
                    h.cp = 1; h.cpHold = 0; h.cpStopAlong = front;
                    scoreApproach();
                    say("stopped at checkpoint '" + s.id + "'");
                } else if (front > 0.5) {
                    scoreApproach();
                    h.cp = 2; h.cpNoStopScored = true;
                    a.addEvent(t, "checkpoint_no_stop", "did not stop at the checkpoint", R.noStopPenalty, R.noStopCritical);
                }
            } else if (h.cp == 1) {
                h.cpHold += dt;
                if (front - h.cpStopAlong > 1.0 && !h.cpEarlyScored) {
                    h.cpEarlyScored = true; h.cp = 2;
                    a.addEvent(t, "checkpoint_moved_early", "moved off before being waved through at the checkpoint", R.movedEarlyPenalty, false);
                } else if (h.cpHold >= s.holdS) {
                    h.cp = 2;
                    say("checkpoint '" + s.id + "': waved through");
                }
            } else if (h.cp == 2) {
                if (front > 0 && front < 24 && kph > s.throughKph + 2) {
                    h.timer += dt;
                    if (h.timer > 1.0 && !h.cpThroughScored) {
                        h.cpThroughScored = true;
                        char b[160]; std::snprintf(b, sizeof b, "drove through the checkpoint at %.0f km/h (limit %.0f km/h)", kph, s.throughKph);
                        a.addEvent(t, "checkpoint_through_speed", b, R.throughPenalty, false);
                    }
                } else h.timer = 0;
            }
        }
    }
    // metrics over all of this trainee's hazards
    for (auto& h : hz_) {
        if (h.slot != slot) continue;
        if (crossingType(h.spec.type) && h.scored) {
            if (h.reaction >= 0) { ++reactions; reactSum += h.reaction; if (h.reaction > R.reactionOkS) ++late; }
            else if (h.startSpeed * 3.6 >= R.slowKph) ++missed;
        }
        struck += h.struck ? 1 : 0;
        potholes += (h.spec.type == "pothole" && h.startTime >= 0) ? 1 : 0;
    }
    if (!hz_.empty()) {
        a.setMetric("hazard_responses", reactions);
        a.setMetric("hazard_mean_reaction_s", reactions ? reactSum / reactions : 0.0);
        a.setMetric("hazard_late", late);
        a.setMetric("hazard_missed", missed);
        a.setMetric("hazard_struck", struck);
        a.setMetric("potholes_hit", potholes);
    }
}

// ------------------------------------------------------------------------------- instructor

bool HazardSystem::command(const std::string& args, World& world, int slot, Json& reply, std::string& logText) {
    std::istringstream is(args);
    std::string what; is >> what;
    if (what.empty() || what == "list" || what == "status") { reply["hazards"] = status(); return true; }
    if (what == "wave") {
        int n = 0;
        for (auto& h : hz_) if (h.slot == slot && h.spec.type == "checkpoint" && h.cp == 1) { h.cp = 2; ++n; }
        reply["waved"] = n;
        logText = n ? "checkpoint: waved through by the instructor" : "";
        return true;
    }
    if (what == "clear") {
        world.terrain.removePotholes("hz_i");
        std::vector<Hazard> keep;
        for (auto& h : hz_) if (!h.fromInstructor) keep.push_back(h);
        hz_ = std::move(keep);
        logText = "instructor hazards cleared";
        return true;
    }
    HazardSpec s;
    s.type = what == "goat" ? "goats" : (what == "cow" || what == "cows") ? "cattle" : what;
    if (s.type != "pedestrian" && s.type != "goats" && s.type != "cattle" && s.type != "pothole" && s.type != "checkpoint") return false;
    if (slot < 0 || slot >= static_cast<int>(world.vehicles.size())) return false;
    const Vehicle& v = *world.vehicles[static_cast<std::size_t>(slot)];
    {
        Json d = Json::object(); d["type"] = s.type; Json p = Json::array(); p.push(0.0); p.push(0.0); d["position"] = p;
        s = HazardSpec::fromJson(d);   // type defaults
    }
    std::vector<std::string> tok;
    for (std::string w; is >> w;) tok.push_back(w);
    if (!tok.empty() && tok[0] == "at") {
        if (tok.size() < 4) return false;
        s.x = std::atof(tok[1].c_str()); s.y = std::atof(tok[2].c_str()); s.headingDeg = std::atof(tok[3].c_str());
    } else {
        double dist = s.type == "checkpoint" ? 100 : 40;
        for (auto& w : tok) {
            if (w == "left") s.side = 1;
            else if (w == "right") s.side = -1;
            else { char* end = nullptr; double d = std::strtod(w.c_str(), &end); if (end != w.c_str()) dist = d; else return false; }
        }
        Vec3 fw = v.frame().c0; fw.z = 0;
        double hdg = std::atan2(fw.y, fw.x);
        Vec3 P = v.position() + fwdOf(hdg) * (v.profile().length * 0.5 + std::max(5.0, dist));
        if (s.type == "pothole") {
            // in the path of the trainee's right-hand (or left-hand) wheels
            double track = v.profile().axles.empty() ? 1.6 : v.profile().axles[0].track;
            P = P + leftOf(hdg) * (s.side * track * 0.5);
        }
        s.x = P.x; s.y = P.y; s.headingDeg = rad2deg(hdg);
    }
    ++instructorCount_;
    s.id = "instructor_" + s.type + "_" + std::to_string(instructorCount_);
    Hazard h; h.spec = s; h.slot = slot; h.fromInstructor = true;
    hz_.push_back(h);
    Hazard& nh = hz_.back();
    if (s.type == "pothole") {
        Pothole ph; ph.id = "hz_i" + std::to_string(instructorCount_); ph.center = {s.x, s.y, 0}; ph.radius = s.radius; ph.depth = s.depth;
        world.terrain.addPothole(ph);
    } else build(nh, world);
    reply["hazard"] = s.toJson();
    char b[200]; std::snprintf(b, sizeof b, "%s placed at (%.1f, %.1f)", typeText(s.type), s.x, s.y);
    logText = b;
    return true;
}

Json HazardSystem::status() const {
    Json arr = Json::array();
    for (auto& h : hz_) {
        Json j = h.spec.toJson();
        j["slot"] = h.slot;
        j["state"] = h.state == Hazard::State::Waiting ? "waiting" : h.state == Hazard::State::Active ? "active" : "done";
        if (h.reaction >= 0) j["reaction_s"] = h.reaction;
        if (h.struck) j["struck"] = true;
        if (h.spec.type == "checkpoint") j["checkpoint"] = h.cp == 0 ? "approach" : h.cp == 1 ? "held" : h.cp == 2 ? "waved_through" : "passed";
        arr.push(j);
    }
    return arr;
}

double HazardSystem::advisorySpeed(const World& world, int slot, bool* urgent) const {
    if (urgent) *urgent = false;
    if (slot < 0 || slot >= static_cast<int>(world.vehicles.size())) return 1e9;
    const Vehicle& v = *world.vehicles[static_cast<std::size_t>(slot)];
    Vec3 vf = v.frame().c0; vf.z = 0; vf = vf.normalized();
    Vec3 vl{-vf.y, vf.x, 0};
    double halfL = v.profile().length * 0.5, halfW = v.profile().width * 0.5;
    const HazardScoring& R = rules(slot);
    double cap = 1e9;
    auto stopBefore = [&](double gap, double decel) { return std::sqrt(2 * decel * std::max(0.0, gap)); };
    for (auto& h : hz_) {
        if (h.slot != slot) continue;
        const HazardSpec& s = h.spec;
        Vec3 P{s.x, s.y, 0};
        double ahead = dot2(P - v.position(), vf) - halfL, lat = dot2(P - v.position(), vl);
        if (crossingType(s.type)) {
            if (h.state != Hazard::State::Active) continue;
            bool inRoad = false;
            for (auto& f : h.figures) {
                double fl = dot2(f.pos - v.position(), vl), fa = dot2(f.pos - v.position(), vf) - halfL;
                double len = dist2d(f.from, f.to);
                bool still = f.s < len && !f.down;   // still to cross (or crossing)
                if (still && fa > -1 && fa < 60 && (std::fabs(fl) < halfW + 2.0 || f.s > 0.5 || h.timer < f.delay + 0.1)) inRoad = true;
            }
            if (inRoad && ahead > -3 && ahead < 80 && std::fabs(lat) < 8) {
                double c = stopBefore(ahead - 6.0, 1.2);   // a careful driver eases off at once and stops well short
                if (c < cap) { cap = c; if (urgent && c < v.telemetry().speed) *urgent = true; }
            }
        } else if (s.type == "pothole") {
            if (ahead > 0 && ahead < 40 && std::fabs(lat) < halfW + 1) cap = std::min(cap, std::max(R.potholeKph * 0.7 / 3.6, stopBefore(ahead - 10, 1.5) + R.potholeKph * 0.7 / 3.6));
        } else if (s.type == "checkpoint") {
            if (std::fabs(lat) > 8 || h.cp >= 3) continue;
            if (h.cp <= 1) {
                if (ahead > -0.5 && ahead < R.checkpointZoneM + 40) {
                    double c = stopBefore(ahead - 1.5, 1.2);
                    if (ahead < 35) c = std::min(c, s.approachKph * 0.75 / 3.6);
                    else c = std::min(c, s.approachKph * 0.75 / 3.6 + stopBefore(ahead - 35, 1.2));
                    if (c < cap) { cap = c; if (urgent && ahead < 15 && c < v.telemetry().speed) *urgent = true; }
                }
            } else if (ahead > -24 && ahead < 30) cap = std::min(cap, s.throughKph * 0.8 / 3.6);
        }
    }
    return cap;
}

std::string HazardSystem::hudLine(const World& world, int slot) const {
    if (slot < 0 || slot >= static_cast<int>(world.vehicles.size())) return {};
    for (auto& h : hz_) {
        if (h.slot != slot || h.spec.type != "checkpoint" || h.state != Hazard::State::Active) continue;
        char b[120];
        if (h.cp == 0) std::snprintf(b, sizeof b, "Checkpoint ahead: slow to %.0f km/h, dip headlights, stop at the line", h.spec.approachKph);
        else if (h.cp == 1) std::snprintf(b, sizeof b, "Checkpoint: wait to be waved through");
        else std::snprintf(b, sizeof b, "Checkpoint: waved through, %.0f km/h max", h.spec.throughKph);
        return b;
    }
    return {};
}

std::uint64_t HazardSystem::stateHash() const {
    std::uint64_t hsh = 1469598103934665603ULL;
    auto mix = [&](double d) { std::uint64_t u; std::memcpy(&u, &d, 8); for (int i = 0; i < 8; ++i) { hsh ^= (u >> (i * 8)) & 0xFF; hsh *= 1099511628211ULL; } };
    for (auto& h : hz_) {
        mix(static_cast<double>(h.state)); mix(h.reaction); mix(h.cp);
        for (auto& f : h.figures) { mix(f.pos.x); mix(f.pos.y); mix(f.down ? 1 : 0); mix(f.lift); }
    }
    return hsh;
}

}  // namespace ids
