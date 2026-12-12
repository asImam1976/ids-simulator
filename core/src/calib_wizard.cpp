#include "ids/calib_wizard.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace ids {

namespace {
constexpr double kRange = 65535.0;   // full span of an SDL axis
using S = CalibrationWizard::Step;
const S kOrder[] = {S::Release, S::SteerLeft, S::SteerRight, S::Throttle, S::Brake, S::Clutch, S::Handbrake,
                    S::Gear1, S::Gear2, S::Gear3, S::Gear4, S::Gear5, S::Gear6, S::GearR,
                    S::Starter, S::IndicatorLeft, S::IndicatorRight, S::Horn, S::Done};
constexpr int kOrderLen = sizeof(kOrder) / sizeof(kOrder[0]);

bool isAxisStep(S s) { return s == S::SteerLeft || s == S::SteerRight || s == S::Throttle || s == S::Brake || s == S::Clutch || s == S::Handbrake; }

// Profile button name for a button step.
const char* buttonName(S s) {
    switch (s) {
        case S::Gear1: return "gear1"; case S::Gear2: return "gear2"; case S::Gear3: return "gear3";
        case S::Gear4: return "gear4"; case S::Gear5: return "gear5"; case S::Gear6: return "gear6";
        case S::GearR: return "gearR"; case S::Starter: return "starter";
        case S::IndicatorLeft: return "indicator_left"; case S::IndicatorRight: return "indicator_right";
        case S::Horn: return "horn";
        default: return "";
    }
}

const char* label(S s) {
    switch (s) {
        case S::Throttle: return "Throttle"; case S::Brake: return "Brake"; case S::Clutch: return "Clutch";
        case S::Handbrake: return "Handbrake"; case S::Gear1: return "1st gear"; case S::Gear2: return "2nd gear";
        case S::Gear3: return "3rd gear"; case S::Gear4: return "4th gear"; case S::Gear5: return "5th gear";
        case S::Gear6: return "6th gear"; case S::GearR: return "Reverse"; case S::Starter: return "Starter";
        case S::IndicatorLeft: return "Left indicator"; case S::IndicatorRight: return "Right indicator";
        case S::Horn: return "Horn";
        default: return "";
    }
}

// Buttons the wizard asks about: bindings for them in the old profile are replaced.
const char* kAsked[] = {"gear1", "gear2", "gear3", "gear4", "gear5", "gear6", "gear7", "gear8", "gearR",
                        "starter", "indicator_left", "indicator_right", "horn", "handbrake_button"};
}  // namespace

CalibrationWizard::CalibrationWizard(const CalibrationProfile& base) : base_(base) { restart(); }

void CalibrationWizard::restart() {
    out_ = base_;
    out_.steeringInvert = false;
    for (AxisCalibration* a : {&out_.steering, &out_.throttle, &out_.brake, &out_.clutch, &out_.handbrake}) {
        a->axis = -1; a->deviceGuid.clear(); a->invert = false;
    }
    out_.steering.deadzoneLow = out_.steering.deadzoneHigh = 0;
    // An empty device in the old profile meant "the first joystick found", which picks the wrong
    // device on a rig with separate pedals, shifter and handbrake: those bindings are dropped, as
    // are the ones this wizard asks for again.
    for (auto it = out_.buttons.begin(); it != out_.buttons.end();) {
        bool asked = false;
        for (const char* k : kAsked) if (it->first == k) asked = true;
        if (asked || it->second.deviceGuid.empty() || it->second.deviceGuid == "*") it = out_.buttons.erase(it);
        else ++it;
    }
    step_ = S::Release;
    rest_.clear(); restBtn_.clear(); prev_.clear(); still_ = 0;
    cand_ = AxisRef{}; candBtn_ = ButtonRef{}; hold_ = 0; peak_ = 0; awaitRelease_ = false;
    steer_ = AxisRef{}; steerLeft_ = 0;
    usedAxes_.clear(); usedButtons_.clear(); lines_.clear(); live_.clear(); noDevices_ = false;
}

int CalibrationWizard::stepCount() { return kOrderLen - 1; }

int CalibrationWizard::stepNumber() const {
    for (int i = 0; i < kOrderLen; ++i) if (kOrder[i] == step_) return std::min(i + 1, stepCount());
    return stepCount();
}

const char* CalibrationWizard::stepKey(Step s) {
    switch (s) {
        case S::Release: return "release"; case S::SteerLeft: return "steer_left"; case S::SteerRight: return "steer_right";
        case S::Throttle: return "throttle"; case S::Brake: return "brake"; case S::Clutch: return "clutch";
        case S::Handbrake: return "handbrake"; case S::Gear1: return "gear1"; case S::Gear2: return "gear2";
        case S::Gear3: return "gear3"; case S::Gear4: return "gear4"; case S::Gear5: return "gear5";
        case S::Gear6: return "gear6"; case S::GearR: return "gearR"; case S::Starter: return "starter";
        case S::IndicatorLeft: return "indicator_left"; case S::IndicatorRight: return "indicator_right";
        case S::Horn: return "horn"; case S::Done: return "done";
    }
    return "";
}

double CalibrationWizard::holdProgress() const {
    if (step_ == S::Release) return std::min(1.0, still_ / kRestStill);
    if (awaitRelease_) return 1.0;
    return std::min(1.0, hold_ / (isAxisStep(step_) ? kHoldAxis : kHoldButton));
}

bool CalibrationWizard::canSkip() const { return step_ != S::Release && step_ != S::Done; }

bool CalibrationWizard::skip() {
    if (!canSkip()) return false;
    if (step_ == S::SteerLeft || step_ == S::SteerRight) { step_ = S::SteerRight; lines_.push_back("Steering: not set (keyboard steers)"); }
    else if (step_ == S::Gear1) { step_ = S::GearR; lines_.push_back("Gear lever: none (keyboard 1-6, R, N or paddles)"); }
    else if (isAxisStep(step_)) lines_.push_back(std::string(label(step_)) + ": not set");
    advance();
    return true;
}

void CalibrationWizard::advance() {
    for (int i = 0; i + 1 < kOrderLen; ++i)
        if (kOrder[i] == step_) { step_ = kOrder[i + 1]; break; }
    cand_ = AxisRef{}; candBtn_ = ButtonRef{}; hold_ = 0; peak_ = 0; awaitRelease_ = false;
}

double CalibrationWizard::rest(const std::string& guid, int axis) const {
    auto it = rest_.find(guid);
    if (it == rest_.end() || axis < 0 || axis >= static_cast<int>(it->second.size())) return NAN;
    return it->second[static_cast<std::size_t>(axis)];
}
bool CalibrationWizard::restButton(const std::string& guid, int b) const {
    auto it = restBtn_.find(guid);
    if (it == restBtn_.end() || b < 0 || b >= static_cast<int>(it->second.size())) return false;
    return it->second[static_cast<std::size_t>(b)];
}
bool CalibrationWizard::axisUsed(const std::string& g, int a) const {
    return std::find(usedAxes_.begin(), usedAxes_.end(), std::make_pair(g, a)) != usedAxes_.end();
}
bool CalibrationWizard::buttonUsed(const std::string& g, int b) const {
    return std::find(usedButtons_.begin(), usedButtons_.end(), std::make_pair(g, b)) != usedButtons_.end();
}

void CalibrationWizard::update(const std::vector<RawDeviceState>& devs, double dt) {
    std::vector<RawDeviceState> live;
    for (auto& d : devs) if (d.connected) live.push_back(d);
    noDevices_ = live.empty();
    if (step_ == S::Done) return;
    if (noDevices_) { still_ = 0; live_.clear(); return; }
    if (step_ == S::Release) updateRelease(live, dt);
    else if (isAxisStep(step_)) updateAxis(live, dt);
    else updateButton(live, dt);
}

void CalibrationWizard::updateRelease(const std::vector<RawDeviceState>& devs, double dt) {
    bool moving = false;
    if (devs.size() != prev_.size()) moving = true;
    for (auto& d : devs) {
        auto it = prev_.find(d.guid);
        if (it == prev_.end() || it->second.size() != d.axes.size()) { moving = true; continue; }
        for (std::size_t a = 0; a < d.axes.size(); ++a)
            if (std::fabs(d.axes[a] - it->second[a]) > 0.01 * kRange) moving = true;
    }
    prev_.clear();
    for (auto& d : devs) prev_[d.guid] = d.axes;
    still_ = moving ? 0 : still_ + dt;
    live_.clear();
    if (still_ < kRestStill) return;
    rest_.clear(); restBtn_.clear();
    for (auto& d : devs) { rest_[d.guid] = d.axes; restBtn_[d.guid] = d.buttons; }
    advance();
}

void CalibrationWizard::setAxis(AxisCalibration& a, const AxisRef& r, double rawRest, double rawPressed) {
    a.deviceGuid = r.guid; a.axis = r.axis; a.rawMin = rawRest; a.rawMax = rawPressed; a.invert = false;
    usedAxes_.push_back({r.guid, r.axis});
    char b[256];
    std::snprintf(b, sizeof b, "%s: %s, axis %d (rest %.0f, pressed %.0f)", label(step_), r.name.c_str(), r.axis, rawRest, rawPressed);
    lines_.push_back(b);
}

void CalibrationWizard::updateAxis(const std::vector<RawDeviceState>& devs, double dt) {
    // Waiting for the captured control to be let go before the next instruction.
    if (awaitRelease_ && step_ == S::Handbrake && candBtn_.button >= 0) { updateButton(devs, dt); return; }
    if (awaitRelease_) {
        const AxisRef& r = step_ == S::SteerLeft ? steer_ : cand_;
        for (auto& d : devs) {
            if (d.guid != r.guid || r.axis >= static_cast<int>(d.axes.size())) continue;
            double v = d.axes[static_cast<std::size_t>(r.axis)], r0 = rest(r.guid, r.axis);
            double dir = (peak_ >= r0) ? 1.0 : -1.0;
            if ((v - r0) * dir < kRestBand * kRange) {
                // A pedal can rest further back than the learned value (some drivers report 0
                // until the axis first moves): the true rest becomes raw_min.
                AxisCalibration* a = step_ == S::Throttle ? &out_.throttle : step_ == S::Brake ? &out_.brake
                                   : step_ == S::Clutch ? &out_.clutch : step_ == S::Handbrake ? &out_.handbrake : nullptr;
                if (a && a->axis == r.axis && a->deviceGuid == r.guid && (v - a->rawMin) * dir < 0) a->rawMin = v;
                advance();
            }
            return;
        }
        advance();   // the device went away: carry on
        return;
    }
    if (step_ == S::Handbrake) {   // a handbrake can be a button (switch at full pull) instead of an axis
        for (auto& d : devs)
            for (std::size_t b = 0; b < d.buttons.size(); ++b)
                if (d.buttons[b] && !restButton(d.guid, static_cast<int>(b)) && !buttonUsed(d.guid, static_cast<int>(b))) {
                    updateButton(devs, dt);
                    return;
                }
        if (candBtn_.button >= 0) { candBtn_ = ButtonRef{}; hold_ = 0; }
    }
    // The axis furthest from its rest value.
    AxisRef best; double bestDev = 0, bestV = 0;
    for (auto& d : devs) {
        for (std::size_t a = 0; a < d.axes.size(); ++a) {
            int ai = static_cast<int>(a);
            double r0 = rest(d.guid, ai);
            if (std::isnan(r0)) continue;
            if (step_ == S::SteerRight) {
                if (d.guid != steer_.guid || ai != steer_.axis) continue;
                if ((d.axes[a] - r0) * (steerLeft_ - r0) >= 0) continue;   // must be the other way from left
            } else if (axisUsed(d.guid, ai)) continue;
            double dev = std::fabs(d.axes[a] - r0) / kRange;
            if (dev > bestDev) { bestDev = dev; best = AxisRef{d.guid, d.name, ai}; bestV = d.axes[a]; }
        }
    }
    live_.clear();
    if (bestDev > 0.05) {
        char b[200]; std::snprintf(b, sizeof b, "%s - axis %d (%.0f%%)", best.name.c_str(), best.axis, bestDev * 100);
        live_ = b;
    }
    if (bestDev < kAxisMove) { cand_ = AxisRef{}; hold_ = 0; return; }
    if (best.guid != cand_.guid || best.axis != cand_.axis) { cand_ = best; hold_ = 0; peak_ = bestV; }
    double r0 = rest(cand_.guid, cand_.axis);
    if (std::fabs(bestV - r0) > std::fabs(peak_ - r0)) peak_ = bestV;
    hold_ += dt;
    if (hold_ < kHoldAxis) return;
    // captured
    switch (step_) {
        case S::SteerLeft:
            steer_ = cand_; steerLeft_ = peak_;
            break;
        case S::SteerRight: {
            out_.steering.deviceGuid = steer_.guid; out_.steering.axis = steer_.axis;
            out_.steering.rawMin = steerLeft_; out_.steering.rawMax = peak_; out_.steering.invert = false;
            usedAxes_.push_back({steer_.guid, steer_.axis});
            char b[256];
            std::snprintf(b, sizeof b, "Steering: %s, axis %d (full left %.0f, full right %.0f)", steer_.name.c_str(), steer_.axis, steerLeft_, peak_);
            lines_.push_back(b);
            break;
        }
        case S::Throttle: setAxis(out_.throttle, cand_, r0, peak_); break;
        case S::Brake: setAxis(out_.brake, cand_, r0, peak_); break;
        case S::Clutch: setAxis(out_.clutch, cand_, r0, peak_); break;
        case S::Handbrake: setAxis(out_.handbrake, cand_, r0, peak_); out_.buttons.erase("handbrake_button"); break;
        default: break;
    }
    awaitRelease_ = true;
}

void CalibrationWizard::setButton(const std::string& name, const ButtonRef& r) {
    out_.buttons[name] = ButtonBinding{r.guid, r.button};
    usedButtons_.push_back({r.guid, r.button});
    char b[256];
    std::snprintf(b, sizeof b, "%s: %s, button %d", label(step_), r.name.c_str(), r.button);
    lines_.push_back(b);
}

void CalibrationWizard::updateButton(const std::vector<RawDeviceState>& devs, double dt) {
    if (awaitRelease_) {
        for (auto& d : devs) {
            if (d.guid != candBtn_.guid) continue;
            if (candBtn_.button >= static_cast<int>(d.buttons.size()) || !d.buttons[static_cast<std::size_t>(candBtn_.button)]) advance();
            return;
        }
        advance();
        return;
    }
    ButtonRef found;
    for (auto& d : devs) {
        for (std::size_t b = 0; b < d.buttons.size() && found.button < 0; ++b) {
            int bi = static_cast<int>(b);
            if (d.buttons[b] && !restButton(d.guid, bi) && !buttonUsed(d.guid, bi)) found = ButtonRef{d.guid, d.name, bi};
        }
        if (found.button >= 0) break;
    }
    live_.clear();
    if (found.button < 0) { candBtn_ = ButtonRef{}; hold_ = 0; return; }
    live_ = found.name + " - button " + std::to_string(found.button);
    if (found.guid != candBtn_.guid || found.button != candBtn_.button) { candBtn_ = found; hold_ = 0; }
    hold_ += dt;
    if (hold_ < kHoldButton) return;
    if (step_ == S::Handbrake) {
        setButton("handbrake_button", candBtn_);
        out_.handbrake.axis = -1; out_.handbrake.deviceGuid.clear();
    } else setButton(buttonName(step_), candBtn_);
    awaitRelease_ = true;
}

std::vector<std::string> CalibrationWizard::summary() const { return lines_; }

std::vector<std::string> suspiciousRestReadings(const DriverInputs& in, double wheelRotationDeg) {
    std::vector<std::string> out;
    if (std::fabs(in.steeringWheelDeg) > 0.4 * 0.5 * std::max(90.0, wheelRotationDeg)) out.push_back("steering");
    if (in.throttle > 0.5) out.push_back("throttle");
    if (in.brake > 0.5) out.push_back("brake");
    if (in.clutch > 0.5) out.push_back("clutch");
    return out;
}

}  // namespace ids
