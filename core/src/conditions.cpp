#include "ids/conditions.h"
#include <cmath>
#include <cstdio>
#include "ids/math.h"

namespace ids {

ConditionsRules ConditionsRules::fromJson(const Json& j) {
    ConditionsRules r;
    if (!j.isObject()) return r;
    r.enabled = j.getBool("enabled", true);
    const Json& l = j["lights"]; r.lightsPenalty = l.get("penalty", r.lightsPenalty); r.lightsGrace = l.get("grace_s", r.lightsGrace);
    const Json& h = j["high_beam"]; r.highBeamPenalty = h.get("penalty", r.highBeamPenalty); r.highBeamRange = h.get("range_m", r.highBeamRange); r.highBeamGrace = h.get("grace_s", r.highBeamGrace);
    const Json& f = j["fog_lights"]; r.fogLightsPenalty = f.get("penalty", r.fogLightsPenalty); r.fogLightsClearVis = f.get("clear_visibility_m", r.fogLightsClearVis); r.fogLightsGrace = f.get("grace_s", r.fogLightsGrace);
    const Json& w = j["wipers"]; r.wipersPenalty = w.get("penalty", r.wipersPenalty); r.wipersMinRain = w.get("min_rain", r.wipersMinRain); r.wipersGrace = w.get("grace_s", r.wipersGrace);
    const Json& s = j["speed"];
    r.speedPenalty = s.get("penalty", r.speedPenalty); r.speedTolerance = s.get("tolerance_kph", r.speedTolerance);
    r.speedMinDuration = s.get("min_duration_s", r.speedMinDuration); r.speedMinKph = s.get("min_kph", r.speedMinKph);
    r.reaction = s.get("reaction_s", r.reaction); r.dryDecel = s.get("dry_decel", r.dryDecel); r.wetDecel = s.get("wet_decel", r.wetDecel);
    r.speedCritical = s.getBool("critical", r.speedCritical);
    const Json& fo = j["following"]; r.wetFollowFactor = fo.get("wet_factor", r.wetFollowFactor); r.fogFollowFactor = fo.get("fog_factor", r.fogFollowFactor);
    const Json& b = j["blackout"];
    if (b.isObject()) {
        r.blackoutRequired = b.getBool("required", true);
        r.blackoutPenalty = b.get("penalty", r.blackoutPenalty); r.blackoutGrace = b.get("grace_s", r.blackoutGrace);
        r.blackoutCritical = b.getBool("critical", r.blackoutCritical);
        r.markersPenalty = b.get("markers_penalty", r.markersPenalty); r.markersGrace = b.get("markers_grace_s", r.markersGrace);
        r.nvgRequired = b.getBool("nvg_required", r.nvgRequired);
        r.nvgPenalty = b.get("nvg_penalty", r.nvgPenalty); r.nvgGrace = b.get("nvg_grace_s", r.nvgGrace);
        r.driveLampM = clamp(b.get("drive_lamp_m", r.driveLampM), 1.0, 200.0);
        r.nvgStarlightM = clamp(b.get("nvg_starlight_m", r.nvgStarlightM), 5.0, 2000.0);
        r.nvgMoonlightM = clamp(b.get("nvg_moonlight_m", r.nvgMoonlightM), r.nvgStarlightM, 3000.0);
    }
    return r;
}

void ConditionsAssessor::begin(const ConditionsRules& rules, int vehicle) {
    *this = ConditionsAssessor{};
    r_ = rules; vehicle_ = vehicle;
}

double ConditionsAssessor::nightVisionRange(const ConditionsRules& r, const Environment& env) {
    if (env.daylight() >= 0.4) return 0;
    // An image intensifier needs some natural light: starlight gives the moonless reach, a full moon
    // the moonlit reach, and rain cloud (darker than starlight) less.
    double nl = env.nightLight();
    double k = clamp((nl - 0.1) / 0.9, 0.0, 1.0);
    double range = r.nvgStarlightM + (r.nvgMoonlightM - r.nvgStarlightM) * k;
    if (nl < 0.1) range *= std::max(0.3, nl / 0.1);
    return range;
}

double ConditionsAssessor::seeingDistance(const Environment& env, const Terrain& t, const Vehicle& v, const DriverInputs& in, const ConditionsRules* rules) {
    static const ConditionsRules kDefaults;
    const ConditionsRules& r = rules ? *rules : kDefaults;
    double vis = env.visibilityM();
    double day = env.daylight();
    if (day >= 0.4) return vis;
    Vec3 p = v.position();
    double night;
    bool white = in.headlights && !in.blackout;
    if (env.streetLightsOn() && t.lit(p.x, p.y)) night = 120;
    else if (white) night = in.highBeam ? 150 : 60;      // main beam / dipped beam reach
    else if (in.blackout) night = r.driveLampM;          // hooded blackout drive lamp
    else night = 12 + 30 * env.nightLight();             // side lamps, moon and whatever light is around
    if (in.nightVision) night = std::max(night, nightVisionRange(r, env));
    double k = day / 0.4;
    double natural = night + (2000.0 - night) * k * k;   // twilight: daylight fades out
    return std::min(vis, natural);
}

double ConditionsAssessor::safeSpeedKph(const ConditionsRules& r, const Environment& env, const Terrain& t, const Vehicle& v, const DriverInputs& in) {
    double d = seeingDistance(env, t, v, in, &r);
    if (d >= 5000) return 1e9;
    Vec3 p = v.position();
    double w = clamp(std::max(t.wetness(), t.isWet(p.x, p.y) ? 1.0 : 0.0) * 1.25, 0.0, 1.0);
    double decel = lerp(r.dryDecel, r.wetDecel, w);
    return Environment::stoppingSpeedKph(d, decel, r.reaction);
}

double ConditionsAssessor::headwayScale(const ConditionsRules& r, const Environment& env) {
    double k = 1.0;
    if (env.wetness >= 0.3 || env.rain >= 0.1) k = std::max(k, r.wetFollowFactor);
    if (env.visibilityM() < 300) k = std::max(k, r.fogFollowFactor);
    return k;
}

bool ConditionsAssessor::wouldDazzle(const World& world, const TrafficSystem& traffic, int vi, double range, std::string* who) {
    const Vehicle& v = *world.vehicles[static_cast<std::size_t>(vi)];
    Vec3 p = v.position();
    double yaw = std::atan2(v.frame().c0.y, v.frame().c0.x);
    double cs = std::cos(yaw), sn = std::sin(yaw);
    bool hit = false;
    auto consider = [&](const Vec3& c, double oyaw, const std::string& name) {
        if (hit) return;
        double dx = c.x - p.x, dy = c.y - p.y;
        double x = dx * cs + dy * sn, y = -dx * sn + dy * cs;
        if (x <= 2 || x > range || std::fabs(y) > 6.0 + 0.15 * x) return;
        double rel = std::fabs(wrapAngle(oyaw - yaw));
        bool oncoming = rel > deg2rad(135);
        bool followed = rel < deg2rad(45) && x < 60;      // main beam into the mirrors of the vehicle ahead
        if (oncoming || followed) { hit = true; if (who) *who = (oncoming ? "oncoming " : "the ") + name + (oncoming ? "" : " ahead"); }
    };
    for (auto& c : traffic.vehicles()) if (c.active) consider(c.pos, c.yaw, "traffic vehicle " + std::to_string(c.id));
    for (std::size_t k = 0; k < world.vehicles.size(); ++k) {
        if (static_cast<int>(k) == vi) continue;
        const Vehicle& o = *world.vehicles[k];
        consider(o.position(), std::atan2(o.frame().c0.y, o.frame().c0.x), "trainee vehicle " + std::to_string(k + 1));
    }
    for (auto& ped : traffic.pedestrians())
        if (ped.active && ped.state == Pedestrian::State::Cross) {
            double dx = ped.pos.x - p.x, dy = ped.pos.y - p.y;
            double x = dx * cs + dy * sn, y = -dx * sn + dy * cs;
            if (x > 2 && x < 50 && std::fabs(y) < 6) { if (who && !hit) *who = "a pedestrian crossing"; hit = true; }
        }
    return hit;
}

DriverConditions ConditionsAssessor::recommended(const ConditionsRules& r, const Environment& env, const World& world, int vehicle) {
    DriverConditions d;
    double vis = env.visibilityM();
    d.headlights = env.headlightsRequired() || env.daylight() < 0.6 || vis < 1000;
    d.fogLights = vis < 200;
    d.wipers = env.rain <= 0.02 ? 0 : env.rain < 0.25 ? 1 : env.rain < 0.6 ? 2 : 3;
    if (r.blackoutRequired && env.daylight() < 0.6) {   // tactical drive: blackout lights and night vision
        d.blackout = true; d.headlights = false; d.fogLights = false;
        d.nightVision = env.daylight() < 0.4;
    }
    if (vehicle >= 0 && vehicle < static_cast<int>(world.vehicles.size())) {
        const Vehicle& v = *world.vehicles[static_cast<std::size_t>(vehicle)];
        DriverInputs in; in.headlights = d.headlights; in.blackout = d.blackout; in.nightVision = d.nightVision;
        double s = safeSpeedKph(r, env, world.terrain, v, in);
        if (s < 1e8) d.maxKph = std::max(10.0, s * 0.92);
    }
    return d;
}

void ConditionsAssessor::update(const World& world, const TrafficSystem& traffic, const Environment& env, Assessor& a) {
    if (!r_.enabled || a.finished() || vehicle_ >= static_cast<int>(world.vehicles.size())) return;
    const Vehicle& v = *world.vehicles[static_cast<std::size_t>(vehicle_)];
    const DriverInputs& in = v.lastInputs();
    const double dt = World::kControlDt, t = world.time();
    double kph = std::max(0.0, v.telemetry().forwardSpeed) * 3.6;
    bool moving = kph > 3.0;
    char b[200];

    // 0. blackout drive (light discipline): from dusk no white light, the blackout markers on and,
    //    if the lesson says so, night vision in use. These replace the ordinary rules 1 to 3.
    bool tactical = r_.blackoutRequired && env.daylight() < 0.6;
    if (tactical) {
        bool white = in.headlights || in.fogLights;     // the vehicle forces these off while blackout is selected
        if (moving) { blackoutS_ += dt; if (white) whiteLightS_ += dt; if (in.nightVision) nvgS_ += dt; }
        if (moving && white) {
            whiteTimer_ += dt;
            if (!whiteScored_ && whiteTimer_ >= r_.blackoutGrace) {
                whiteScored_ = true;
                a.addEvent(t, "light_discipline", in.highBeam ? "main beam showing during a blackout drive (select blackout lights)"
                                                              : "white lights showing during a blackout drive (select blackout lights)",
                           r_.blackoutPenalty, r_.blackoutCritical);
            }
        } else if (!white) { whiteTimer_ = 0; whiteScored_ = false; }
        if (moving && !white && !in.blackout) {
            markerTimer_ += dt;
            if (!markerScored_ && markerTimer_ >= r_.markersGrace) {
                markerScored_ = true;
                a.addEvent(t, "blackout_markers", "driving with every light off: select blackout lights so the vehicle behind can see your markers", r_.markersPenalty, false);
            }
        } else if (white || in.blackout) { markerTimer_ = 0; markerScored_ = false; }
        if (r_.nvgRequired && moving && env.daylight() < 0.4 && !in.nightVision) {
            nvgTimer_ += dt;
            if (!nvgScored_ && nvgTimer_ >= r_.nvgGrace) {
                nvgScored_ = true;
                a.addEvent(t, "night_vision", "driving blacked out without night vision", r_.nvgPenalty, false);
            }
        } else if (in.nightVision || env.daylight() >= 0.4) { nvgTimer_ = 0; nvgScored_ = false; }
    }

    // 1. headlights from sunset to sunrise and whenever visibility is poor
    bool need = env.headlightsRequired() && !tactical;
    if (need && moving) darkDriveS_ += dt;
    if (need && moving && !in.headlights) {
        lightsOffS_ += dt; lightsTimer_ += dt;
        if (!lightsScored_ && lightsTimer_ >= r_.lightsGrace) {
            lightsScored_ = true;
            std::snprintf(b, sizeof b, "driving without headlights %s", env.sunElevationDeg() < 0 ? "after dark" : "in poor visibility");
            a.addEvent(t, "headlights", b, r_.lightsPenalty, false);
        }
    } else if (in.headlights || !need) { lightsTimer_ = 0; lightsScored_ = false; }

    // 2. main beam that dazzles oncoming drivers, the vehicle ahead or a crossing pedestrian
    std::string who;
    if (!tactical && in.headlights && in.highBeam && moving && env.daylight() < 0.4 && wouldDazzle(world, traffic, vehicle_, r_.highBeamRange, &who)) {
        beamTimer_ += dt; beamClear_ = 0;
        if (!beamScored_ && beamTimer_ >= r_.highBeamGrace) {
            beamScored_ = true;
            std::snprintf(b, sizeof b, "main beam left on, dazzling %s (dip the headlights)", who.c_str());
            a.addEvent(t, "high_beam", b, r_.highBeamPenalty, false);
        }
    } else { beamClear_ += dt; if (beamClear_ > 5.0) { beamTimer_ = 0; beamScored_ = false; } }

    // 3. fog lamps in good visibility (they dazzle and hide brake lights)
    if (!tactical && in.fogLights && moving && env.visibilityM() > r_.fogLightsClearVis) {
        fogTimer_ += dt;
        if (!fogScored_ && fogTimer_ >= r_.fogLightsGrace) {
            fogScored_ = true;
            a.addEvent(t, "fog_lights", "fog lamps left on in good visibility", r_.fogLightsPenalty, false);
        }
    } else if (!in.fogLights) { fogTimer_ = 0; fogScored_ = false; }

    // 4. wipers in rain
    if (env.rain >= r_.wipersMinRain && moving && in.wipers == 0) {
        wiperTimer_ += dt;
        if (!wiperScored_ && wiperTimer_ >= r_.wipersGrace) {
            wiperScored_ = true;
            a.addEvent(t, "wipers", "driving in rain without the wipers on", r_.wipersPenalty, false);
        }
    } else if (in.wipers > 0 || env.rain < r_.wipersMinRain) { wiperTimer_ = 0; wiperScored_ = false; }

    // 5. speed for the conditions: able to stop within the distance seen, on this surface
    double safe = safeSpeedKph(r_, env, world.terrain, v, in);
    if (safe < 1e8 && kph >= r_.speedMinKph && kph > safe + r_.speedTolerance) {
        speedTimer_ += dt;
        maxOverKph_ = std::max(maxOverKph_, kph - safe);
        if (!speedScored_ && speedTimer_ >= r_.speedMinDuration) {
            speedScored_ = true; ++speedCount_;
            double seen = seeingDistance(env, world.terrain, v, in, &r_);
            std::snprintf(b, sizeof b, "too fast for the conditions: %.0f km/h where you can see %.0f m (about %.0f km/h lets you stop in time)", kph, seen, safe);
            a.addEvent(t, "speed_for_conditions", b, r_.speedPenalty, r_.speedCritical);
        }
    } else if (safe >= 1e8 || kph <= safe) { speedTimer_ = 0; speedScored_ = false; }

    if (!env.isDefault()) {
        a.setMetric("conditions", env.summary());
        if (darkDriveS_ > 0) a.setMetric("dark_driving_s", std::round(darkDriveS_ * 10) / 10);
        if (lightsOffS_ > 0) a.setMetric("lights_off_in_dark_s", std::round(lightsOffS_ * 10) / 10);
        if (maxOverKph_ > 0) a.setMetric("max_over_conditions_kph", std::round(maxOverKph_ * 10) / 10);
        if (blackoutS_ > 0) {
            a.setMetric("blackout_drive_s", std::round(blackoutS_ * 10) / 10);
            a.setMetric("white_light_in_blackout_s", std::round(whiteLightS_ * 10) / 10);
            a.setMetric("night_vision_s", std::round(nvgS_ * 10) / 10);
        }
    }
}

}  // namespace ids
