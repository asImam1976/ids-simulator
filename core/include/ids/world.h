// IDS Engine - simulation world: terrain, vehicles, obstacles, collisions, fixed-step clock.
#pragma once
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>
#include "ids/recovery.h"
#include "ids/terrain.h"
#include "ids/vehicle.h"

namespace ids {

struct SimEvent {
    double time = 0;
    std::string type;      // "collision", "cone_hit", "stall", "gear_grind", "fault", "instructor", ...
    std::string detail;
    double value = 0;      // e.g. impact speed
    int vehicle = 0;
};

// A moving obstacle that soft-body vehicles collide with: an AI traffic vehicle (box) or a
// pedestrian (cylinder, no reaction force). Positions are set by TrafficSystem before each tick;
// within the tick the box moves on with its velocity. World sets `hitBy` on contact.
struct DynamicBody {
    int id = 0;
    bool pedestrian = false;
    Vec3 center;               // ground-level centre (world)
    double heading = 0;        // rad
    double length = 4.5, width = 1.8, height = 1.5;   // pedestrian: length = width = diameter
    Vec3 velocity;
    double mass = 1300;
    std::string label;         // name in collision events (hazard figures); empty = "pedestrian N" / "traffic vehicle N"
    int hitBy = -1;            // index of the last trainee vehicle that touched it this tick
    double hitSpeed = 0;       // relative impact speed [m/s]
};

class World;

// Optional replacement for the built-in vehicle physics (the BeamNG.tech bridge, beamng.h). When
// World::external is set, World::tick hands each control tick to it instead of simulating the
// vehicles itself; it must update every vehicle's state (Vehicle::applyRemoteState) and may push
// SimEvents ("stall", "collision", ...). Lessons, assessment, telemetry and recording are unchanged.
class ExternalPhysics {
public:
    virtual ~ExternalPhysics() = default;
    virtual void step(World& world, const std::vector<DriverInputs>& inputs, double dt) = 0;
};

class World {
public:
    static constexpr double kPhysicsDt = 1.0 / 2000.0;   // 2 kHz physics
    static constexpr double kControlDt = 1.0 / 100.0;    // 100 Hz control / scoring / telemetry
    static constexpr int kSubsteps = 20;

    Terrain terrain;
    std::vector<std::unique_ptr<Vehicle>> vehicles;
    std::vector<DynamicBody> dynamics;   // AI traffic and pedestrians (empty without traffic)
    ExternalPhysics* external = nullptr; // not owned; null = built-in physics
    Recovery recovery;                   // towing / winching (recovery.h); idle unless a lesson sets it up

    int addVehicle(const VehicleProfile& p, double x, double y, double headingRad);
    // Advance one control tick (10 ms) with one DriverInputs per vehicle.
    void tick(const std::vector<DriverInputs>& inputs);
    double time() const { return time_; }
    long long tickCount() const { return ticks_; }
    std::vector<SimEvent> drainEvents() { auto e = std::move(events_); events_.clear(); return e; }
    void pushEvent(const SimEvent& e) { events_.push_back(e); }
    const std::set<std::string>& knockedCones() const { return knocked_; }
    void resetClock() { time_ = 0; ticks_ = 0; knocked_.clear(); events_.clear(); for (auto& m : dynContact_) m.clear(); }

private:
    // `body` is a trainee vehicle or its semi-trailer; `vi` is the trainee (events are theirs).
    void collideObstacles(Vehicle& body, int vi, bool trailer);
    void collideVehicles();
    void collideDynamics(Vehicle& body, int vi, double tOffset, bool trailer);
    double time_ = 0;
    long long ticks_ = 0;
    std::vector<SimEvent> events_;
    std::set<std::string> knocked_;
    std::vector<std::set<std::string>> boxContact_, trailerContact_;
    std::vector<std::map<std::string, double>> dynContact_;   // dynamic body -> last contact time
};

}  // namespace ids
