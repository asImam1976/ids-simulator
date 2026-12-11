// IDS Engine - scoring of a trainee's interaction with other road users (AI traffic, pedestrians
// and other trainees in a shared session): following distance, giving way at junctions, giving way
// to pedestrians, and near misses. Collisions are scored by the lesson's "collision" rule (World
// reports contacts with traffic vehicles and pedestrians as collision events).
//
// Configured by the "interaction" block of a shared lesson (or of a lesson with traffic):
//   "interaction": { "following": { "min_headway_s": 2.0, "heavy_headway_s": 3.0, "min_speed_kph": 25,
//                                   "min_duration_s": 3, "penalty": 3 },
//                    "give_way":  { "penalty": 10, "critical": false },
//                    "pedestrians": { "clearance_m": 1.5, "min_speed_kph": 8, "penalty": 10, "critical": false } }
#pragma once
#include <string>
#include <vector>
#include "ids/assessment.h"
#include "ids/traffic.h"

namespace ids {

struct InteractionRules {
    bool enabled = true;
    double minHeadway = 2.0, heavyHeadway = 3.0, heavyMassKg = 3500, followMinKph = 25, followMinDuration = 3.0, followPenalty = 3;
    double giveWayPenalty = 10; bool giveWayCritical = false;
    double pedClearance = 1.5, pedMinKph = 8, pedPenalty = 10; bool pedCritical = false;
    static InteractionRules fromJson(const Json& j);
};

class InteractionAssessor {
public:
    void begin(const InteractionRules& rules, int vehicle);
    // Following distance in force: the dry two-second gap times this (longer on wet roads and in fog).
    void setHeadwayScale(double k) { headwayScale_ = k; }
    // After World::tick: score the trainee vehicle `vehicle` against traffic and other trainees.
    void update(const World& world, const TrafficSystem& traffic, const std::vector<TrafficNotice>& notices, Assessor& assessor);

    // Lead vehicle ahead of `vehicle` in its lane: gap (bumper to bumper, m) and its speed, or false.
    static bool leader(const World& world, const TrafficSystem& traffic, int vehicle, double& gap, double& leaderSpeed, std::string& who);

private:
    InteractionRules r_;
    int vehicle_ = 0;
    double headwayScale_ = 1.0;
    double belowTimer_ = 0, clearTimer_ = 0;
    bool followActive_ = false;
    double minHeadway_ = 1e9, timeBelow_ = 0;
    int giveWayCount_ = 0, pedCount_ = 0, followCount_ = 0;
    std::vector<int> pedScored_;     // pedestrian ids already scored this session
};

}  // namespace ids
