// IDS Engine - engine, clutch / torque converter, gearbox, differential, brakes, air system.
#pragma once
#include <string>
#include <vector>
#include "ids/json.h"
#include "ids/math.h"

namespace ids {

struct EngineParams {
    Curve torqueCurve;          // full-load torque [Nm] vs rpm
    double idleRpm = 750, stallRpm = 380, redlineRpm = 4200, limiterRpm = 4400;
    double inertia = 0.25;      // kg m^2 (flywheel + rotating parts)
    double frictionTorque = 18, frictionPerRpm = 0.006;  // Nm, Nm/rpm
    double engineBrakeTorque = 45;   // extra drag at closed throttle at redline [Nm]
    double starterTorque = 90, starterMaxRpm = 280, fireRpm = 220;
    bool diesel = true;
};

enum class TransmissionType { Manual, Automatic };

struct GearboxParams {
    TransmissionType type = TransmissionType::Manual;
    std::vector<double> forward;     // ratios for gears 1..n
    double reverse = -4.2;
    double finalDrive = 4.1;
    double efficiency = 0.92;
    double inertia = 0.05;
    double clutchMaxTorque = 700;    // Nm at full engagement
    double upshiftRpm = 2800, downshiftRpm = 1300;  // automatic schedule (at light throttle these scale down)
    double converterStallRatio = 2.0;              // torque multiplication at stall
    double converterK = 0.008;                     // Nm / (rad/s)^2 capacity
};

struct BrakeParams {
    double maxTorqueFront = 3000, maxTorqueRear = 2000;  // per wheel at full pedal [Nm]
    double handbrakeTorque = 1800;                        // per rear wheel
    double lagTime = 0.06;                                // hydraulic ~0.06 s, air ~0.3 s
    bool abs = true;
    bool airBrakes = false;
    double airCapacityBar = 8.5, airWarningBar = 5.5, springBrakeBar = 4.0;
};

// State of the whole powertrain exposed for instruments, telemetry and scoring.
struct PowertrainState {
    bool ignition = false, running = false, cranking = false, stalledEvent = false;
    double engineRpm = 0, engineOmega = 0, engineTorque = 0, throttleEff = 0;
    double grossPowerW = 0;       // power the combustion makes (incl. friction), for fuel use
    int gear = 0;                 // -1 reverse, 0 neutral, 1..n forward
    char autoMode = 'P';          // P R N D for automatics
    double clutchTorque = 0, clutchSlip = 0;
    bool gearGrind = false;       // set for one control tick when a shift is refused
    double brakePressure = 0;     // 0..1 after lag
    double airPressureBar = 8.0;
    bool lowAirWarning = false, springBrakesApplied = false;
};

class Powertrain {
public:
    void configure(const EngineParams& e, const GearboxParams& g, const BrakeParams& b);

    // Called at control rate (100 Hz) with driver commands.
    void controlUpdate(double dt, double throttle, double clutchPedal, double brakePedal, int requestedGear,
                       bool shiftUp, bool shiftDown, char autoRequest, bool ignition, bool starter,
                       double vehicleSpeed, double brakeFadeFactor);

    // Called at physics rate. wheelOmegaAvg: mean speed of driven wheels; loadTorque: sum of
    // non-drive torques on driven wheels (tyre + rolling); drivenInertia: sum of driven wheel inertia.
    // Returns total drive torque delivered to the driven axle(s) (to be split by the differential).
    double physicsStep(double dt, double wheelOmegaAvg, double loadTorque, double drivenInertia);

    double totalRatio() const;
    int forwardGears() const { return static_cast<int>(gb_.forward.size()); }
    const PowertrainState& state() const { return s_; }
    PowertrainState& state() { return s_; }
    const EngineParams& engine() const { return eng_; }
    const GearboxParams& gearbox() const { return gb_; }
    const BrakeParams& brakes() const { return br_; }
    void forceStall() { s_.running = false; }
    // Engine failure fault: the starter still cranks but the engine never fires.
    void setNoFire(bool on) { noFire_ = on; }
    // Extra torque drawn from the crankshaft by an auxiliary drive (tracked-vehicle steering
    // unit), applied in the next physicsStep [N m at engine speed].
    void setAuxLoad(double torque) { auxLoad_ = torque; }
    // Transfer-case reduction between the gearbox and the axles (1 high range, >1 low range).
    void setTransferRatio(double r) { xfer_ = r > 0 ? r : 1.0; }
    double transferRatio() const { return xfer_; }
    void reset();

private:
    void autoShift(double vehicleSpeed, double throttle);
    EngineParams eng_;
    GearboxParams gb_;
    BrakeParams br_;
    PowertrainState s_;
    double throttleCmd_ = 0, clutchEngage_ = 1, brakeCmd_ = 0;
    double auxLoad_ = 0;
    double xfer_ = 1.0;
    double shiftTimer_ = 0, startGrace_ = 0;
    bool noFire_ = false;
    bool prevUp_ = false, prevDown_ = false, prevStarter_ = false;
    int prevRequested_ = 0;
};

}  // namespace ids
