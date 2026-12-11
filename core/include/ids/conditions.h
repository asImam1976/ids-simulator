// IDS Engine - scoring of driving for the conditions: headlights in darkness and poor visibility,
// dazzling other road users with main beam, fog lamps in clear weather, wipers in rain, and speed
// for the distance the driver can see and the grip of the road.
//
// Configured by the lesson's "conditions" block (a shared lesson's top-level block applies to every
// driver). Every value is optional; "enabled": false switches the whole block off:
//   "conditions": { "lights":    { "penalty": 5, "grace_s": 10 },
//                   "high_beam": { "penalty": 3, "range_m": 150, "grace_s": 2 },
//                   "fog_lights":{ "penalty": 2, "clear_visibility_m": 1000, "grace_s": 30 },
//                   "wipers":    { "penalty": 2, "min_rain": 0.1, "grace_s": 15 },
//                   "speed":     { "penalty": 5, "tolerance_kph": 10, "min_duration_s": 3, "min_kph": 30,
//                                  "reaction_s": 1.5, "dry_decel": 6.0, "wet_decel": 4.0, "critical": false },
//                   "following": { "wet_factor": 1.5, "fog_factor": 1.5 } }
// The scores are computed from simulation state at the 100 Hz control rate, so replays score the
// same. With noon, dry and clear conditions (older lessons) nothing here can ever be scored.
#pragma once
#include <string>
#include "ids/assessment.h"
#include "ids/environment.h"
#include "ids/traffic.h"

namespace ids {

struct ConditionsRules {
    bool enabled = true;
    double lightsPenalty = 5, lightsGrace = 10;
    double highBeamPenalty = 3, highBeamRange = 150, highBeamGrace = 2;
    double fogLightsPenalty = 2, fogLightsClearVis = 1000, fogLightsGrace = 30;
    double wipersPenalty = 2, wipersMinRain = 0.1, wipersGrace = 15;
    double speedPenalty = 5, speedTolerance = 10, speedMinDuration = 3, speedMinKph = 30;
    double reaction = 1.5, dryDecel = 6.0, wetDecel = 4.0;
    bool speedCritical = false;
    double wetFollowFactor = 1.5, fogFollowFactor = 1.5;
    static ConditionsRules fromJson(const Json& j);
};

// What the reference driver and AI need to drive for the conditions.
struct DriverConditions {
    bool headlights = false, highBeam = false, fogLights = false;
    int wipers = 0;
    double maxKph = 1e9;          // speed for the conditions (dipped beam at night)
};

class ConditionsAssessor {
public:
    void begin(const ConditionsRules& rules, int vehicle);
    void update(const World& world, const TrafficSystem& traffic, const Environment& env, Assessor& assessor);

    // Distance the driver of `v` can see ahead [m] with these lights (visibility, darkness, street lighting).
    static double seeingDistance(const Environment& env, const Terrain& t, const Vehicle& v, const DriverInputs& in);
    // Speed for the conditions [km/h]: stop within the seeing distance on this road surface.
    static double safeSpeedKph(const ConditionsRules& r, const Environment& env, const Terrain& t, const Vehicle& v, const DriverInputs& in);
    // Following-distance multiplier for the conditions (InteractionAssessor).
    static double headwayScale(const ConditionsRules& r, const Environment& env);
    // Another road user close ahead whom main beam would dazzle (oncoming, or followed closely).
    static bool wouldDazzle(const World& world, const TrafficSystem& traffic, int vehicle, double range, std::string* who = nullptr);
    // Lights, wipers and speed a careful driver would use now.
    static DriverConditions recommended(const ConditionsRules& r, const Environment& env, const World& world, int vehicle);

private:
    ConditionsRules r_;
    int vehicle_ = 0;
    double lightsTimer_ = 0, beamTimer_ = 0, beamClear_ = 0, fogTimer_ = 0, wiperTimer_ = 0, speedTimer_ = 0;
    bool lightsScored_ = false, beamScored_ = false, fogScored_ = false, wiperScored_ = false, speedScored_ = false;
    double darkDriveS_ = 0, lightsOffS_ = 0, maxOverKph_ = 0;
    int speedCount_ = 0;
};

}  // namespace ids
