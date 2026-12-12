// IDS Engine - recovery training: towing a broken-down vehicle and winch self-recovery.
//
// A lesson's "recovery" block (docs/RECOVERY.md) adds any of:
//   - a casualty: a broken-down vehicle (engine failure by default) that the trainee tows with a
//     rope or a rigid bar. A simulated steersman sits in it: steers after the towing vehicle and
//     brakes with it after a reaction delay, as the second crew member would.
//   - a winch on the trainee's vehicle (the vehicle profile's "winch" block, or the lesson's) and
//     anchor points (trees, ground anchors) on the map. The trainee pays out the cable, attaches it
//     to an anchor (directly or back through a snatch block for twice the pull) and winches in.
//
// The tow line and winch cable are springs between the vehicles' chassis nodes (tension only for
// rope and cable, both ways for a bar), evaluated at the 2 kHz physics rate. Line speed, pull and
// breaking loads are PROVISIONAL training figures until the Army's recovery equipment data is
// confirmed. Recovery events reach the assessment as SimEvents ("tow_snatch", "winch_stall", ...)
// and the "towing" and "winching" rules (assessment.cpp) score them.
//
// One trainee per lesson (driver slot 0). Not simulated under the BeamNG.tech bridge.
#pragma once
#include <deque>
#include <memory>
#include <string>
#include <vector>
#include "ids/json.h"
#include "ids/math.h"
#include "ids/vehicle.h"

namespace ids {

class World;

struct WinchSpec {
    bool fitted = false;
    double ratedKg = 4300;          // rated line pull on the first layer [kg]
    double cableM = 28;             // cable on the drum [m]
    double lineSpeedNoLoad = 0.15;  // [m/s]
    double lineSpeedFull = 0.02;    // at rated pull [m/s]
    double x = 1e9, height = 0.6;   // fairlead, body frame [m] (x 1e9 = front of the vehicle)
    double reserveM = 1.5;          // cable that must stay on the drum (about five wraps) [m]
    double breakFactor = 2.0;       // cable breaks at this multiple of the rated pull
    double cableEA = 4.0e6;         // axial stiffness of the wire rope [N]
    std::string status = "PROVISIONAL";
    static WinchSpec fromJson(const Json& j, const WinchSpec& defaults);
};

struct RecoveryAnchor {
    std::string id, kind = "tree";  // "tree" or "ground_anchor" (picket / buried log)
    double x = 0, y = 0, height = 0.6;   // strop height above ground [m]
    double ratedKg = 0;             // pull that uproots it (0 = will not fail)
};

struct TowLineSpec {
    std::string type = "rope";      // "rope" (tension only) or "bar" (rigid, both ways)
    double lengthM = 4.5;
    double breakingKg = 6000;       // minimum breaking load of the rope / bar
    double snatchFraction = 0.5;    // a take-up above this share of the breaking load is a snatch
    double stretchAtBreak = 0.12;   // rope elongation at the breaking load (sets its stiffness)
};

// What is drawn: rope, bar or cable between two points (cable may run through a snatch block).
struct RecoveryLine {
    int kind = 0;                   // 0 rope, 1 bar, 2 winch cable
    Vec3 a, b;                      // vehicle end, far end (anchor or casualty)
    bool doubled = false;           // cable doubled back through a snatch block at b
    double tensionFrac = 0;         // tension / rated (0 = slack)
};

class Recovery {
public:
    void clear();
    bool enabled() const { return enabled_; }
    // Builds the recovery setup of a lesson ("recovery" block) for World vehicle `trainee`.
    // Returns false with an error (bad casualty vehicle path).
    bool setup(const Json& block, World& world, const std::string& dataDir, int trainee = 0, std::string* error = nullptr);

    // Control rate (100 Hz), after the trainee's controlUpdate: winch drum, steersman, monitors.
    void control(World& world, double dt);
    // Physics rate, before the vehicles step: line forces on the trainee and casualty.
    void applyForces(World& world, double dt);
    // Physics rate, after the trainee vehicles: the casualty's own physics step.
    void stepCasualty(World& world, double dt);

    // "winch attach [ANCHOR] [block] | in | out | stop | detach" and "tow attach | detach".
    bool command(const std::string& cmd, const std::string& args, World& world, std::string* error);
    Json status(const World& world) const;

    Vehicle* casualty() { return casualty_.get(); }
    const Vehicle* casualty() const { return casualty_.get(); }
    const std::vector<RecoveryAnchor>& anchors() const { return anchors_; }
    const WinchSpec& winch() const { return winch_; }
    std::vector<RecoveryLine> lines(const World& world) const;

    bool towAttached() const { return towOn_; }
    bool winchAttached() const { return winchOn_; }
    const std::string& winchMode() const { return winchMode_; }   // "hold", "in", "out"
    double winchTension() const { return winchT_; }               // cable tension [N]
    double towTension() const { return towT_; }                   // [N], negative = bar in compression
    std::uint64_t stateHash() const;

private:
    Vec3 nodesPos(const Vehicle& v, const std::vector<int>& n) const;
    Vec3 nodesVel(const Vehicle& v, const std::vector<int>& n) const;
    Vec3 anchorPoint(const World& w, const RecoveryAnchor& a) const;
    double fairleadX(const Vehicle& v) const;
    void event(World& w, const std::string& type, const std::string& detail, double value);

    bool enabled_ = false;
    int trainee_ = 0;
    // winch
    WinchSpec winch_;
    std::vector<RecoveryAnchor> anchors_;
    std::vector<int> fairleadNodes_;
    bool winchOn_ = false, doubled_ = false;
    int anchor_ = -1;
    double cableOut_ = 0;           // cable paid out [m]
    std::string winchMode_ = "hold";
    double winchT_ = 0;
    double maxAngleDeg_ = 15;
    bool stallFlag_ = false, angleFlag_ = false, overrunFlag_ = false, engineFlag_ = false, drumFlag_ = false;
    // towing
    std::unique_ptr<Vehicle> casualty_;
    std::string casualtyPath_;
    TowLineSpec tow_;
    std::vector<int> towNodesA_, towNodesB_;   // trainee rear eye, casualty front eye
    bool towOn_ = false;
    double towT_ = 0;
    double barRest_ = 0;                       // bar length as pinned (within 0.5 m of the nominal)
    bool snatchFlag_ = false, bumpFlag_ = false;
    std::deque<double> brakeDelay_;            // towing vehicle's brake, for the steersman's reaction
    double steersmanReaction_ = 0.6;
};

}  // namespace ids
