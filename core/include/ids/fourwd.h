// IDS Engine - four-wheel-drive use scoring (docs/FOURWD.md).
//
// Watches how a trainee uses the transfer case and the rear differential lock of a 4x4 with a
// selector (TransferSpec in vehicle.h). From the lesson's "four_wd" block (all optional):
//   "four_wd": { "enabled": true,
//                "start": "4H",                                  // selector position at the start
//                "wind_up":   { "penalty": 3, "grace_s": 20 },   // part-time 4H/4L or a locked centre on a dry sealed road
//                "diff_lock": { "penalty": 3, "grace_s": 5 },    // rear diff lock left in on a sealed road
//                "refused":   { "penalty": 2 },                  // lever forced while moving / clutch up
//                "soft_ground_2wd": { "penalty": 0, "grace_s": 10 } }  // optional: in 2H/H4 on sand or mud
// Penalties and grace times are PLACEHOLDER training values, not taken from a published standard.
// The underlying advice is the makers' (Toyota owner's manuals: no 4H on dry hard roads, stop and
// press the clutch for 4L, the rear lock only for getting through, not on hard surfaces).
#pragma once
#include <string>
#include <vector>
#include "ids/json.h"
#include "ids/world.h"

namespace ids {

class Assessor;

struct FourWdRules {
    bool enabled = true;
    std::string start;                       // "" = the vehicle's own start mode
    double windUpPenalty = 3, windUpGrace = 20;
    double diffLockPenalty = 3, diffLockGrace = 5;
    double refusedPenalty = 2;
    double soft2wdPenalty = 0, soft2wdGrace = 10;
    static FourWdRules fromJson(const Json& j);
};

class FourWdMonitor {
public:
    void begin(const FourWdRules& r, int vehicle);
    void update(const World& world, const std::vector<SimEvent>& events, Assessor& a);
    // seconds driven in each mode (0 2H/H4, 1 4H/H4L, 2 4L/L4L) and with the rear lock in
    const double* modeSeconds() const { return modeS_; }
    double diffLockSeconds() const { return lockS_; }
    int faults() const { return faults_; }

private:
    FourWdRules r_;
    int vehicle_ = 0, faults_ = 0;
    double windT_ = 0, lockT_ = 0, softT_ = 0;
    bool windScored_ = false, lockScored_ = false, softScored_ = false;
    double modeS_[3] = {0, 0, 0}, lockS_ = 0;
};

}  // namespace ids
