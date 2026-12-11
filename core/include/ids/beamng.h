// IDS Engine - optional bridge to BeamNG.tech (docs/BEAMNG.md).
//
// BeamNG.tech is a commercial soft-body simulator with its own licence; nothing from it is in this
// repository. When a licensed BeamNG.tech is running with its research API enabled
// (BeamNG.tech.x64.exe -tcom -tport 25252), the bridge lets it stand in for the IDS vehicle
// physics: IDS keeps the lesson, the assessor, the instructor station, telemetry, recording and
// trainee records, while each trainee vehicle is a BeamNG vehicle. Every 10 ms control tick:
//
//   driver inputs -> "Control" (+ "SetLights") to the BeamNG vehicle
//   (lockstep)    -> "Step" one 10 ms frame on the paused, deterministic simulator
//   state         <- "SensorRequest" State + Electrics + Damage, written into the IDS vehicle
//
// The wire protocol is the one BeamNGpy uses (protocol v1.27, BeamNGpy 1.26 - 1.37): TCP frames
// with a 4-byte big-endian length followed by a MessagePack map that carries "type" and a request
// id "_id"; replies carry the same "_id". There is one game connection plus one connection per
// vehicle on the port the game hands out for "StartVehicleConnection".
//
// The bridge is plain sockets and builds everywhere. IDS runs exactly as before unless a program is
// started with --beamng; without BeamNG.tech nothing here is used.
#pragma once
#include <map>
#include <memory>
#include <string>
#include <vector>
#include "ids/input.h"
#include "ids/json.h"
#include "ids/math.h"
#include "ids/net.h"
#include "ids/world.h"

namespace ids {

struct BeamngVehicleChoice {
    std::string model;         // BeamNG model id from the licensed install (e.g. the closest pickup, van, bus or truck)
    std::string partConfig;    // optional .pc path inside that install
};

struct BeamngConfig {
    std::string host = "127.0.0.1";
    int port = 25252;                       // BeamNG.tech -tport
    int timeoutMs = 10000;
    std::string protocolVersion = "v1.27";  // must match the running BeamNG.tech (BeamNGpy's PROTOCOL_VERSION)
    // lockstep: BeamNG is paused and deterministic, advanced one 10 ms step per IDS tick (repeatable).
    // realtime: BeamNG runs freely; IDS sends inputs and reads the latest state every tick.
    bool lockstep = true;
    // ids: IDS reads the wheel/pedals (ids_viewer devices, network stations, auto-driver) and drives the
    //      BeamNG vehicle. beamng: the trainee's devices are bound in BeamNG; IDS reads the inputs back
    //      from the vehicle's electrics for scoring and recording.
    std::string inputSource = "ids";
    // spawn: the bridge spawns one vehicle per trainee slot (vid "ids_slot<N>") on the loaded level.
    // attach: use vehicles that already exist in BeamNG, by vid, one per slot (attachVids).
    std::string vehicleMode = "spawn";
    std::vector<std::string> attachVids;
    std::map<std::string, BeamngVehicleChoice> vehicles;   // IDS vehicle profile id (or "default") -> BeamNG model
    Vec3 origin;                    // BeamNG level coordinates of the IDS map origin
    double headingOffsetDeg = 90;   // rotation from IDS heading 0 (+x) to a BeamNG spawn rotation (BeamNG vehicles face -y at rest)
    Vec3 refOffset;                 // body-frame offset from the IDS vehicle origin (centre, ground) to BeamNG's reported position
    double steeringSign = -1;       // IDS steering is + = left; BeamNG steering input is + = right
    bool safeSpawn = true;
    bool teleportOnReset = true;    // move the BeamNG vehicle to the lesson start on every lesson load/restart
    std::map<char, int> autoGears{{'P', 0}, {'R', -1}, {'N', 0}, {'D', 1}};   // automatic selector -> BeamNG gear
    bool parkAppliesParkingBrake = true;
    double collisionDamage = 25;    // rise in BeamNG "damage" within one tick that counts as a collision

    static BeamngConfig fromJson(const Json& j);
    static BeamngConfig loadFile(const std::string& path);
    Json toJson() const;
    BeamngVehicleChoice choiceFor(const std::string& profileId) const;
};

// ---- pure mapping helpers (no network; unit-tested)
Json beamngControlMessage(const DriverInputs& in, const VehicleProfile& prof, const BeamngConfig& cfg, char autoSelector);
Json beamngLightsMessage(const DriverInputs& in);
// Inputs the trainee gave in BeamNG (inputSource "beamng"), from the vehicle's raw electrics values.
DriverInputs inputsFromBeamngElectrics(const Json& electrics, const VehicleProfile& prof, const BeamngConfig& cfg);
// Rotation quaternion (x, y, z, w) BeamNG expects for an IDS heading.
Json beamngRotation(double idsHeadingRad, const BeamngConfig& cfg);
Vec3 idsToBeamng(const Vec3& idsPos, const Mat3& frame, const BeamngConfig& cfg);

struct BeamngVehicleState {
    bool valid = false;
    double time = 0;
    Vec3 pos, dir{1, 0, 0}, up{0, 0, 1}, vel;
    static BeamngVehicleState fromSensor(const Json& state);   // the State sensor's "state" table
};

// Per-vehicle memory the state mapping needs between ticks.
struct BeamngTrack {
    bool have = false;
    Vec3 prevVel;
    Mat3 prevFrame;
    bool wasRunning = false;
    double lastDamage = -1, lastCollisionTime = -10;
    double spin[8] = {0, 0, 0, 0, 0, 0, 0, 0};
};

// Writes a BeamNG state into an IDS vehicle (pose, velocities, telemetry, engine/gearbox state) and
// pushes "stall" / "collision" events into the world. `in` is what the trainee is doing this tick.
void applyBeamngState(World& world, int vehicleIndex, const BeamngVehicleState& st, const Json& electrics,
                      double damage, const DriverInputs& in, const BeamngConfig& cfg, BeamngTrack& track, double dt);

// ---- protocol
class BeamngConnection {
public:
    bool open(const std::string& host, int port, int timeoutMs, std::string* error);
    bool hello(const std::string& protocolVersion, std::string* error);
    // Sends a request and waits for the reply with the same "_id". Returns null on a socket error,
    // timeout, a BeamNG error reply ("bngError"/"bngValueError") or a reply of another type than
    // `expectType` (when given); `error` says which.
    Json request(Json msg, const std::string& expectType, std::string* error);
    bool valid() const { return tcp_.valid(); }
    void close() { tcp_.close(); }
    int timeoutMs = 10000;

private:
    TcpConnection tcp_;
    long long nextId_ = 0;
    std::map<long long, Json> early_;
};

class BeamngBridge : public ExternalPhysics {
public:
    explicit BeamngBridge(BeamngConfig cfg) : cfg_(std::move(cfg)) {}
    // Connects to the game, checks the protocol version and, in lockstep mode, pauses BeamNG and
    // makes it deterministic at 100 steps/s. Vehicles are bound on the first tick of each lesson.
    bool connect(std::string* error);
    void step(World& world, const std::vector<DriverInputs>& inputs, double dt) override;
    // After a failure the bridge stops moving the vehicles and reports why; the app should stop.
    bool ok() const { return error_.empty(); }
    const std::string& error() const { return error_; }
    // inputSource "beamng": what the trainee in slot N did in BeamNG (as of the last tick).
    DriverInputs driverInputs(int slot) const;
    bool inputsFromBeamng() const { return cfg_.inputSource == "beamng"; }
    const BeamngConfig& config() const { return cfg_; }
    // Vehicles currently in BeamNG (GetCurrentVehicles), for --beamng-check.
    Json currentVehicles(std::string* error);
    void close();

private:
    struct Slot {
        std::string vid;
        std::unique_ptr<BeamngConnection> conn;
        BeamngTrack track;
        DriverInputs fromBeamng;
        std::string lightsSent;
        char selector = 'P';
        std::vector<bool> punctured;
        bool spawned = false;
    };
    bool bind(World& world);
    bool openVehicle(Slot& s);
    void fail(const std::string& why);

    BeamngConfig cfg_;
    BeamngConnection game_;
    std::vector<Slot> slots_;
    std::string error_;
    bool bound_ = false;
};

}  // namespace ids
