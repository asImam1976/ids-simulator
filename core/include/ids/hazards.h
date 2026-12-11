// IDS Engine - hazard perception: pedestrians stepping out, animals on the road, potholes and
// police / military checkpoints (docs/HAZARDS.md).
//
// Hazards come from a lesson's "hazards" array or from the instructor ("hazard TYPE [DIST]" puts
// one ahead of the trainee). Each one belongs to a driver slot and waits until that trainee comes
// close, then plays out:
//
//   pedestrian  stands at the kerb and steps out across the road when the trainee is `trigger_s`
//               seconds (or `trigger_m` metres) away.
//   goats       a small herd grazing at the roadside wanders across, one after another.
//   cattle      cattle cross slowly and stand in the road for `hold_s` before moving on.
//   pothole     a hole in the road surface that the tyres drop into (Terrain::potholeDip); hitting
//               it fast is a fault and can puncture the tyre.
//   checkpoint  a stop line with a barrier pole, an officer and a drum chicane: approach slowly,
//               stop at the line, wait to be waved through, pass at walking pace, no main beam.
//
// Scored per trainee: reaction time from the moment the hazard starts to move (throttle released
// or brakes applied), no reaction, striking a person or animal (critical), pothole strikes and the
// checkpoint drill. Figures are DynamicBody obstacles in World, so contacts are real collisions.
// Everything advances at the 100 Hz control step from simulation state, so replays are exact.
// All thresholds are PLACEHOLDERS to be set by the school.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "ids/assessment.h"
#include "ids/json.h"
#include "ids/world.h"

namespace ids {

struct HazardSpec {
    std::string id, type;            // pedestrian | goats | cattle | pothole | checkpoint
    double x = 0, y = 0;             // crossing point / pothole centre / checkpoint stop line
    double headingDeg = 0;           // direction of travel on the road there
    int side = -1;                   // which kerb people and animals come from: -1 right (nearside), +1 left
    double triggerS = 3.0;           // starts when the trainee is this many seconds away ...
    double triggerM = 30;            // ... or this close [m]
    double speed = 1.4;              // walking speed [m/s]
    double fromM = 4.5;              // start/end distance from the crossing point, across the road [m]
    int count = 1;                   // animals in the herd
    double holdS = 6;                // cattle: time standing in the road; checkpoint: time held at the line
    double radius = 0.45, depth = 0.12;               // pothole [m]
    double approachKph = 20, throughKph = 10;         // checkpoint speeds
    double laneWidth = 3.5;          // checkpoint: width of the gap between the barrier posts [m]

    static HazardSpec fromJson(const Json& j);
    Json toJson() const;
};

struct HazardScoring {
    double reactionOkS = 1.5;        // reaction slower than this is late
    double latePenalty = 5, noReactionPenalty = 10;
    double struckPenalty = 25; bool struckCritical = true;
    double slowKph = 10;             // already this slow when the hazard starts: no reaction needed
    double potholeKph = 30, potholePenalty = 3, punctureKph = 50;
    double checkpointZoneM = 60;     // checkpoint approach zone
    double approachPenalty = 5, noStopPenalty = 25, movedEarlyPenalty = 10, throughPenalty = 5, mainBeamPenalty = 3;
    bool noStopCritical = true;

    static HazardScoring fromJson(const Json& j);
};

// Something drawn and collided with: a person, an animal, an officer, a drum or the barrier pole.
struct HazardFigure {
    enum Kind { Person = 0, Goat, Cow, Officer, Drum, Pole };
    int kind = Person;
    Vec3 pos;                        // ground centre
    double yaw = 0;
    double speed = 0;                // current walking speed (animation)
    bool down = false;               // struck
    bool visible = true;
    double lift = 0;                 // barrier pole: 0 down .. 1 raised
    int colour = 0;
    // walking path (people and animals)
    Vec3 from, to;
    double delay = 0, s = 0, stopAt = -1, hold = 0;
    double length() const;
    double width() const;
    double height() const;
};

struct Hazard {
    enum class State { Waiting, Active, Done };
    HazardSpec spec;
    int slot = 0;
    bool fromInstructor = false;
    State state = State::Waiting;
    double startTime = -1, timer = 0;
    std::vector<HazardFigure> figures;
    // scoring
    double startSpeed = 0, startThrottle = 0;
    double reaction = -1;            // seconds from start to response (-1 none)
    bool scored = false, struck = false, struckScored = false;
    // pothole
    bool potholeHit = false;
    // checkpoint
    int cp = 0;                      // 0 approach, 1 stopped at the line, 2 waved through, 3 passed
    double cpMaxApproach = 0, cpHold = 0, cpStopAlong = 0;
    bool cpApproachScored = false, cpEarlyScored = false, cpThroughScored = false, cpBeamScored = false, cpNoStopScored = false;
};

class HazardSystem {
public:
    // Builds the hazards of every slot's lesson; puts the potholes into the terrain.
    void begin(const std::vector<const Lesson*>& lessons, World& world);
    void clear() { hz_.clear(); scoring_.clear(); }
    bool empty() const { return hz_.empty(); }

    // Before TrafficSystem::update: reads which figures a trainee touched in the last tick.
    void readHits(const World& world);
    // After TrafficSystem::update and before World::tick: moves figures, refreshes their bodies in
    // world.dynamics (ids from kBodyIdBase).
    void step(World& world);
    // After World::tick: scores slot `slot`. Log lines (hazard started, waved through) go to `log`.
    void assess(World& world, int slot, Assessor& a, std::vector<std::string>& log);

    // Instructor command (arguments after "hazard"):
    //   TYPE [DIST_M] [left|right]   place a hazard DIST_M (default 40) ahead of the trainee
    //   TYPE at X Y HEADING_DEG      place it at a map point
    //   wave                         wave the trainee through any checkpoint they are held at
    //   clear                        remove hazards placed by the instructor
    //   (empty) | list               status
    bool command(const std::string& args, World& world, int slot, Json& reply, std::string& logText);
    Json status() const;

    // Speed cap [m/s] for a reference driver in `slot`: stop for people and animals in the road
    // ahead, stop at a checkpoint line until waved through, then the checkpoint speeds.
    double advisorySpeed(const World& world, int slot, bool* urgent = nullptr) const;
    // Trainee display line ("Checkpoint: stop at the line"), empty when nothing to say.
    std::string hudLine(const World& world, int slot) const;

    const std::vector<Hazard>& hazards() const { return hz_; }
    std::uint64_t stateHash() const;
    static constexpr int kBodyIdBase = 50000;

private:
    void build(Hazard& h, World& world);
    void startHazard(Hazard& h, double t, const Vehicle& v);
    const HazardScoring& rules(int slot) const;
    std::vector<Hazard> hz_;
    std::vector<HazardScoring> scoring_;  // per slot
    int instructorCount_ = 0;
};

}  // namespace ids
