// IDS Engine - vehicle: soft-body chassis + suspension + wheels/tyres + steering + powertrain.
#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>
#include "ids/input.h"
#include "ids/json.h"
#include "ids/powertrain.h"
#include "ids/softbody.h"
#include "ids/terrain.h"
#include "ids/tracks.h"
#include "ids/tyre.h"

namespace ids {

struct AxleSpec {
    double x = 0;                 // longitudinal position from body centre [m], forward positive
    double track = 1.6;
    bool steer = false, driven = false;
    double rideFrequencyHz = 1.4, dampingRatio = 0.35;
    double bumpTravel = 0.09, droopTravel = 0.12;
    double unsprungMass = 50;
    double armLength = 0.45, springLength = 0.45;
    double wheelInertia = 1.6;
    double brakeTorque = 2500;    // per wheel at full pedal
    TyreParams tyre;
};

struct SteeringSpec {
    double lockToLockDeg = 1260;  // steering wheel rotation lock-to-lock
    double maxRoadWheelDeg = 36;
    double ackermann = 0.8;       // 0 parallel, 1 full Ackermann
    double assist = 0.75;         // 0 none, 1 fully assisted
    double casterTrail = 0.025;   // mechanical trail [m]
    double rateDegPerSec = 720;   // steering wheel rate limit of the rack/assist
};

struct VehicleProfile {
    std::string id, name, category, validationStatus, notes;
    double length = 5.0, width = 1.85, height = 1.8, frameHeight = 0.5;
    struct Section { double xFrom, xTo, top; };
    std::vector<Section> sections;     // body silhouette (top height per x span)
    double curbMass = 2000, cgHeight = 0.75, cgX = 0.2;
    double payloadMax = 1000, payloadXFrom = -2.5, payloadXTo = -0.6;
    double cd = 0.45, frontalArea = 2.8;
    std::vector<AxleSpec> axles;
    SteeringSpec steering;
    EngineParams engine;
    GearboxParams gearbox;
    BrakeParams brakes;
    Vec3 driverEye{0.3, 0.37, 1.45};  // body coords from centre / ground
    std::vector<Vec3> mirrors;         // mirror positions in body coords (left, right, centre)
    double turningCircleRef = 0;       // kerb-to-kerb (outer tyre path) diameter from fleet data [m] (0 = unknown)
    double wallToWallRef = 0;          // wall-to-wall (outer body clearance) diameter from fleet data [m] (0 = unknown)
    double brakingRef100to0 = 0;       // reference stopping distance [m] from 50 km/h (0 = unknown)
    // Protected / tracked vehicles (all PROVISIONAL generic figures): tracked running gear,
    // run-flat tyres and the published mobility limits used by the off-road assessment rules.
    TrackSpec tracks;
    bool runFlat = false;
    double gradientLimitPct = 0, sideSlopeLimitPct = 0;   // 0 = not stated
    Json raw;

    static VehicleProfile fromJson(const Json& j);
    static VehicleProfile loadFile(const std::string& path);
};

struct Wheel {
    int axle = 0;
    double side = 1;               // +1 left, -1 right
    int hub = -1, pivotA = -1, pivotB = -1, springBeam = -1;
    double steerAngle = 0;         // rad, positive = left
    double omega = 0;              // rad/s
    double inertia = 1.5;
    double brakeMax = 2500;
    bool driven = false, steer = false;
    bool punctured = false;
    bool absRelease = false;
    double driveTorque = 0, brakeTorque = 0;
    double spinAngle = 0;          // for rendering
    double compression = 0;        // suspension compression [m], +ve = bump
    TyreParams tyre;
    TyreState ts;
    double shearX = 0, shearY = 0; // track segment soil shear displacement [m] (tracked vehicles)
    Vec3 contactPoint;
    Surface surface = Surface::Asphalt;
};

struct Faults {
    double brakeFade = 1.0;        // multiplier on brake effectiveness
    bool steeringAssistLoss = false;
    bool absFailure = false;
    bool engineStall = false;      // forces the engine off once
    bool oilPressureWarning = false, overheatWarning = false;
};

struct VehicleTelemetry {
    double time = 0;
    Vec3 position, velocity, accelBody, angVelBody;
    double yaw = 0, pitch = 0, roll = 0;
    double speed = 0, speedKph = 0, forwardSpeed = 0;
    double steeringWheelDeg = 0, roadWheelDeg = 0;
    double ffbTorqueNm = 0, ffbNormalized = 0;
};

class Vehicle {
public:
    explicit Vehicle(const VehicleProfile& p);
    void build();
    // Place on terrain at world (x,y) with heading (rad); settles suspension to static.
    void spawn(const Terrain& t, double x, double y, double headingRad);
    void controlUpdate(double dt, const DriverInputs& in, double time);
    void physicsStep(double dt, const Terrain& t);
    void setPayload(double kg);
    void puncture(int wheelIndex);
    void repair();

    const VehicleProfile& profile() const { return prof_; }
    SoftBody& body() { return body_; }
    const SoftBody& body() const { return body_; }
    const std::vector<Wheel>& wheels() const { return wheels_; }
    Powertrain& powertrain() { return pt_; }
    const Powertrain& powertrain() const { return pt_; }
    Faults& faults() { return faults_; }
    const Faults& faults() const { return faults_; }
    const VehicleTelemetry& telemetry() const { return tel_; }
    const DriverInputs& lastInputs() const { return in_; }
    const Mat3& frame() const { return frame_; }
    Vec3 position() const { return pos_; }
    double payload() const { return payload_; }
    // Body-frame point (relative to centre at ground level) -> world.
    Vec3 bodyToWorld(const Vec3& b) const;
    // Surface quads of the body lattice (node indices) for rendering deformation.
    const std::vector<std::array<int, 4>>& panels() const { return panels_; }
    const std::vector<int>& chassisNodes() const { return chassis_; }
    double frontAxleX() const;
    double rearAxleX() const;
    std::uint64_t stateHash() const;
    bool tracked() const { return prof_.tracks.enabled; }
    const TrackState& trackState() const { return track_; }
    // Lateral load-transfer ratio |Fz_left - Fz_right| / Fz_total over all wheels (1 = wheels
    // on one side lifted): the rollover-risk measure used by the assessment.
    double loadTransferRatio() const;
    // Driver-station display of a vehicle simulated on a host (shared sessions, station_net.h):
    // node positions, wheel angles and telemetry come from the network and nothing is simulated
    // locally. wheels[i] = {steer angle rad, spin angle rad, suspension compression m}.
    void applyRemoteState(const std::vector<Vec3>& nodePositions, const std::vector<std::array<double, 3>>& wheels,
                          const VehicleTelemetry& tel, const DriverInputs& in);

private:
    void updateFrame();
    void applyCouple(const Vec3& momentWorld);
    void controlUpdateTracked(double dt, double delta);   // tracks.cpp
    void physicsStepTracked(double dt, const Terrain& t);  // tracks.cpp
    TrackState track_;
    VehicleProfile prof_;
    SoftBody body_;
    std::vector<Wheel> wheels_;
    Powertrain pt_;
    Faults faults_;
    DriverInputs in_;
    VehicleTelemetry tel_;
    Mat3 frame_;
    Vec3 pos_, buildOrigin_;
    std::vector<int> chassis_, frontGroup_, rearGroup_, leftGroup_, rightGroup_, payloadNodes_;
    std::vector<double> baseMass_;
    std::vector<std::array<int, 4>> panels_;
    double payload_ = 0;
    double steerWheelDeg_ = 0;
    Vec3 prevVel_;
    Mat3 prevFrame_;
    bool havePrev_ = false;
    double ffbSmoothed_ = 0;
};

}  // namespace ids
