// IDS Engine - AI road traffic and pedestrians on an imported road network.
//
// AI vehicles follow the map's lanes in their legal direction (keep right), choose a successor
// lane at every lane end, keep a safe gap to whatever is ahead (Intelligent Driver Model), respect
// lane speed limits (5 to 200 km/h) and slow for bends, and give way at junctions: priority to
// the major road (higher limit), then to straight-on traffic, then to traffic from the right.
// Pedestrians walk along the road edges and cross two-way roads when the gap is long enough (a
// configurable share of them accept short gaps, which gives trainees hazards to respond to).
//
// Everything is deterministic: it advances at the 100 Hz control step from simulation state and a
// seeded generator, with no wall clock and no unordered containers, so shared sessions replay
// bit-exactly. Trainee vehicles are soft bodies in World; traffic is kinematic and is handed to
// World as DynamicBody obstacles each tick (collisions with trainees are real contacts).
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "ids/json.h"
#include "ids/world.h"

namespace ids {

struct TrafficConfig {
    bool enabled = false;
    std::uint64_t seed = 1;
    int vehicles = 24;               // AI vehicles kept around the trainees
    int pedestrians = 24;
    double activeRadius = 650;       // traffic lives within this distance of a trainee [m]
    double spawnMinDistance = 90;    // respawns happen at least this far from every trainee [m]
    double initialMinDistance = 35;  // initial placement keeps this clear of trainee start points [m]
    double speedFactorMin = 0.85, speedFactorMax = 1.02;   // share of the posted limit each driver aims for
    double timeHeadway = 1.6;        // AI desired time gap [s]
    double minGap = 2.5;             // AI standstill gap [m]
    double maxAccel = 1.6, comfortDecel = 2.2;
    double cornerLatAccel = 2.2;     // AI slows for bends to stay below this [m/s^2]
    double carelessPedestrianShare = 0.12;   // share of pedestrians that accept short gaps
    double crossingIntervalMin = 25, crossingIntervalMax = 120;  // s between a pedestrian's crossing decisions
    double joinTolerance = 12;       // lane end to lane start join distance (as the route planner)
    // vehicle mix weights: car, minibus, tricycle (keke), truck, articulated truck (tractor + semi-trailer)
    double mixCar = 0.55, mixBus = 0.25, mixTricycle = 0.12, mixTruck = 0.08, mixArtic = 0.0;

    static TrafficConfig fromJson(const Json& j);
    Json toJson() const;
};

struct TrafficVehicle {
    int id = 0;
    int kind = 0;                    // 0 car, 1 minibus, 2 tricycle, 3 truck, 4 articulated truck (length = whole combination)
    double length = 4.5, width = 1.8, height = 1.5, mass = 1300;
    bool active = false;
    int lane = -1;                   // current lane (or source lane while in a connector)
    int next = -1;                   // chosen successor lane (-1: dead end, respawn there)
    int next2 = -1;                  // the lane after that (chosen early so junctions are seen in time)
    bool inConnector = false;
    double s = 0;                    // distance along lane or connector [m]
    double speed = 0, accel = 0;
    double speedFactor = 1;
    Vec3 pos;                        // ground centre
    double yaw = 0;
    bool crashed = false;
    double wait = 0;                 // time waiting at a give-way line [s]
    bool yielding = false;
    int leaderTrainee = -1;          // trainee vehicle it is following (or yielding to), else -1
    double leaderSince = 0;          // how long that trainee has been its leader [s]
    double hardBrakeTimer = 0;
    int colour = 0;
    double trailerYaw = 0;           // articulated truck: semi-trailer heading (follows the tractor kinematically)
    int stopDone = -1;               // STOP-sign control it has made its full stop at
    int goThrough = -1;              // signal it decided to go through on amber
    bool external = false;           // moved by another system (convoy AI): no lane following, never respawned
};

struct Pedestrian {
    enum class State { Walk, Wait, Cross, Down };
    int id = 0;
    bool active = false;
    int walkway = -1;
    double s = 0;
    int dir = 1;                     // +1 along the walkway, -1 against
    double speed = 1.3;
    State state = State::Walk;
    Vec3 pos;
    double yaw = 0;
    bool careless = false;
    double timer = 0;                // time to next crossing decision / waiting time
    Vec3 crossFrom, crossTo;
    double crossS = 0, crossLen = 0;
    int crossTarget = -1;            // walkway on the far side
    double crossTargetS = 0;
    int colour = 0;
};

// Something the scorer should know about (a trainee forced an AI vehicle to brake hard, ...).
struct TrafficNotice {
    double time = 0;
    int trainee = 0;                 // vehicle index in World
    std::string type;                // "forced_brake", "junction_conflict"
    int entity = 0;
    double value = 0;                // e.g. deceleration [m/s^2]
};

// How the weather and light change AI driving (set by Session from its Environment each tick).
struct TrafficConditions {
    double maxSpeed = 1e9;           // speed for the conditions [m/s]: stop within the distance seen
    double speedScale = 1.0;         // drivers ease off in heavy rain
    double headwayScale = 1.0;       // longer gaps on wet roads and in poor visibility
    double cornerScale = 1.0;        // gentler cornering on wet roads
    double decelScale = 1.0;         // earlier, gentler braking on wet roads
    bool headlights = false;         // AI drivers have their lights on
};

class TrafficSystem {
public:
    // Builds the lane graph from the terrain's lanes and places traffic around the trainee
    // vehicles already in the world. Returns false (traffic disabled) when the map has no lanes.
    bool init(const TrafficConfig& cfg, const World& world);
    void clear();
    // Enables the system on a map without lanes (or without road traffic) so that external
    // vehicles (convoy AI) are rendered, synced and treated as obstacles.
    void enableWithoutLanes(const World& world);
    // Adds an externally moved vehicle (lane -1) and returns its index in vehicles().
    int addExternal(int kind, int id);
    TrafficVehicle& external(int index) { return cars_[static_cast<std::size_t>(index)]; }
    bool enabled() const { return enabled_; }
    const TrafficConfig& config() const { return cfg_; }

    // One 10 ms control step, called before World::tick: reads the hits World recorded in the
    // previous tick, moves vehicles and pedestrians, and refreshes world.dynamics.
    void update(World& world);

    const std::vector<TrafficVehicle>& vehicles() const { return cars_; }
    const std::vector<Pedestrian>& pedestrians() const { return peds_; }
    std::vector<TrafficNotice> drainNotices() { auto n = std::move(notices_); notices_.clear(); return n; }
    std::uint64_t stateHash() const;

    // Advisory speed for a trainee vehicle following `path` from index `from` (reference driver,
    // tests): the speed at which it can stop behind whatever is ahead on its path and give way to
    // priority traffic and crossing pedestrians. Returns a large value when the way is clear.
    // `urgent` (optional) is set when the cap needs more than comfortable braking (do not smooth it).
    double advisorySpeed(const World& world, int vehicle, const std::vector<Vec3>& path, std::size_t from, bool* urgent = nullptr) const;

    void setConditions(const TrafficConditions& c) { cond_ = c; }
    const TrafficConditions& conditions() const { return cond_; }
    bool headlightsOn() const { return cond_.headlights; }
    void setRemoteHeadlights(bool on) { cond_.headlights = on; }

    static void setKind(TrafficVehicle& c, int kind);   // body size and mass of a vehicle kind
    // Articulated truck (kind 4): tractor and trailer boxes (ground centres, headings, lengths).
    struct ArticBodies { Vec3 tractor, trailer; double tractorYaw = 0, trailerYaw = 0; double tractorLength = 6.0, trailerLength = 12.2; };
    static ArticBodies articBodies(const TrafficVehicle& c);
    // Remote display (driver station joined to a host): replace the state wholesale.
    void setRemote(const std::vector<TrafficVehicle>& cars, const std::vector<Pedestrian>& peds) { cars_ = cars; peds_ = peds; enabled_ = true; }

    // Lane graph (exposed for tests and rendering)
    struct GLane {
        std::string id, road;
        int laneNo = 0;
        std::vector<Vec3> pts;
        std::vector<double> acc;
        double width = 3.5, limit = 50;
        std::vector<int> succ;       // successor lanes
        std::vector<int> conn;       // connector index per successor
        int endNode = -1;            // junction node at the lane end (-1: none)
        double stopBack = 0;         // give-way line: this far before the lane end [m]
        struct Ctl { int control = -1; double s = 0; int kind = 0; };
        std::vector<Ctl> ctl;        // traffic controls on this lane, by distance along it
        int endSignal = -1;          // traffic signal controlling the lane end (junction approach)
        bool minor = false;          // STOP or GIVE WAY at the lane end: gives way to everyone
        bool noEntry = false;        // NO ENTRY sign at the lane start: AI traffic does not enter
        double length() const { return acc.empty() ? 0 : acc.back(); }
    };
    struct Connector {
        int from = -1, to = -1, node = -1;
        std::vector<Vec3> pts;       // sampled path from lane end to lane start
        std::vector<double> acc;
        double turn = 0;             // signed heading change, + = left
        std::vector<int> conflicts;  // connectors that cross or merge with this one
        double length() const { return acc.empty() ? 0 : acc.back(); }
    };
    struct Walkway {
        int lane = -1;               // lane it runs beside (outermost lane of a road side)
        std::vector<Vec3> pts;
        std::vector<double> acc;
        int opposite = -1;           // walkway on the far side of the same road (two-way roads)
        double length() const { return acc.empty() ? 0 : acc.back(); }
    };
    const std::vector<GLane>& lanes() const { return lanes_; }
    const std::vector<Connector>& connectors() const { return conns_; }
    const std::vector<Walkway>& walkways() const { return walks_; }

private:
    struct Rng {
        std::uint64_t s = 1;
        std::uint64_t next() { std::uint64_t z = (s += 0x9E3779B97F4A7C15ULL); z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL; z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL; return z ^ (z >> 31); }
        double uniform() { return static_cast<double>(next() >> 11) * (1.0 / 9007199254740992.0); }
        double range(double a, double b) { return a + (b - a) * uniform(); }
        int below(int n) { return n <= 0 ? 0 : static_cast<int>(next() % static_cast<std::uint64_t>(n)); }
    };
    struct Trainee { int index; Vec3 pos, vel; double yaw, speed, length, width; int lane; double s; bool onLane; int likelyConn; double yawRate; };

    void buildGraph(const Terrain& t);
    void buildWalkways();
    bool spawnVehicle(TrafficVehicle& c, const std::vector<Trainee>& tr, double minDist, bool initial);
    bool spawnPedestrian(Pedestrian& p, const std::vector<Trainee>& tr, double minDist);
    void stepVehicle(TrafficVehicle& c, const std::vector<Trainee>& tr, double dt);
    void stepPedestrian(Pedestrian& p, const std::vector<Trainee>& tr, double dt);
    void placeVehicle(TrafficVehicle& c) const;
    int chooseNext(int lane);
    double gapAhead(const TrafficVehicle& c, const std::vector<Trainee>& tr, double range, double& leaderSpeed, int& leaderTrainee) const;
    bool mustYield(const TrafficVehicle& c, int conn, const std::vector<Trainee>& tr, int& blockingTrainee, bool* traineePrio = nullptr) const;
    double timeToLaneEnd(int lane, double s, double speed) const;
    std::vector<Trainee> trainees(const World& w) const;
    int matchLane(const Vec3& p, double yaw, double& s, double& lateral) const;

    int connectorIndex(int from, int to) const;
    void bindControls(const Terrain& t);
    bool redAhead(int lane) const;   // the lane's junction signal shows red (or amber)
    double controlGap(TrafficVehicle& c) const;
    void pathAhead(const TrafficVehicle& c, double range, double step, std::vector<Vec3>& out) const;
    bool hasPriority(int b, int a) const;
    static void samplePolyline(const std::vector<Vec3>& pts, const std::vector<double>& acc, double s, Vec3& p, double& hdg);

    TrafficConfig cfg_;
    TrafficConditions cond_;
    bool enabled_ = false;
    Rng rng_;
    double time_ = 0;
    const TrafficControls* ctl_ = nullptr;
    double now_ = 0;                 // world time for signal aspects
    std::vector<GLane> lanes_;
    std::vector<Connector> conns_;
    std::vector<Walkway> walks_;
    std::vector<Vec3> nodes_;        // junction node centres
    std::vector<TrafficVehicle> cars_;
    std::vector<Pedestrian> peds_;
    std::vector<TrafficNotice> notices_;
    std::vector<std::pair<bool, int>> dynMap_;   // world.dynamics entry -> (pedestrian?, index)
};

}  // namespace ids
