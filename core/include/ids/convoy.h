// IDS Engine - convoy driving (docs/CONVOY.md).
//
// A shared lesson with a "convoy" block lines its trainee vehicles and AI vehicles up, one behind
// the other, on one route. An AI lead vehicle sets the pace at the convoy speed, stops at halts
// and at the end of the route (the debus point), and slows or waits when the convoy behind it
// breaks up, as a convoy commander would. AI followers keep the set spacing to the vehicle ahead.
// Every trainee is scored on keeping the spacing band (not closing up, not dropping back or losing
// contact), on not exceeding the convoy's maximum speed, and on keeping their place in the order.
//
//   "convoy": {
//     "route_lesson": "convoy_kaduna_driver",     // route = first "autodriver" leg of this lesson
//     "speed_kph": 30, "max_kph": 40,             // convoy speed (lead) and catch-up limit (scored)
//     "start_gap_m": 12, "start_delay_s": 25,     // marshalling spacing; lead moves off after this
//     "spacing": { "min_m": 25, "max_m": 70, "lost_m": 150, "halt_min_m": 8 },
//     "members": [ {"ai": "car", "label": "Lead (AI)"}, {"slot": 0}, {"ai": "truck"}, {"slot": 1} ],
//     "halts": [ {"at_m": 650, "hold_s": 30} ],
//     "scoring": { "close_penalty": 3, "far_penalty": 2, "lost_penalty": 10, "lost_critical": false,
//                  "speed_penalty": 3, "order_penalty": 10, "close_s": 3, "far_s": 8, "lost_s": 5, "speed_s": 3,
//                  "halt_handbrake_s": 0 }
//   }
//
// Members are listed front to back. AI members are kinematic vehicles handed to TrafficSystem
// (rendered, sent to joined stations and treated as obstacles like AI traffic); trainee members
// are the shared lesson's driver slots. All state advances at the 100 Hz control step from
// simulation state only, so convoy sessions replay exactly.
#pragma once
#include <string>
#include <vector>
#include "ids/assessment.h"
#include "ids/json.h"
#include "ids/traffic.h"
#include "ids/world.h"

namespace ids {

struct ConvoyMember {
    bool ai = false;
    int slot = -1;                   // trainee slot (World vehicle index) when !ai
    int kind = 3;                    // AI vehicle kind (TrafficVehicle kinds: 0 car, 1 minibus, 3 truck)
    std::string label;
};

struct ConvoyHalt { double atM = 0; double holdS = 30; };

struct ConvoyConfig {
    bool enabled = false;
    std::vector<Vec3> route;
    double speedKph = 30, maxKph = 40;
    double startGap = 12, startDelay = 25;
    double minGap = 25, maxGap = 70, lostGap = 150, haltMinGap = 8;
    double cornerLatAccel = 1.5;
    std::vector<ConvoyMember> members;
    std::vector<ConvoyHalt> halts;
    double closePenalty = 3, farPenalty = 2, lostPenalty = 10, speedPenalty = 3, orderPenalty = 10;
    bool lostCritical = false;
    double closeS = 3, farS = 8, lostS = 5, speedS = 3;

    // Parses the block; `routeFromLesson` gives the path of a lesson id's first autodriver leg.
    static ConvoyConfig fromJson(const Json& j, const std::vector<Vec3>& routeFromLesson);
    int memberOfSlot(int slot) const;
};

class ConvoySystem {
public:
    // Start poses for the trainee slots (x, y, heading rad), front-to-back along the route with
    // `startGap` between bumpers. `lengths[slot]` are the trainee vehicle lengths.
    struct Pose { double x = 0, y = 0, yaw = 0; };
    static std::vector<Pose> startPoses(const ConvoyConfig& cfg, const std::vector<double>& slotLengths, std::vector<Pose>* aiPoses = nullptr);

    // After the trainee vehicles exist and traffic has been initialised: adds the AI members to
    // `traffic` (enabling it without lanes if the map has none).
    void begin(const ConvoyConfig& cfg, World& world, TrafficSystem& traffic);
    void clear() { cfg_ = ConvoyConfig{}; m_.clear(); dropped_.clear(); }
    bool enabled() const { return cfg_.enabled; }
    const ConvoyConfig& config() const { return cfg_; }

    // Before TrafficSystem::update each tick: moves the AI members.
    void step(const World& world, TrafficSystem& traffic);
    // After World::tick: scores trainee slot `slot` and finishes its lesson at the debus point.
    void assess(const World& world, int slot, Assessor& a, double timeLimit);

    // Instructor commands: "convoy" (status), "convoy halt", "convoy go", "convoy speed KPH",
    // "convoy max KPH", "convoy spacing MIN MAX". Returns false for an unknown sub-command.
    bool command(const std::string& args, double t, Json& reply, std::string& logText);
    Json status() const;
    std::string state() const;       // forming_up, moving, at_halt, halted, arrived
    // Speed cap [m/s] for a reference driver in trainee `slot`: hold at the start, keep the
    // spacing to the vehicle ahead, never above the convoy speed.
    double advisorySpeed(const World& world, int slot) const;
    // Trainee display line ("Convoy: 3rd of 5, gap 42 m (25-70), max 40 km/h"), empty when not in a convoy.
    std::string hudLine(const World& world, int slot) const;
    std::uint64_t stateHash() const;

    // Distance along the route of a member's centre [m] and its bumper-to-bumper gap to the member ahead.
    double memberS(int m) const { return m_[static_cast<std::size_t>(m)].s; }
    double gapAhead(int m) const;
    int members() const { return static_cast<int>(m_.size()); }
    double routeLength() const { return acc_.empty() ? 0 : acc_.back(); }
    bool started() const { return started_; }
    bool arrived() const { return arrived_; }

private:
    struct M {
        double s = 0, speed = 0, length = 4.5;
        std::size_t seg = 0;         // route segment hint for projection
        int traffic = -1;            // index in TrafficSystem vehicles (AI)
        // scoring (trainees)
        double closeT = 0, farT = 0, lostT = 0, speedT = 0, okT = 0, stillT = 0;
        bool closeOn = false, farOn = false, lostOn = false, speedOn = false, orderOn = false, haltCloseOn = false;
        double gapSum = 0, gapTime = 0, inBand = 0, minGap = 1e9, maxGap = 0, overSpeed = 0;
        int closeN = 0, farN = 0, lostN = 0, speedN = 0, orderN = 0;
    };
    double project(const Vec3& p, std::size_t& seg) const;
    void sample(double s, Vec3& p, double& yaw) const;
    double bendSpeed(double s, double range) const;
    double obstacleGap(const World& world, const TrafficSystem& traffic, int m) const;
    double memberSpeed(const World& world, int m) const;
    double leadTarget(const World& world) const;
    int aheadOf(int m) const;        // nearest member ahead still in the convoy (-1: none)

    ConvoyConfig cfg_;
    std::vector<double> acc_;
    std::vector<M> m_;
    std::vector<bool> dropped_;      // trainee members whose lesson ended early (left the convoy)
    bool started_ = false, halted_ = false, arrived_ = false;
    int nextHalt_ = 0;
    double haltTimer_ = 0, startTimer_ = 0, leadHoldS_ = -1;
};

}  // namespace ids
