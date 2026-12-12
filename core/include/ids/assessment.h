// IDS Engine - lessons (scenario definition) and rule-based assessment.
//
// Lessons are data (JSON): map, vehicle, start pose, load, weather, scripted events (faults
// injected at a time or place) and scoring rules. Scoring is evaluated at the fixed 100 Hz
// control rate from simulation state only, so identical inputs always produce identical scores
// (spec section 4.5 "assessment integrity").
#pragma once
#include <string>
#include <vector>
#include "ids/json.h"
#include "ids/terrain.h"
#include "ids/world.h"

namespace ids {

struct ScoreEvent {
    double time = 0;
    std::string rule, message;
    double penalty = 0;
    bool critical = false;
};

struct ScriptedEvent {
    std::string id, command;
    double atTime = -1;            // seconds; <0 = not time-triggered
    bool hasArea = false;
    OrientedRect area;             // position trigger
    bool fired = false;
};

// Semi-trailer of an articulated lesson ("trailer" block, docs/ARTICULATED.md).
struct TrailerSetup {
    bool present = false;
    std::string vehiclePath;
    bool coupled = true;                // start coupled (legs up, lines on) or standing on its legs
    double x = 0, y = 0, headingDeg = 0;   // uncoupled: trailer body centre and heading
    double kingpinHeight = -1;          // uncoupled: kingpin height above ground (default: built height)
    double payloadKg = 0;
    int linesConnected = -1, trailerBrake = -1, legsDown = -1;   // -1 = default for coupled/uncoupled
};

struct Lesson {
    std::string id, title, level, description;
    std::string mapPath, vehiclePath;
    Json map;                      // resolved map JSON
    double startX = 0, startY = 0, startHeadingDeg = 0;
    double payloadKg = 0;
    bool wet = false;
    Json environment;              // "environment" block: time of day, rain, fog, haze (environment.h)
    Json conditions;               // "conditions" block: scoring of lights and speed for the conditions (conditions.h)
    Json hazards;                  // "hazards" array and "hazard_scoring" block (hazards.h, docs/HAZARDS.md)
    Json hazardScoring;
    bool engineRunning = false;    // start with engine running (skips starting procedure)
    double timeLimit = 600;
    double passMark = 70;
    Json rules;                    // array of rule objects
    std::vector<ScriptedEvent> scripted;
    bool hasFinish = false;
    OrientedRect finish;           // lesson completes when stopped here (and handbrake applied if required)
    bool finishNeedsHandbrake = false;
    int finishCoupled = -1;            // 1: must finish coupled, 0: must finish uncoupled (trailer lessons)
    bool finishUsesTrailer = false;    // the trailer (not the tractor) must stand in the finish area
    TrailerSetup trailer;
    Json predrive;                     // "predrive" block: first parade check (predrive.h, docs/PREDRIVE.md)
    Json fuel;                         // "fuel" block: {"fraction" | "litres", "rate"} at the start
    Json fourWd;                       // "four_wd" block: 4x4 selector start position and scoring (fourwd.h, docs/FOURWD.md)
    Json recovery;                     // "recovery" block: casualty, tow line, winch, anchors (recovery.h)

    static Lesson loadFile(const std::string& path, const std::string& dataDir);
};

class Assessor {
public:
    void begin(const Lesson& lesson, const World& world);
    // Which World vehicle this assessor scores (shared sessions have one assessor per trainee).
    void setVehicle(int index) { vehicle_ = index; }
    int vehicle() const { return vehicle_; }
    // Evaluate one control tick for the trainee vehicle (index vehicle(), 0 by default).
    void update(const World& world, const std::vector<SimEvent>& simEvents);
    void instructorPenalty(double t, double points, const std::string& reason, bool critical);
    // Scoring from outside the rule list (traffic interaction rules) and extra report metrics.
    void addEvent(double t, const std::string& rule, const std::string& msg, double pen, bool crit) { if (!finished_) add(t, rule, msg, pen, crit); }
    void setMetric(const std::string& name, const Json& value) { measured_[name] = value; }
    // Ends the lesson from outside the rule list (convoy debus point): no-op once finished.
    void finishNow(const std::string& reason) { if (!finished_) { finished_ = true; finishReason_ = reason; } }
    bool finished() const { return finished_; }
    std::string finishReason() const { return finishReason_; }
    double score() const;
    bool passed() const;
    const std::vector<ScoreEvent>& events() const { return events_; }
    Json report() const;
    Json metrics() const;

private:
    void add(double t, const std::string& rule, const std::string& msg, double pen, bool crit);
    const Lesson* lesson_ = nullptr;
    int vehicle_ = 0;
    std::vector<ScoreEvent> events_;
    bool finished_ = false;
    std::string finishReason_;
    double passMark_ = 70;

    // running state for rules
    struct RuleState {
        bool active = false;       // e.g. currently speeding / out of lane
        double timer = 0, accum = 0, ref = 0;
        bool done = false;
        Vec3 refPos;
        unsigned flags = 0;        // rule-specific (coupling procedure steps)
        double aux = 0;
    };
    std::vector<RuleState> rs_;
    double prevSpeed_ = 0;
    bool movedOff_ = false;
    double lastMirrorCheck_ = -1e9, lastIndicator_ = -1e9;
    bool seatbeltAtMoveOff_ = false;
    double maxSpeed_ = 0, distance_ = 0, laneOffsetSq_ = 0; long laneSamples_ = 0;
    Vec3 prevPos_;
    double stoppedTimer_ = 0;
    double lastTime_ = 0;
    Json measured_ = Json::object();
};

}  // namespace ids
