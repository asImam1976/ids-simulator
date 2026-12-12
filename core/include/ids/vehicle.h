// IDS Engine - vehicle: soft-body chassis + suspension + wheels/tyres + steering + powertrain.
#pragma once
#include <array>
#include <cstdint>
#include <memory>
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
    bool selectable = false;      // part-time 4x4: driven only while the transfer case engages the front axle (4H, 4L)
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

// Two-speed transfer case (docs/FOURWD.md). Part-time (Hilux, Land Cruiser 70, Ford Super Duty):
// 2H drives the rear axle only; 4H locks the front propeller shaft to the rear (no centre
// differential, so it winds up on grippy roads); 4L does the same through the low-range gears.
// Full-time (Prado): the centre differential is always there; H4L locks it, L4L locks it in low
// range. A rear differential lock, where fitted, locks the rear wheels together.
// Figures come from the "transfer_case" block of the vehicle file; see its "status" for sources.
struct TransferSpec {
    bool present = false;
    bool fullTime = false;
    double lowRatio = 2.5;              // low-range reduction (high range is 1:1)
    double highShiftMaxKph = 100;       // 2H<->4H (part-time) or centre lock (full-time) on the move below this
    double rangeShiftMaxKph = 2;        // H<->L only at (nearly) a standstill, clutch down or selector in N
    bool rearDiffLock = false;          // rear differential lock fitted
    bool diffLockLowOnly = false;       // the rear lock works only in low range (Toyota part-time)
    double diffLockMaxKph = 8;          // the lock engages only below this
    int startMode = 0;                  // mode at the start of a lesson
    std::string status;
    // 0: 2H (part-time) / H4 (full-time), 1: 4H / H4L, 2: 4L / L4L
    const char* modeName(int m) const;
    int modeFromName(const std::string& n) const;   // -1 if not a mode of this transfer case
};

struct TransferState {
    int mode = 0;                       // engaged mode (TransferSpec::modeName)
    int requested = 0;                  // where the driver put the selector
    bool low = false;                   // low range engaged
    bool frontDriven = false;           // front axle driven (part-time 4H/4L; always for full-time)
    bool centreLocked = false;          // front and rear propeller shafts turn together (part-time 4H/4L, full-time H4L/L4L)
    bool rearLocked = false, rearLockRequested = false;
    bool pending = false;               // the selector was moved but the transfer case has not engaged yet
    bool refused = false;               // set for one control tick when a change is refused (moving, clutch up)
    std::string refusedWhy;
};

// Articulation (docs/ARTICULATED.md). A tractor unit carries a fifth wheel; a semi-trailer carries
// a kingpin and landing legs. Positions are body coordinates (x from the body centre, forward +;
// heights from the ground at the build ride height).
struct CouplingSpec {
    bool fifthWheel = false;           // tractor: has a fifth wheel coupling
    double fifthWheelX = 0, fifthWheelHeight = 1.2, fifthWheelMass = 150;
    bool kingpin = false;              // semi-trailer: has a kingpin (and is towed)
    double kingpinX = 0, kingpinHeight = 1.2, kingpinMass = 150;
    double legsX = 0, legsTrack = 1.9, legsMass = 60;
    double legsRaise = 0.3;            // landing legs lift this far off the ground when wound up [m]
    double legsTime = 3.0;             // seconds to wind the legs fully up or down
    double maxArticulationDeg = 85;    // mechanical stop: trailer front corner meets the cab
    double jackknifeDeg = 75;          // articulation reported as a jack-knife
    double captureLateral = 0.2;       // fifth-wheel throat: kingpin guided into the jaws within this [m]
    double highHitchTol = 0.06;        // kingpin this far above the plate passes over the jaws [m]
    double lowHitchTol = 0.15;         // trailer this far below the plate: plate strikes the trailer front [m]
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
    CouplingSpec coupling;
    bool towed() const { return coupling.kingpin; }
    // Protected / tracked vehicles (all PROVISIONAL generic figures): tracked running gear,
    // run-flat tyres and the published mobility limits used by the off-road assessment rules.
    TrackSpec tracks;
    bool runFlat = false;
    double gradientLimitPct = 0, sideSlopeLimitPct = 0;   // 0 = not stated
    // Water crossings (docs/OFFROAD.md): published fording (wading) depth, the depth at which water
    // reaches the engine air intake, and the share of the hull volume below the water line that
    // displaces water (sealed armoured hulls more than cars). Class defaults are PLACEHOLDERS.
    double fordingDepth = 0.5, intakeHeight = 0.65, displacementFactor = 0.3;
    std::string fordingStatus;
    // Fuel (docs/PREDRIVE.md): tank size and fuel type. Profiles without a "fuel" block get a
    // PLACEHOLDER tank sized from the kerb mass.
    double fuelTankL = 80;
    std::string fuelStatus;
    TransferSpec transfer;             // two-speed transfer case (4x4 selector), docs/FOURWD.md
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
    bool blownOut = false;         // sudden blowout (fault blowout): tyre off the bead, rim close to the road
    double blowoutTimer = 0;       // [s] left of the blowout transient (tread flailing, strong drag)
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

// Water crossing state (water.cpp), updated by the physics each step.
struct WaterState {
    bool inWater = false;
    double depth = 0;              // deepest water at the wheels [m]
    double immersion = 0;          // hull depth below the water line [m]
    double buoyancy = 0;           // upward force from displaced water [N]
    double drag = 0;               // water resistance [N]
    bool intakeFlooded = false;    // water over the air intake this step
    bool hydrolocked = false;      // engine took in water: it stops and will not restart (repair clears it)
    double brakeWet = 0;           // 0 dry .. 1 soaked brakes (less braking until dried by light braking)
    double brakeFactor() const { return 1.0 - 0.5 * brakeWet; }   // PLACEHOLDER: wet drum/disc brakes ~half effect
};

struct Faults {
    double brakeFade = 1.0;        // multiplier on brake effectiveness
    double brakeFadeTarget = 1.0;  // progressive fade: brakeFade moves to this over brakeFadeRamp seconds
    double brakeFadeRamp = 0;
    bool steeringAssistLoss = false;
    bool absFailure = false;
    bool engineStall = false;      // forces the engine off once
    bool oilPressureWarning = false, overheatWarning = false;
    // Faults added for v0.1.1 (docs/FAULTS.md). Figures are PROVISIONAL training values.
    bool engineFailure = false;    // engine stops and will not restart until cleared; power steering and
                                   // (hydraulic brakes) the vacuum servo go once the engine is off
    double stuckThrottle = 0;      // throttle held open at least this much (0 = no fault)
    double powerFactor = 1.0;      // limp mode: share of engine power still available
    bool brakeFailure = false;     // service brakes almost gone (fluid loss); handbrake still works
    // Defects found (or missed) on the pre-drive check (predrive.h, docs/PREDRIVE.md). They are set
    // again every tick while the defect is present, so clear_faults alone does not fix them.
    bool batteryFlat = false;      // the starter does not turn the engine
    bool lightsFailed = false;     // head lamps and main beam stay dark
    bool indicatorsFailed = false; // indicators and hazard lamps do not flash
    bool hornFailed = false, wipersFailed = false;
    double brakeFluidFactor = 1.0; // low or leaking brake fluid: share of braking left
    double handbrakeFactor = 1.0;  // parking brake that does not hold: share of its torque left
    bool chargingFault = false;    // alternator not charging: the charging lamp stays on
    bool any() const {
        return brakeFade < 0.999 || brakeFadeTarget < 0.999 || steeringAssistLoss || absFailure || oilPressureWarning || overheatWarning ||
               engineFailure || stuckThrottle > 0 || powerFactor < 0.999 || brakeFailure || batteryFlat || lightsFailed ||
               indicatorsFailed || hornFailed || wipersFailed || brakeFluidFactor < 0.999 || handbrakeFactor < 0.999 || chargingFault;
    }
};

// State of the fifth-wheel coupling between a tractor and its semi-trailer.
struct HitchState {
    bool coupled = false;              // jaws locked on the kingpin
    double legs = 1.0;                 // landing legs: 1 fully down, 0 fully up
    double legsTarget = 1.0;
    bool linesConnected = false;       // air (emergency/service) and electrical lines
    bool trailerBrake = true;          // trailer parking brake valve applied
    double articulation = 0;           // tractor yaw - trailer yaw [rad], + = tractor turned left of the trailer
    double articulationRate = 0;       // [rad/s]
    double kingpinLong = 0, kingpinLat = 0, kingpinDz = 0;   // kingpin relative to the fifth wheel (tractor frame) [m]
    double forceLong = 0;              // hitch force on the trailer along the tractor heading [N] (+ = pulling)
    double forceVert = 0;              // vertical load carried by the fifth wheel [N]
    double engage = 0;                 // 0..1 stiffness blend just after the jaws lock
    bool dropped = false;              // trailer front fell to the ground
    bool onPlate = false;              // uncoupled trailer resting on the fifth wheel plate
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
    void blowout(int wheelIndex);       // sudden tyre blowout (stronger than a puncture, with a pull)
    void repair();
    // Brake servo reserve 0..1 (hydraulic brakes, engine off after an engine failure): each pedal
    // application uses part of the vacuum left in the booster.
    double servoReserve() const { return servoReserve_; }
    // Forces from outside the vehicle (tow ropes, winch cable: recovery.h), set before each physics
    // step and applied once, after the vehicle's own forces.
    void addExternalForce(int node, const Vec3& f) { extForces_.push_back({node, f}); }
    // Nearest chassis nodes to a body-frame point (tow eyes, winch fairlead).
    std::vector<int> nearestChassisNodes(const Vec3& bodyPoint, int count) const;
    // Tyre inflation for all tyres (central tyre inflation, docs/OFFROAD.md), clamped to 40..130 % of
    // the profile pressure. Lower pressure: less sinkage on sand and mud, softer tyres.
    void setTyrePressure(double kpa);
    double tyrePressure() const;
    // One tyre (pre-drive check defects): pressure as a share of the profile pressure, and grip as a
    // share of the healthy tyre's (worn tread).
    void setWheelPressureFactor(int wheel, double factor);
    void setWheelGripFactor(int wheel, double factor);
    double wheelPressureKpa(int wheel) const;
    double wheelSpecKpa(int wheel) const;
    // Fuel (docs/PREDRIVE.md). The engine uses fuel in proportion to the work it does (PROVISIONAL
    // specific consumption); `rate` speeds this up for drills. A dry tank starves the engine: it
    // surges, then stops and will not restart; a diesel that ran dry also needs bleeding.
    double fuelLitres() const { return fuelL_; }
    double fuelTankLitres() const { return prof_.fuelTankL; }
    void setFuel(double litres);
    void setFuelRate(double k) { fuelRate_ = std::max(0.0, k); }
    double fuelRate() const { return fuelRate_; }
    void drainFuel(double litres) { fuelL_ = std::max(0.0, fuelL_ - litres); }
    bool fuelAirlocked() const { return airlock_; }
    void bleedFuel() { airlock_ = false; }
    bool fuelStarved() const { return fuelL_ <= 0.0 || airlock_; }
    double fuelUsedLitres() const { return fuelUsed_; }
    const WaterState& water() const { return water_; }
    // Four-wheel-drive selector (docs/FOURWD.md). setTransferMode engages a mode at once (lesson
    // start, instructor); the driver's selector goes through DriverInputs::transfer and only
    // engages when the rules allow (low range only when stopped with the clutch down).
    const TransferState& transfer() const { return xfer_; }
    bool setTransferMode(int mode);
    void setRearDiffLock(bool on);
    void setRemoteTransfer(int mode, bool rearLocked);   // driver-station display of a host's vehicle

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
    double axleGroupX() const;          // mean x of the non-steered axles (trailer: its axle group centre)

    // ---- articulation (tractor side owns the trailer; a trailer is a towed Vehicle with no driver)
    // Builds the trailer and stands it on its landing legs at world (x, y, heading). With `coupled`
    // the trailer is placed on the fifth wheel, the jaws lock and the legs are wound up.
    void attachTrailer(const VehicleProfile& trailer, const Terrain& t, bool coupled, double x, double y, double headingRad,
                       double kingpinHeight = -1);
    Vehicle* trailer() { return trailer_.get(); }
    const Vehicle* trailer() const { return trailer_.get(); }
    HitchState& hitch() { return hitch_; }
    const HitchState& hitch() const { return hitch_; }
    // Driver/instructor actions on the coupling. Each returns false with a reason when refused.
    bool trailerCommand(const std::string& action, std::string* reason = nullptr);
    Vec3 fifthWheelWorld() const;
    Vec3 kingpinWorld() const;          // trailer only
    // Events since the last call: {"coupled"|"uncoupled"|"high_hitch"|"coupling_strike"|"trailer_dropped"|"jackknife", detail}
    std::vector<std::pair<std::string, std::string>> drainHitchEvents() { auto e = std::move(hitchEvents_); hitchEvents_.clear(); return e; }
    // Towed vehicles: brake demand comes from the tractor's air system.
    void setTowedBrakes(double servicePressure, bool springBrakes) { towService_ = servicePressure; towSpring_ = springBrakes; }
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
    void applyYawCouple(double mz);
    void physicsForces(double dt, const Terrain& t);
    void legForces(const Terrain& t);
    void hitchForces(double dt, const Terrain& t);
    void towedControl(double dt, double time);
    std::unique_ptr<Vehicle> trailer_;
    HitchState hitch_;
    int fifthNode_ = -1, kingpinNode_ = -1;
    std::vector<int> legNodes_;
    double legDown_ = 1.0;             // foot extension below the leg node when fully down [m]
    double legStandOffset_ = 0;        // extra leg extension so the kingpin stands at the wanted height [m]
    double towService_ = 0; bool towSpring_ = true;
    double prevRelRoll_ = 0, prevArtic_ = 0; bool haveArtic_ = false;
    bool releaseLatch_ = false;        // release handle pulled: jaws stay open until the kingpin leaves them
    bool highHitchReported_ = false, strikeReported_ = false, jackknifeActive_ = false;
    double standingFrontZ_ = 0;
    std::vector<std::pair<std::string, std::string>> hitchEvents_;
    void controlUpdateTracked(double dt, double delta);   // tracks.cpp
    void physicsStepTracked(double dt, const Terrain& t);  // tracks.cpp
    TrackState track_;
    WaterState water_;
    TransferState xfer_;
    int lastSelector_ = -1;
    bool lastDiffSwitch_ = false;
    std::vector<int> frontDrive_, rearDrive_;                // driven wheels ahead of / behind the body centre
    std::vector<std::array<int, 2>> rearPairs_;             // left/right wheels of each rear driven axle
    void transferControl(double dt, const DriverInputs& in, double fwdSpeed);
    void applyTransferState();
    void lockWheels(const std::vector<int>& a, const std::vector<int>& b, double capNm, double dt);
    void waterForces(const Terrain& t);                    // water.cpp: buoyancy, drag, depth, wet brakes
    void waterControl(double dt);                          // water.cpp: hydrolock, brake drying (100 Hz)
    VehicleProfile prof_;
    SoftBody body_;
    std::vector<Wheel> wheels_;
    Powertrain pt_;
    Faults faults_;
    double servoReserve_ = 1.0;
    double fuelL_ = 80, fuelRate_ = 1.0, fuelUsed_ = 0;
    bool airlock_ = false;
    bool servoPedalDown_ = false;
    std::vector<std::pair<int, Vec3>> extForces_;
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
