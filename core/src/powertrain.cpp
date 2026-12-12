#include "ids/powertrain.h"

namespace ids {

static constexpr double kRpmToRad = 2.0 * kPi / 60.0;

void Powertrain::configure(const EngineParams& e, const GearboxParams& g, const BrakeParams& b) {
    eng_ = e; gb_ = g; br_ = b;
    reset();
}

void Powertrain::reset() {
    s_ = PowertrainState{};
    s_.airPressureBar = br_.airBrakes ? br_.airCapacityBar : 0;
    s_.autoMode = gb_.type == TransmissionType::Automatic ? 'P' : 'N';
    throttleCmd_ = 0; clutchEngage_ = 1; brakeCmd_ = 0; shiftTimer_ = 0;
}

double Powertrain::totalRatio() const {
    double r = 0;
    if (s_.gear > 0 && s_.gear <= static_cast<int>(gb_.forward.size())) r = gb_.forward[s_.gear - 1];
    else if (s_.gear < 0) r = gb_.reverse;
    return r * gb_.finalDrive * xfer_;
}

void Powertrain::autoShift(double vehicleSpeed, double throttle) {
    (void)vehicleSpeed;
    if (shiftTimer_ > 0) return;
    int n = static_cast<int>(gb_.forward.size());
    double up = lerp(gb_.downshiftRpm + 300, gb_.upshiftRpm, clamp(throttle, 0, 1));
    double down = lerp(gb_.downshiftRpm * 0.8, gb_.downshiftRpm * 1.25, clamp(throttle, 0, 1));
    auto power = [&](double rpm) { return eng_.torqueCurve.eval(rpm) * rpm; };
    // In the torque-converter gears of heavy vehicles the converter can slip a lot at full load;
    // there the shift is scheduled on turbine (gearbox input) speed instead of engine speed.
    bool conv = s_.gear >= 1 && s_.gear < 3;
    double inRpm = s_.engineRpm * (1.0 - s_.clutchSlip);
    if (throttle > 0.85) {
        // Wide-open throttle (kickdown): hold each gear towards the redline and pick the gear that
        // gives the most engine power, as a real automatic does under full load.
        if (s_.gear > 1 && s_.gear <= n) {
            double rpmLower = s_.engineRpm * gb_.forward[static_cast<std::size_t>(s_.gear - 2)] / gb_.forward[static_cast<std::size_t>(s_.gear - 1)];
            if (rpmLower < 0.92 * eng_.redlineRpm && power(rpmLower) > 1.08 * power(s_.engineRpm)) { --s_.gear; shiftTimer_ = 0.8; return; }
        }
        if (s_.gear >= 1 && s_.gear < n && (s_.clutchSlip < 0.15 || (conv && inRpm > 0.8 * eng_.redlineRpm))) {
            double rpmUpper = s_.engineRpm * gb_.forward[static_cast<std::size_t>(s_.gear)] / gb_.forward[static_cast<std::size_t>(s_.gear - 1)];
            bool morePower = s_.engineRpm > 0.8 * eng_.redlineRpm && power(rpmUpper) >= power(s_.engineRpm);
            if (morePower || s_.engineRpm > 0.98 * eng_.limiterRpm || (conv && s_.clutchSlip >= 0.15)) { ++s_.gear; shiftTimer_ = 0.6; }
        }
        return;
    }
    if (s_.gear >= 1 && s_.gear < n && ((s_.engineRpm > up && s_.clutchSlip < 0.15) || (conv && s_.clutchSlip >= 0.15 && inRpm > up))) { ++s_.gear; shiftTimer_ = 0.6; }
    else if (s_.gear > 1 && s_.engineRpm < down) { --s_.gear; shiftTimer_ = 0.6; }
}

void Powertrain::controlUpdate(double dt, double throttle, double clutchPedal, double brakePedal, int requestedGear,
                               bool shiftUp, bool shiftDown, char autoRequest, bool ignition, bool starter,
                               double vehicleSpeed, double brakeFadeFactor) {
    s_.gearGrind = false;
    s_.stalledEvent = false;
    s_.ignition = ignition;
    if (!ignition) { s_.running = false; s_.cranking = false; }
    s_.cranking = ignition && starter && !s_.running;
    throttleCmd_ = clamp(throttle, 0, 1);
    shiftTimer_ = std::max(0.0, shiftTimer_ - dt);

    if (gb_.type == TransmissionType::Manual) {
        clutchEngage_ = 1.0 - clamp(clutchPedal, 0, 1);
        int n = static_cast<int>(gb_.forward.size());
        int target = s_.gear;
        bool edgeUp = shiftUp && !prevUp_, edgeDown = shiftDown && !prevDown_;
        if (requestedGear != prevRequested_) target = requestedGear;  // H-pattern
        if (edgeUp) target = std::min(n, s_.gear + 1);
        if (edgeDown) target = std::max(-1, s_.gear - 1);
        if (target != s_.gear) {
            // Engaging a gear requires the clutch to be (nearly) down unless moving to neutral.
            if (target == 0 || clutchPedal > 0.75 || !s_.running) s_.gear = target;
            else { s_.gearGrind = true; s_.gear = 0; }
        }
        prevRequested_ = requestedGear;
    } else {
        // Automatic: P R N D selector; D shifts on its own schedule.
        if (autoRequest && autoRequest != s_.autoMode) {
            bool allowed = std::fabs(vehicleSpeed) < 1.5 || autoRequest == 'N' || (autoRequest == 'D' && s_.autoMode == 'N');
            if (s_.autoMode == 'P' && brakePedal < 0.2) allowed = false;  // brake-shift interlock out of park
            if (allowed) {
                s_.autoMode = autoRequest;
                if (autoRequest == 'D') s_.gear = 1;
                else if (autoRequest == 'R') s_.gear = -1;
                else s_.gear = 0;
            } else s_.gearGrind = true;
        }
        if (s_.autoMode == 'D') autoShift(vehicleSpeed, throttle);
        clutchEngage_ = 1.0;
    }
    prevUp_ = shiftUp; prevDown_ = shiftDown; prevStarter_ = starter;

    // Brake system with actuation lag and fade fault.
    double cmd = clamp(brakePedal, 0, 1);
    if (br_.airBrakes) {
        if (s_.running) s_.airPressureBar = std::min(br_.airCapacityBar, s_.airPressureBar + 0.15 * dt);
        if (cmd > brakeCmd_ + 0.05) s_.airPressureBar -= (cmd - brakeCmd_) * 0.25;  // consumption per application
        s_.airPressureBar = std::max(0.0, s_.airPressureBar);
        s_.lowAirWarning = s_.airPressureBar < br_.airWarningBar;
        s_.springBrakesApplied = s_.airPressureBar < br_.springBrakeBar;
        cmd *= clamp(s_.airPressureBar / br_.airWarningBar, 0.0, 1.0);
    }
    brakeCmd_ = clamp(brakePedal, 0, 1);
    double a = 1.0 - std::exp(-dt / std::max(1e-3, br_.lagTime));
    s_.brakePressure += (cmd * brakeFadeFactor - s_.brakePressure) * a;
}

double Powertrain::physicsStep(double dt, double wheelOmegaAvg, double loadTorque, double drivenInertia) {
    double rpm = s_.engineOmega / kRpmToRad;
    // Engine torque production.
    double thr = throttleCmd_;
    if (s_.running) {
        if (rpm < eng_.idleRpm) thr = std::max(thr, clamp((eng_.idleRpm - rpm) / 150.0, 0.0, startGrace_ > 0 ? 0.6 : 0.35));  // idle governor
        if (rpm > eng_.limiterRpm) thr = 0;
    } else thr = 0;
    s_.throttleEff = thr;
    double full = eng_.torqueCurve.eval(rpm);
    double friction = eng_.frictionTorque + eng_.frictionPerRpm * rpm;
    double pumping = (1.0 - thr) * eng_.engineBrakeTorque * clamp(rpm / eng_.redlineRpm, 0.0, 1.2);
    double te = (s_.running ? thr * (full + friction) : 0) - (s_.engineOmega > 0 ? friction + pumping : 0);
    s_.grossPowerW = s_.running ? std::max(0.0, thr * (full + friction) * s_.engineOmega) : 0.0;
    if (s_.cranking && rpm < eng_.starterMaxRpm) te += eng_.starterTorque;
    if (s_.engineOmega > 0) te -= auxLoad_;
    s_.engineTorque = te;

    // Clutch / converter coupling.
    double ratio = totalRatio();
    double tc = 0;
    if (ratio != 0) {
        double omegaIn = wheelOmegaAvg * ratio;              // gearbox input shaft speed
        double inIn = gb_.inertia + drivenInertia / (ratio * ratio);  // input-side reflected inertia
        double tLoadIn = loadTorque / ratio;                 // load reflected to input
        if (gb_.type == TransmissionType::Manual || s_.gear >= 3) {
            // Lock-up / friction clutch: torque needed to synchronise in one step, capped by capacity.
            double cap = gb_.clutchMaxTorque * clutchEngage_ * clutchEngage_;
            double sync = (s_.engineOmega - omegaIn + dt * (te / eng_.inertia - tLoadIn / inIn)) / (dt * (1.0 / eng_.inertia + 1.0 / inIn));
            tc = clamp(sync, -cap, cap);
        } else {
            // Hydrodynamic torque converter for low gears.
            double we = std::max(0.0, s_.engineOmega);
            double sr = we > 1 ? clamp(omegaIn / we, -1.0, 1.0) : 0;
            tc = gb_.converterK * we * we * (1.0 - sr) * (1.0 - sr) * (sr < 1 ? 1 : -1);
            tc += 0.02 * (s_.engineOmega - omegaIn);  // small viscous term keeps the coupling smooth
        }
        s_.clutchSlip = std::fabs(s_.engineOmega) > 1 ? std::fabs(s_.engineOmega - omegaIn) / std::fabs(s_.engineOmega) : 0;
    } else s_.clutchSlip = 1;
    s_.clutchTorque = tc;

    s_.engineOmega += (te - tc) / eng_.inertia * dt;
    if (s_.engineOmega < 0) s_.engineOmega = 0;
    s_.engineRpm = s_.engineOmega / kRpmToRad;

    if (s_.cranking && s_.engineRpm > eng_.fireRpm && s_.ignition && !noFire_) { s_.running = true; s_.cranking = false; startGrace_ = 1.5; }
    startGrace_ = std::max(0.0, startGrace_ - dt);
    if (s_.running && startGrace_ <= 0 && s_.engineRpm < eng_.stallRpm) { s_.running = false; s_.stalledEvent = true; }

    double mult = 1.0;
    if (gb_.type == TransmissionType::Automatic && s_.gear < 3 && s_.gear != 0) {
        double we = std::max(1.0, s_.engineOmega);
        double sr = clamp(wheelOmegaAvg * ratio / we, 0.0, 1.0);
        mult = 1.0 + (gb_.converterStallRatio - 1.0) * (1.0 - sr);
    }
    return tc * ratio * gb_.efficiency * mult;
}

}  // namespace ids
