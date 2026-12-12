// IDS Engine - automatic reference driver.
//
// A closed-loop driver model that operates the vehicle through the same DriverInputs as a trainee
// (steering wheel angle, pedals, clutch, gear lever, handbrake, indicators). It is used for
// automated acceptance tests (identical inputs -> identical scores), for demonstrating lessons,
// for vehicle-fidelity checks, and as a basis for AI traffic.
#pragma once
#include <string>
#include <algorithm>
#include <vector>
#include "ids/input.h"
#include "ids/vehicle.h"

namespace ids {

struct AutoDriverPlan {
    std::vector<Vec3> path;          // world XY points to follow (in order)
    double cruiseKph = 30;
    bool stopAtEnd = true;
    bool hasStopPoint = false;       // intermediate stop (e.g. stop line) - front bumper target
    Vec3 stopPoint;
    double stopHoldSeconds = 2.0;
    bool reverse = false;            // drive the path in reverse gear
    bool doProcedure = true;         // seatbelt / mirror / signal before moving off
    double brakeDecel = 1.8;         // planned deceleration for stops [m/s^2]
    bool hazardWhenStopped = false;
    double cornerLatAccel = 0;       // >0: slow for bends so lateral accel stays below this [m/s^2] (route lessons)
    // articulated vehicles (docs/ARTICULATED.md)
    std::vector<std::string> commands;   // session commands issued when the leg starts (e.g. "trailer legs up")
    bool untilCoupled = false;       // reverse under a trailer: stop as soon as the jaws lock
    bool tugTest = false;            // tug test: pull gently against the trailer brake, then park
    double pauseSeconds = 0;         // wait (parked) before starting the leg
    int maxGear = 0;                 // >0: manual gearbox stays at or below this gear (steep off-road slopes)
    // Optional per-point limits from "path" entries [x, y, kph, max_gear] (0 = no limit), applied
    // while the point is the next target: slow, low-gear sections such as steep off-road slopes.
    std::vector<double> pointKph;
    // Convoy legs (docs/CONVOY.md): start from the nearest point of the path (the vehicle starts
    // part-way along it) and set the handbrake when held stationary for this long (0 = never).
    bool joinNearest = false;
    double holdHandbrakeS = 0;
    std::vector<int> pointMaxGear;
    // Four-wheel drive (docs/FOURWD.md): selector position for this leg ("2H", "4H", "4L", or
    // "H4"/"H4L"/"L4L"), engaged while stopped before moving off. Empty: the driver picks 4H on
    // reaching sand or mud and stops for 4L if it bogs down (part-time 4x4s).
    std::string transfer;

    // Legs from a lesson's "autodriver" array (path points, cruise_kph, stop_point, reverse, ...).
    static std::vector<AutoDriverPlan> fromLessonJson(const Json& legs);
};

class AutoDriver {
public:
    void setPlan(const AutoDriverPlan& p) { plan_ = p; phase_ = Phase::Start; timer_ = 0; stopDone_ = false; target_ = 0; pendingGear_ = 0; trafficHold_ = false; pending_ = p.commands; pause_ = p.pauseSeconds; joined_ = false; holdT_ = 0; stuckT_ = 0; sealedT_ = 0; }
    // Session commands the driver wants issued now (trailer controls at the start of a leg).
    std::vector<std::string> takeCommands() { auto c = std::move(pending_); pending_.clear(); return c; }
    DriverInputs update(const Vehicle& v, double dt);
    bool done() const { return phase_ == Phase::Done; }
    int maxGearNow() const {
        int g = plan_.maxGear;
        if (target_ < plan_.pointMaxGear.size() && plan_.pointMaxGear[target_] > 0) g = g > 0 ? std::min(g, plan_.pointMaxGear[target_]) : plan_.pointMaxGear[target_];
        return g;
    }
    // Traffic-aware speed cap [m/s] for the next update (AI traffic, pedestrians, give way).
    // The driver stops and holds when the cap drops to zero and moves off again when it lifts.
    void setSpeedCap(double mps, bool urgent = false) { capMps_ = mps; capUrgent_ = urgent; capUsed_ = true; }
    // Lights, wipers and the speed for the conditions (night, rain, fog) for the next updates; on a
    // blackout drive also the blackout lights and the night-vision device.
    void setConditions(bool headlights, bool fogLights, int wipers, double maxKph, bool blackout = false, bool nightVision = false) {
        condLights_ = headlights; condFog_ = fogLights; condWipers_ = wipers; condMaxKph_ = maxKph; condBlackout_ = blackout; condNvg_ = nightVision;
    }
    const AutoDriverPlan& plan() const { return plan_; }
    std::size_t targetIndex() const { return target_; }

private:
    enum class Phase { Start, Crank, Prepare, Launch, Drive, Stopping, Hold, Parking, Done, Tug };
    double pursuitSteer(const Vehicle& v, double& distToEnd);
    double trailerReverseSteer(const Vehicle& v, double& distToEnd);
    Vec3 lookahead(const Vec3& ref, double Ld, double& distToEnd);
    std::vector<std::string> pending_;
    double pause_ = 0;
    bool joined_ = false;
    double holdT_ = 0;
    AutoDriverPlan plan_;
    Phase phase_ = Phase::Start;
    DriverInputs out_;
    double timer_ = 0, shiftTimer_ = 0, integ_ = 0, sinceShift_ = 10;
    std::size_t target_ = 0;
    bool stopDone_ = false;
    int pendingGear_ = 0;
    double capMps_ = 1e9, capRamp_ = 1e9;
    bool capUrgent_ = false, capUsed_ = false;
    bool trafficHold_ = false;
    bool condLights_ = false, condFog_ = false, condBlackout_ = false, condNvg_ = false;
    int condWipers_ = 0;
    double condMaxKph_ = 1e9;
    // four-wheel drive
    int xferWant_ = -1;            // selector position the driver wants (-1: leave the vehicle's)
    bool xferAuto_ = false;        // chosen by the driver for the ground (not by the plan)
    double stuckT_ = 0, sealedT_ = 0;
    void fourWheelDrive(const Vehicle& v, double dt, double speed);
};

}  // namespace ids
