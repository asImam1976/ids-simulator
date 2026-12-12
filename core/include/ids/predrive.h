// IDS Engine - pre-drive vehicle check ("first parade", six-stage First Parade; docs/PREDRIVE.md).
//
// Before driving, the trainee walks round the vehicle and checks fuel, oil, water, damage,
// electrics and rubber. The instructor (or the lesson, or a Scenario Editor item) plants defects:
// low oil, a cut tyre, a coolant leak, a flat battery, low fuel ... The trainee inspects each item
// (it takes time, and needs the right conditions: engine off for the dipsticks, ignition on for
// the lamps, handbrake on before walking round), marks it serviceable or defective, tops up what a
// driver may top up and reports the rest. The check is scored when the trainee declares it done or
// moves off, whichever comes first. A defect left in the vehicle has its real effect once driving:
// an engine run without oil seizes, a cut tyre bursts, a dry tank stops the engine.
//
// Every trainee action is an instructor-protocol command ("check ...", "predrive ...", "fuel ..."),
// so it is recorded and replays exactly. Driver slot 1 only (like recovery). The drill wording and
// every figure are PROVISIONAL until the Nigerian Army confirms its own first-parade procedure.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "ids/assessment.h"
#include "ids/json.h"
#include "ids/world.h"

namespace ids {

// One state an item can be found in. severity: "ok", "topup" (the driver tops up or inflates it),
// "report" (must be reported; the vehicle may still be driven) or "unfit" (must be reported; the
// vehicle must not be driven until a fitter repairs it).
struct CheckState { std::string id, severity, label; };

struct CheckItemDef {
    std::string id, group, label;  // group: fuel, oil, water, damage, electrics, rubber
    std::string where;             // engine, cab, front, rear, under, wheel, body, track_left, track_right
    std::string needs;             // "" | engine_off | ignition_on | engine_running | seatbelt | rolling (walking pace)
    bool airBrakesOnly = false;
    double timeS = 5;              // inspection time
    double underX = 0;             // body x of a leak puddle ("under" items)
    int wheel = -1;                // tyre items
    std::vector<CheckState> states;   // states[0] is "ok"
    const CheckState* state(const std::string& s) const;
};

struct PreDriveScoring {           // PROVISIONAL training values (docs/PREDRIVE.md)
    double notChecked = 2, notCheckedCap = 20;
    double noCheck = 30; bool noCheckCritical = false;
    double missed = 10, missedUnfit = 15; bool missedUnfitCritical = true;
    double falseReport = 3, notTopped = 5;
    double droveUnfit = 25; bool droveUnfitCritical = true;
    double startedEarly = 5;               // engine started before the cold-engine checks
    double moveOffKph = 12, moveOffM = 25;   // beyond the walking-pace test: the vehicle has moved off
    static PreDriveScoring fromJson(const Json& j, const PreDriveScoring& base);
};

class PreDriveCheck {
public:
    // Item list for this vehicle from <dataDir>/predrive/first_parade.json (tyre and track items
    // are made per wheel / per side) and the lesson's "predrive" block.
    bool setup(const Json& lessonBlock, World& world, const std::string& dataDir, std::string* err = nullptr);
    void clear();
    bool enabled() const { return !items_.empty(); }
    bool active() const { return active_; }            // a check is running or has been scored
    bool required() const { return required_; }
    const std::string& drill() const { return drill_; }

    // Commands (session.cpp passes the text after the command word).
    //   predrive start [required] | stop | defect ITEM STATE | repair ITEM|all | status
    //   check inspect ITEM | ok ITEM | defect ITEM | topup ITEM | done
    // `log` gets a line for the session log ("" = nothing to log, a status query).
    bool command(const std::string& word, const std::string& args, World& world, Assessor& as, Json& reply, std::string& log);
    // Once per control tick after World::tick: defect effects on the vehicle, scoring at move-off.
    void step(World& world, Assessor& as, std::vector<std::string>& log);
    void repairAll(World& world);          // clear_faults: every planted defect repaired (fuel stays)

    Json status(const World& world) const;   // instructor "info" and the viewer
    // Reading for an inspected item as a language key ("check.read.<item>.<state>") and arguments.
    std::pair<std::string, std::vector<std::string>> reading(const std::string& item, const World& world) const;
    std::uint64_t stateHash() const;

    struct ItemState {
        std::string state = "ok";     // what the vehicle really has
        double inspectStart = -1;     // time inspection began (-1 never)
        bool inspected = false;
        int mark = 0;                 // 0 none, 1 serviceable, 2 defect
        bool rectified = false;       // topped up / inflated by the trainee
        double planted = 0;           // time the defect was planted
        double rollS = 0;             // walking-pace tests: seconds rolled during the inspection
        bool rolled = false;
    };
    const std::vector<CheckItemDef>& items() const { return items_; }
    const std::vector<ItemState>& itemStates() const { return st_; }
    int findItem(const std::string& id) const;
    // Stage number of an item (1 before starting ... 6 test before departure).
    std::string letter(const CheckItemDef& d) const;
    bool evaluated() const { return evaluated_; }
    double inspectProgress(int i, double now) const;   // 0..1 of the inspection time

private:
    void plant(World& world, int i, const std::string& state);
    void applyEffects(World& world, double dt, std::vector<std::string>& log);
    void evaluate(World& world, Assessor& as, const std::string& why, std::vector<std::string>& log);
    std::string refuse(const CheckItemDef& d, const World& world) const;
    std::string effState(std::size_t i, const World& world) const;

    std::vector<CheckItemDef> items_;
    Json drills_;                      // drill letters from the item file
    std::vector<ItemState> st_;
    PreDriveScoring scoring_;
    std::string drill_ = "FIRST_PARADE";
    bool active_ = false, required_ = false, evaluated_ = false, finishOnDone_ = false, done_ = false;
    bool movedOff_ = false, droveUnfitScored_ = false, prevRunning_ = true, startedEarlyScored_ = false;
    double startTime_ = -1, doneTime_ = -1, lastT_ = 0;
    // running state of defect effects (seconds of engine running / distance driven with the defect)
    double oilRunS_ = 0, coolRunS_ = 0, brakeRunS_ = 0;
    std::vector<double> cutDist_;
    bool seized_ = false, cooked_ = false;
    Vec3 startPos_;
};

}  // namespace ids
