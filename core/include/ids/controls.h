// IDS Engine - traffic control devices on an imported road network: traffic signals, STOP and
// GIVE WAY signs, NO ENTRY, speed-limit signs and pedestrian (zebra) crossings.
//
// Controls come only from real data: OpenStreetMap nodes (highway=traffic_signals, highway=stop,
// highway=give_way, highway=crossing, traffic_sign=*), OpenDRIVE <signal> records, or signs an
// instructor places in the Road Studio (saved as the same OSM tags). Map building resolves each
// device to the lanes it governs and writes them to the map JSON:
//
//   "controls": [ { "id", "kind": "signal|stop|give_way|no_entry|speed_limit|ped_crossing",
//                   "source", "x", "y", "z", "heading" (travel direction of the governed traffic, rad),
//                   "value" (speed limit km/h), "group" (signal group id), "phase",
//                   "lines": [ { "lane": "<lane id>", "a": [x,y,z], "b": [x,y,z] } ] } ],
//   "signal_groups": [ { "id", "x", "y", "phases", "green_s", "amber_s", "all_red_s", "offset_s" } ]
//
// Each signal group runs a fixed-time plan (phase k shows green, then amber, then all-red, then
// the next phase). Signal aspects are a pure function of simulation time, so every station in a
// shared session and every replay sees the same lights without any network traffic.
//
// Sign shapes and colours follow the Nigerian Highway Code (FRSC), which uses the Vienna
// Convention shapes: red octagon STOP, inverted red-bordered triangle GIVE WAY, red disc with a
// white bar NO ENTRY, red-ringed disc speed limit, and blue square pedestrian crossing.
#pragma once
#include <algorithm>
#include <string>
#include <vector>
#include "ids/json.h"
#include "ids/math.h"

namespace ids {

struct Lane;
class World;
class Assessor;

enum class ControlKind { Signal = 0, Stop, GiveWay, NoEntry, SpeedLimit, PedCrossing };
enum class Aspect { Green = 0, Amber, Red, Dark, FlashingAmber };

const char* controlKindName(ControlKind k);
bool parseControlKind(const std::string& s, ControlKind& out);
const char* aspectName(Aspect a);
// FRSC name of a sign ("STOP", "GIVE WAY", "NO ENTRY", "SPEED LIMIT 50", ...).
std::string controlTitle(ControlKind k, double value);

// The line a governed lane's traffic stops at (perpendicular to the lane, across its width).
struct ControlLine {
    std::string laneId;
    int lane = -1;                   // index into Terrain::lanes(), -1 if the lane is missing
    double s = 0;                    // distance of the line along that lane [m]
    Vec3 a, b;                       // line end points (world)
};

struct TrafficControl {
    std::string id, source;
    ControlKind kind = ControlKind::Stop;
    double value = 0;                // speed limit [km/h]
    Vec3 pos;                        // post position (kerb side), ground level
    double heading = 0;              // travel direction of the governed traffic [rad]
    int group = -1, phase = 0;       // signals: group index and phase within it
    std::vector<ControlLine> lines;
};

struct SignalGroup {
    std::string id;
    Vec3 centre;
    int phases = 2;
    double green = 25, amber = 3, allRed = 2, offset = 0;
    double slot() const { return green + amber + allRed; }
    double cycle() const { return slot() * std::max(1, phases); }
};

// Instructor override for every signal: normal operation, all dark (failed: treat as an
// uncontrolled junction) or flashing amber (proceed with caution, give way).
enum class SignalMode { Auto = 0, Off, FlashingAmber };

class TrafficControls {
public:
    // Reads "controls" and "signal_groups" from a map; lane ids are resolved against `lanes`.
    void load(const Json& map, const std::vector<Lane>& lanes);
    void clear() { controls_.clear(); groups_.clear(); byLane_.clear(); mode_ = SignalMode::Auto; }
    bool empty() const { return controls_.empty(); }

    const std::vector<TrafficControl>& controls() const { return controls_; }
    const std::vector<SignalGroup>& groups() const { return groups_; }
    // (control index, line index) pairs on a terrain lane, sorted by distance along the lane.
    const std::vector<std::pair<int, int>>& onLane(int lane) const;

    Aspect aspect(int control, double t) const;          // Dark for anything but a signal
    Aspect phaseAspect(int group, int phase, double t) const;
    double aspectElapsed(int control, double t) const;   // seconds since the aspect began
    double timeToChange(int control, double t) const;    // seconds until the aspect changes

    void setMode(SignalMode m) { mode_ = m; }
    SignalMode mode() const { return mode_; }
    int count(ControlKind k) const;

private:
    std::vector<TrafficControl> controls_;
    std::vector<SignalGroup> groups_;
    std::vector<std::vector<std::pair<int, int>>> byLane_;
    SignalMode mode_ = SignalMode::Auto;
};

// Scoring rules, from the "controls" block of a lesson (all optional):
//   "controls": { "enabled": true,
//                 "red_light":  { "penalty": 25, "critical": true },
//                 "amber_light": { "penalty": 5, "critical": false, "stop_decel": 3.0 },
//                 "stop_sign":  { "penalty": 15, "critical": false, "stop_kph": 2 },
//                 "no_entry":   { "penalty": 25, "critical": true } }
struct ControlRules {
    bool enabled = true;
    double redPenalty = 25; bool redCritical = true;
    double amberPenalty = 5; bool amberCritical = false; double amberStopDecel = 3.0;
    double stopPenalty = 15; bool stopCritical = false; double stopKph = 2.0;
    double noEntryPenalty = 25; bool noEntryCritical = true;
    static ControlRules fromJson(const Json& j);
};

// Watches one trainee vehicle against the map's controls: detects stop-line crossings, scores
// red-light, amber, STOP-sign and NO ENTRY faults, and remembers where the vehicle has made its
// full stop (the reference driver uses that to move off again after a STOP sign).
class ControlMonitor {
public:
    void begin(const ControlRules& rules, int vehicle);
    void update(const World& world, Assessor& assessor);
    bool stoppedAt(int control) const;
    // Speed cap [m/s] for a reference driver following `path` from index `from`: stop at red (and
    // at amber when a comfortable stop is possible) and at STOP lines until it has stopped.
    double advisorySpeed(const World& world, const std::vector<Vec3>& path, std::size_t from, bool* urgent = nullptr) const;
    int faults() const { return faults_; }

private:
    struct Track { bool valid = false; double d = 0; double minSpeed = 1e9; bool amberCanStop = false; Aspect last = Aspect::Dark; bool stopped = false, held = false; };
    ControlRules r_;
    int vehicle_ = 0;
    int faults_ = 0;
    std::vector<Track> tr_;
    mutable std::vector<signed char> amberGo_;   // reference driver's latched amber decision: 1 go, -1 stop
};

}  // namespace ids
