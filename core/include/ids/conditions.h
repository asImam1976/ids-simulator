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
//                   "following": { "wet_factor": 1.5, "fog_factor": 1.5 },
//                   "blackout":  { "required": true, "penalty": 10, "grace_s": 3, "critical": false,
//                                  "markers_penalty": 3, "markers_grace_s": 10,
//                                  "nvg_required": false, "nvg_penalty": 3, "nvg_grace_s": 20,
//                                  "drive_lamp_m": 20, "nvg_starlight_m": 150, "nvg_moonlight_m": 300 } }
// With "blackout": {"required": true} the lesson is a tactical drive under light discipline: from dusk
// the ordinary headlight, main-beam and fog-lamp rules are replaced by "no white light" (blackout
// lights only), "blackout markers on" and optionally "night vision in use". The drive-lamp and
// night-vision reaches are what the speed-for-the-conditions rule assumes the driver can see.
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
    // blackout driving (light discipline) and night-vision devices
    bool blackoutRequired = false, blackoutCritical = false;
    double blackoutPenalty = 10, blackoutGrace = 3;
    double markersPenalty = 3, markersGrace = 10;
    bool nvgRequired = false;
    double nvgPenalty = 3, nvgGrace = 20;
    double driveLampM = 20;                       // reach of the hooded blackout drive lamp [m] (PROVISIONAL)
    double nvgStarlightM = 150, nvgMoonlightM = 300;   // generic image-intensifier reach, moonless / full moon (PROVISIONAL)
    static ConditionsRules fromJson(const Json& j);
};

// What the reference driver and AI need to drive for the conditions.
struct DriverConditions {
    bool headlights = false, highBeam = false, fogLights = false;
    bool blackout = false, nightVision = false;   // tactical drive under light discipline
    int wipers = 0;
    double maxKph = 1e9;          // speed for the conditions (dipped beam at night)
};

class ConditionsAssessor {
public:
    void begin(const ConditionsRules& rules, int vehicle);
    void update(const World& world, const TrafficSystem& traffic, const Environment& env, Assessor& assessor);

    // Distance the driver of `v` can see ahead [m] with these lights (visibility, darkness, street lighting).
    // `rules` gives the blackout drive lamp and night-vision reach (defaults when null).
    static double seeingDistance(const Environment& env, const Terrain& t, const Vehicle& v, const DriverInputs& in, const ConditionsRules* rules = nullptr);
    // Distance a night-vision device shows at this light level [m] (0 in daylight, when it is not needed).
    static double nightVisionRange(const ConditionsRules& r, const Environment& env);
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
    double whiteTimer_ = 0, markerTimer_ = 0, nvgTimer_ = 0;
    bool whiteScored_ = false, markerScored_ = false, nvgScored_ = false;
    double blackoutS_ = 0, whiteLightS_ = 0, nvgS_ = 0;
    int speedCount_ = 0;
};

}  // namespace ids
