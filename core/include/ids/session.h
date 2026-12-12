// IDS Engine - training session: lesson + world + assessment + recording/replay + instructor
// control + telemetry. Both the 3D viewer and the headless runner drive a Session, so the
// behaviour (and score) of a lesson is identical in either.
#pragma once
#include <algorithm>
#include <cstdint>
#include <sstream>
#include <string>
#include <vector>
#include <memory>
#include "ids/assessment.h"
#include "ids/conditions.h"
#include "ids/environment.h"
#include "ids/fourwd.h"
#include "ids/hazards.h"
#include "ids/controls.h"
#include "ids/convoy.h"
#include "ids/interaction.h"
#include "ids/motion.h"
#include "ids/net.h"
#include "ids/predrive.h"
#include "ids/traffic.h"
#include "ids/world.h"

namespace ids {

#pragma pack(push, 1)
// UDP telemetry packet (little-endian), sent at 100 Hz. See docs/INTERFACES.md.
struct TelemetryPacketV1 {
    char magic[4];            // "IDS1"
    std::uint32_t sequence;
    std::uint32_t status;     // bit0 paused, bit1 emergency stop, bit2 lesson finished, bit3 input fault
    float time;
    float position[3];        // world m
    float velocity[3];        // world m/s
    float yaw, pitch, roll;   // rad
    float accelBody[3];       // specific force, body frame (x fwd, y left, z up), m/s^2
    float angVelBody[3];      // rad/s
    float speed;              // m/s
    float engineRpm;
    std::int32_t gear;
    float steeringWheelDeg, throttle, brake, clutch;
    float ffbTorqueNm;
    float wheelSlipRatio[4], wheelSlipAngle[4], suspensionCompression[4];
    float score;
};
#pragma pack(pop)

// Shared sessions (docs/MULTIDRIVER.md): a lesson file with a "drivers" array puts several trainee
// vehicles in one world, each running its own lesson (and assessor) on the same map, with AI
// traffic and pedestrians from its "traffic" block. Slot 0 uses the members `lesson`, `assessor`,
// `traineeId`, `traineeName` and `inputFault`, so single-driver code keeps working unchanged; the
// *Of(slot) accessors cover every slot. A plain lesson may also carry a "traffic" block.
class Session {
public:
    static constexpr const char* kVersion = "ids-engine 0.1.2";
    // Station facts the app adds to the "info" reply under "station" (licence state, station ID,
    // on-screen language), for the instructor's station register. Not part of the simulation.
    Json stationInfo;

    bool load(const std::string& lessonPath, const std::string& dataDir, std::string* error = nullptr);
    void reset();
    void tick(const DriverInputs& in);         // one 10 ms control tick (no-op while paused); other slots keep their last inputs
    void tickAll(const std::vector<DriverInputs>& in);   // one tick with inputs for every slot
    Json command(const std::string& cmd);       // instructor/automation command, recorded for replay ("@N cmd" targets slot N)
    void setInputFault(bool lost) { setInputFault(0, lost); }   // device dropout -> controlled stop
    void setInputFault(int slot, bool lost);
    bool finished() const;                      // every slot finished

    // networking
    bool enableTelemetry(const std::string& host, int port);
    bool enableInstructorPort(int port);        // shared sessions also listen on port+1 .. port+N-1 (one per slot)
    void pollNetwork();                         // apply queued instructor commands, send telemetry, serve driver stations

    // motion platform output (docs/MOTION.md); off unless a platform is added. pollNetwork steps it in
    // real time; stepMotion advances it by dt directly (tests, offline tuning).
    bool addMotion(const MotionConfig& cfg, std::string* error = nullptr);
    void stepMotion(double dt);
    const std::vector<std::unique_ptr<MotionLink>>& motionLinks() const { return motion_; }
    MotionFrame motionFrame(int slot) const;

    // recording / replay
    Json recording(int slot = 0) const;
    static Json replay(const Json& recording, const std::string& dataDir, std::uint64_t* hashOut = nullptr);
    std::uint64_t stateHash() const;
    TelemetryPacketV1 telemetryPacket(int slot) const { return buildPacket(slot); }

    // Instructor-station support (see docs/INTERFACES.md). None of these change the simulation.
    std::uint64_t generation() const { return generation_; }  // increments on every reset/load
    std::string traineeId, traineeName;         // set by the instructor; stored in the recording
    // Driving test in progress at this station ("exam <label>"): the trainee display hides the score and the
    // scored-event log until the examiner clears it. Never changes the simulation.
    std::string examLabel;

    World world;
    Environment env;                            // time of day, rain, fog, haze, road wetness (instructor "weather ...")
    Lesson lesson;                              // slot 0 (the only slot of a single-driver lesson)
    Assessor assessor;                          // slot 0
    bool paused = false, emergencyStop = false, inputFault = false;
    std::vector<std::string> log;               // human-readable event log (time-stamped)
    std::string lessonPath, dataDir;

    // shared sessions and traffic
    TrafficSystem traffic;
    ConvoySystem convoy;                        // shared lesson with a "convoy" block (docs/CONVOY.md)
    HazardSystem hazards;                       // lesson "hazards" and instructor "hazard ..." (docs/HAZARDS.md)
    PreDriveCheck predrive;                     // first parade check, driver slot 1 (docs/PREDRIVE.md)
    bool shared = false;                        // loaded from a lesson with "drivers"
    std::string sharedId, sharedTitle;          // the shared lesson (lesson/assessor hold slot 0's own lesson)
    int slots() const { return 1 + static_cast<int>(extra_.size()); }
    Lesson& lessonOf(int slot) { return slot <= 0 ? lesson : extra_[static_cast<std::size_t>(slot - 1)]->lesson; }
    const Lesson& lessonOf(int slot) const { return slot <= 0 ? lesson : extra_[static_cast<std::size_t>(slot - 1)]->lesson; }
    Assessor& assessorOf(int slot) { return slot <= 0 ? assessor : extra_[static_cast<std::size_t>(slot - 1)]->assessor; }
    const Assessor& assessorOf(int slot) const { return slot <= 0 ? assessor : extra_[static_cast<std::size_t>(slot - 1)]->assessor; }
    std::string traineeIdOf(int slot) const { return slot <= 0 ? traineeId : extra_[static_cast<std::size_t>(slot - 1)]->traineeId; }
    std::string traineeNameOf(int slot) const { return slot <= 0 ? traineeName : extra_[static_cast<std::size_t>(slot - 1)]->traineeName; }
    std::string examOf(int slot) const { return slot <= 0 ? examLabel : extra_[static_cast<std::size_t>(slot - 1)]->exam; }
    std::string slotLabel(int slot) const;
    // Lights, wipers and speed for the conditions that a careful driver would use now (reference
    // drivers in ids_headless, ids_viewer --auto and the tests).
    DriverConditions driverConditions(int slot) const;
    const ConditionsRules& conditionsRulesOf(int slot) const { return condRules_[static_cast<std::size_t>(std::max(0, std::min(slot, static_cast<int>(condRules_.size()) - 1)))]; }
    bool inputFaultOf(int slot) const { return slot <= 0 ? inputFault : extra_[static_cast<std::size_t>(slot - 1)]->inputFault; }
    const DriverInputs& lastInputsOf(int slot) const { return lastIn_[static_cast<std::size_t>(slot)]; }
    // Inputs from a driver station joined over the network (ids_viewer --join). True while the
    // station is connected; the host app then uses these inputs for that slot.
    bool stationInput(int slot, DriverInputs& out) const;
    int stationCount() const;
    // Speed cap [m/s] for a reference driver (AutoDriver) in `slot` following `path` from index
    // `from`: AI traffic, pedestrians and give way (when traffic runs) plus traffic signals and
    // STOP signs. Returns a large value when the way is clear.
    double advisorySpeed(int slot, const std::vector<Vec3>& path, std::size_t from, bool* urgent = nullptr) const;
    const FourWdMonitor& fourWdMonitor(int slot) const { return fourWd_[static_cast<std::size_t>(slot)]; }
    const ControlMonitor& controlMonitor(int slot) const { return controlMon_[static_cast<std::size_t>(slot)]; }

    // Feeds a recording into a session tick by tick (Session::replay and ReplayPlayer).
    class ReplayFeed {
    public:
        void begin(int slots);
        void step(Session& s, const Json& rec); // commands for this tick, inputs in force, then one tick
    private:
        std::size_t ci_ = 0;
        std::vector<std::size_t> ii_;
        std::vector<DriverInputs> cur_;
    };

private:
    struct DriverSlot {
        Lesson lesson;
        Assessor assessor;
        std::string traineeId, traineeName, label, exam;
        bool inputFault = false;
    };
    struct StationClient { std::string host; int port = 0; double lastSeen = 0; DriverInputs in; std::uint32_t seq = 0; bool hasInput = false; };
    void applyScripted();
    void logLine(double t, const std::string& s);
    TelemetryPacketV1 buildPacket(int slot = 0) const;
    Json stationCommand(const std::string& cmd, const std::string& head, std::istringstream& is, int slot);
    Json commandForSlot(const std::string& cmd, int slot);
    void handleDatagram(int slot, const char* buf, int n, const std::string& host, int port);
    void sendStationSnapshots();
    UdpSocket& slotSocket(int slot);

    std::vector<std::unique_ptr<DriverSlot>> extra_;      // slots 1..N-1
    std::vector<bool> starved_;                           // per slot: engine starved of fuel last tick
    std::vector<std::string> slotLabels_;
    std::vector<InteractionAssessor> interact_;            // every slot
    std::vector<ConditionsAssessor> cond_;                 // every slot
    std::vector<ConditionsRules> condRules_;               // every slot
    Json sharedEnv_, sharedCond_;                          // shared lesson's own "environment" / "conditions"
    void applyEnvironmentToWorld();
    InteractionRules interactionRules_;
    std::vector<FourWdMonitor> fourWd_;                    // every slot: 4x4 selector use
    std::vector<ControlMonitor> controlMon_;               // every slot: signals and signs
    ControlRules controlRules_;
    TrafficConfig trafficCfg_;
    ConvoyConfig convoyCfg_;
    std::vector<std::vector<std::pair<long long, Json>>> recInputs_;   // per slot
    std::vector<std::string> lastRecorded_;
    std::vector<DriverInputs> lastIn_;
    std::vector<std::pair<long long, std::string>> recCommands_;
    std::vector<std::string> pending_;
    UdpSocket telemetrySock_, instructorSock_;
    std::vector<std::unique_ptr<UdpSocket>> slotSocks_;   // instructor port + slot (slots 1..N-1)
    int instructorPort_ = 0;
    std::string telHost_; int telPort_ = 0;
    std::uint32_t seq_ = 0;
    // instructor station: extra telemetry subscribers (separate from the motion destination)
    struct Subscriber { std::string host; int port; double expires; int slot; };
    std::vector<Subscriber> subscribers_;
    std::vector<StationClient> stations_;                 // joined driver stations, by slot (port 0 = none)
    double netClock_ = 0;                       // wall-independent counter of pollNetwork calls (s)
    std::vector<std::string> recordingCache_;
    struct MotionTrack { std::uint64_t generation = 0; Vec3 lastPos; double settle = 0; bool started = false; };
    std::vector<std::unique_ptr<MotionLink>> motion_;
    std::vector<MotionTrack> motionTrack_;
    double motionWall_ = -1, motionAccum_ = 0;
    std::uint64_t generation_ = 0;
};

}  // namespace ids
