// IDS Engine - guided calibration of a station's wheel, pedals, handbrake and shifter.
//
// The station shows one instruction at a time ("press the throttle fully and hold it") and the
// wizard finds, from the raw device snapshots, which device and axis moved and in which direction.
// The rest value becomes raw_min and the pressed value raw_max, so axes that read backwards
// (many rudder pedals and loose pedal sets rest at the top of their range) come out right without
// anybody knowing about inversion. Steering is taken from full left and full right.
//
// The wizard is backend independent: it only sees RawDeviceState, so it runs in the unit tests.
#pragma once
#include <map>
#include <string>
#include <utility>
#include <vector>
#include "ids/input.h"

namespace ids {

class CalibrationWizard {
public:
    enum class Step {
        Release,                               // hands and feet off: learn the rest values
        SteerLeft, SteerRight,                 // turn fully left / right and hold
        Throttle, Brake, Clutch, Handbrake,    // press fully and hold (clutch, handbrake optional)
        Gear1, Gear2, Gear3, Gear4, Gear5, Gear6, GearR,   // H-shifter positions (optional)
        Starter, IndicatorLeft, IndicatorRight, Horn,      // buttons (optional)
        Done
    };

    // `base` supplies the settings the wizard does not measure (wheel rotation, force feedback,
    // brake response curve, deadzones, other button bindings).
    explicit CalibrationWizard(const CalibrationProfile& base);

    // Feed one frame of device states. dt in seconds.
    void update(const std::vector<RawDeviceState>& devices, double dt);
    // Skip the current step (only optional steps; skipping 1st gear skips the whole shifter).
    bool skip();
    bool canSkip() const;
    // Start again from the release step.
    void restart();

    Step step() const { return step_; }
    bool done() const { return step_ == Step::Done; }
    bool waitingForRelease() const { return awaitRelease_; }   // captured; waiting for the control to be let go
    double holdProgress() const;                               // 0..1 of the hold time on the current step
    int stepNumber() const;                                    // 1-based position for "step 3 of 19"
    static int stepCount();
    static const char* stepKey(Step s);                        // short id for screen text: "throttle", "gear1", ...
    std::string stepKey() const { return stepKey(step_); }
    // What the wizard sees moving right now ("Saitek Pro Flight Rudder Pedals - axis 2"), empty if nothing.
    const std::string& live() const { return live_; }
    // One line per captured control, for the summary screen.
    std::vector<std::string> summary() const;
    bool noDevices() const { return noDevices_; }

    // The finished profile (valid once done(); before that it holds what has been captured so far).
    const CalibrationProfile& result() const { return out_; }

    // Thresholds, as a fraction of the full raw range (65535 for SDL axes).
    static constexpr double kAxisMove = 0.20;   // an axis must move this far from rest to count
    static constexpr double kRestBand = 0.08;   // ... and come back within this of rest to count as let go
    static constexpr double kHoldAxis = 0.8;    // seconds held to capture an axis
    static constexpr double kHoldButton = 0.4;  // seconds held to capture a button
    static constexpr double kRestStill = 1.2;   // seconds with nothing moving to learn the rest values

private:
    struct AxisRef { std::string guid, name; int axis = -1; };
    struct ButtonRef { std::string guid, name; int button = -1; };

    void advance();
    void updateRelease(const std::vector<RawDeviceState>& devs, double dt);
    void updateAxis(const std::vector<RawDeviceState>& devs, double dt);
    void updateButton(const std::vector<RawDeviceState>& devs, double dt);
    bool axisUsed(const std::string& guid, int axis) const;
    bool buttonUsed(const std::string& guid, int button) const;
    double rest(const std::string& guid, int axis) const;
    bool restButton(const std::string& guid, int button) const;
    void setAxis(AxisCalibration& a, const AxisRef& r, double rawRest, double rawPressed);
    void setButton(const std::string& name, const ButtonRef& r);

    CalibrationProfile base_, out_;
    Step step_ = Step::Release;
    std::map<std::string, std::vector<double>> rest_;      // guid -> rest axis values
    std::map<std::string, std::vector<bool>> restBtn_;     // guid -> buttons held at rest (ignored later)
    std::map<std::string, std::vector<double>> prev_;      // previous frame, for the stillness check
    double still_ = 0;
    // current axis/button candidate
    AxisRef cand_; ButtonRef candBtn_;
    double hold_ = 0, peak_ = 0;      // peak = raw value furthest from rest during the hold
    bool awaitRelease_ = false;
    AxisRef steer_; double steerLeft_ = 0;
    std::vector<std::pair<std::string, int>> usedAxes_, usedButtons_;
    std::vector<std::string> lines_;
    std::string live_;
    bool noDevices_ = false;
};

// Readings that look wrong with nobody touching the controls: a pedal more than half pressed or the
// wheel more than 40 % of the way to full lock. Returns the control names ("steering", "throttle",
// "brake", "clutch"); empty when the rest readings look sensible.
std::vector<std::string> suspiciousRestReadings(const DriverInputs& in, double wheelRotationDeg);

}  // namespace ids
