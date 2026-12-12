#include "ids/input.h"
#include <algorithm>
#include <cmath>
#include "ids/math.h"

namespace ids {

Json DriverInputs::toJson() const {
    Json j = Json::object();
    j["sw"] = steeringWheelDeg; j["thr"] = throttle; j["brk"] = brake; j["clu"] = clutch; j["hb"] = handbrake;
    j["gear"] = gear; j["up"] = shiftUp; j["dn"] = shiftDown;
    j["auto"] = autoSelector ? std::string(1, autoSelector) : std::string();
    j["ign"] = ignition; j["st"] = starter; j["il"] = indicatorLeft; j["ir"] = indicatorRight;
    j["horn"] = horn; j["haz"] = hazard; j["belt"] = seatbelt;
    j["ml"] = mirrorCheckLeft; j["mr"] = mirrorCheckRight; j["mc"] = mirrorCheckCentre; j["lights"] = headlights;
    // written only when used, so recordings without them stay as they were
    if (highBeam) j["hi"] = true;
    if (fogLights) j["fog"] = true;
    if (wipers) j["wip"] = wipers;
    if (blackout) j["bo"] = true;
    if (nightVision) j["nvg"] = true;
    if (transfer >= 0) j["xfer"] = transfer;
    if (diffLock) j["dlk"] = true;
    return j;
}

DriverInputs DriverInputs::fromJson(const Json& j) {
    DriverInputs d;
    d.steeringWheelDeg = j.get("sw", 0.0); d.throttle = j.get("thr", 0.0); d.brake = j.get("brk", 0.0);
    d.clutch = j.get("clu", 0.0); d.handbrake = j.get("hb", 0.0);
    d.gear = static_cast<int>(j.get("gear", 0.0));
    d.shiftUp = j.getBool("up", false); d.shiftDown = j.getBool("dn", false);
    std::string a = j.get("auto", ""); d.autoSelector = a.empty() ? 0 : a[0];
    d.ignition = j.getBool("ign", false); d.starter = j.getBool("st", false);
    d.indicatorLeft = j.getBool("il", false); d.indicatorRight = j.getBool("ir", false);
    d.horn = j.getBool("horn", false); d.hazard = j.getBool("haz", false); d.seatbelt = j.getBool("belt", false);
    d.mirrorCheckLeft = j.getBool("ml", false); d.mirrorCheckRight = j.getBool("mr", false);
    d.mirrorCheckCentre = j.getBool("mc", false); d.headlights = j.getBool("lights", false);
    d.highBeam = j.getBool("hi", false); d.fogLights = j.getBool("fog", false);
    d.wipers = std::max(0, std::min(3, static_cast<int>(j.get("wip", 0.0))));
    d.blackout = j.getBool("bo", false); d.nightVision = j.getBool("nvg", false);
    d.transfer = std::max(-1, std::min(2, static_cast<int>(j.get("xfer", -1.0))));
    d.diffLock = j.getBool("dlk", false);
    return d;
}

double AxisCalibration::apply(double raw) const {
    double span = rawMax - rawMin;
    if (std::fabs(span) < 1e-9) return 0;
    double v = clamp((raw - rawMin) / span, 0.0, 1.0);
    if (invert) v = 1.0 - v;
    double lo = deadzoneLow, hi = 1.0 - deadzoneHigh;
    v = clamp((v - lo) / std::max(1e-6, hi - lo), 0.0, 1.0);
    if (gamma != 1.0) v = std::pow(v, gamma);
    return v;
}

static AxisCalibration axisFrom(const Json& j) {
    AxisCalibration a;
    a.deviceGuid = j.get("device", "");
    a.axis = static_cast<int>(j.get("axis", -1.0));
    a.rawMin = j.get("raw_min", -32768.0); a.rawMax = j.get("raw_max", 32767.0);
    a.deadzoneLow = j.get("deadzone_low", 0.02); a.deadzoneHigh = j.get("deadzone_high", 0.01);
    a.gamma = j.get("gamma", 1.0); a.invert = j.getBool("invert", false);
    return a;
}
static Json axisTo(const AxisCalibration& a) {
    Json j = Json::object();
    j["device"] = a.deviceGuid; j["axis"] = a.axis; j["raw_min"] = a.rawMin; j["raw_max"] = a.rawMax;
    j["deadzone_low"] = a.deadzoneLow; j["deadzone_high"] = a.deadzoneHigh; j["gamma"] = a.gamma; j["invert"] = a.invert;
    return j;
}

CalibrationProfile CalibrationProfile::fromJson(const Json& j) {
    CalibrationProfile c;
    c.name = j.get("name", "unnamed");
    c.wheelRotationDeg = j.get("wheel_rotation_deg", 900.0);
    c.steeringInvert = j.getBool("steering_invert", false);
    c.steering = axisFrom(j["axes"]["steering"]);
    c.throttle = axisFrom(j["axes"]["throttle"]);
    c.brake = axisFrom(j["axes"]["brake"]);
    c.clutch = axisFrom(j["axes"]["clutch"]);
    c.handbrake = axisFrom(j["axes"]["handbrake"]);
    c.steering.deadzoneLow = j["axes"]["steering"].get("deadzone_low", 0.0);
    c.steering.deadzoneHigh = j["axes"]["steering"].get("deadzone_high", 0.0);
    for (auto& [k, v] : j["buttons"].members()) c.buttons[k] = ButtonBinding{v.get("device", ""), static_cast<int>(v.get("button", -1.0))};
    c.ffbMaxTorqueNm = j["force_feedback"].get("max_torque_nm", 8.0);
    c.ffbGain = j["force_feedback"].get("gain", 1.0);
    c.ffbInvert = j["force_feedback"].getBool("invert", false);
    return c;
}

Json CalibrationProfile::toJson() const {
    Json j = Json::object();
    j["name"] = name; j["wheel_rotation_deg"] = wheelRotationDeg; j["steering_invert"] = steeringInvert;
    j["axes"]["steering"] = axisTo(steering); j["axes"]["throttle"] = axisTo(throttle);
    j["axes"]["brake"] = axisTo(brake); j["axes"]["clutch"] = axisTo(clutch); j["axes"]["handbrake"] = axisTo(handbrake);
    for (auto& [k, b] : buttons) { j["buttons"][k]["device"] = b.deviceGuid; j["buttons"][k]["button"] = b.button; }
    j["force_feedback"]["max_torque_nm"] = ffbMaxTorqueNm; j["force_feedback"]["gain"] = ffbGain; j["force_feedback"]["invert"] = ffbInvert;
    return j;
}

static const RawDeviceState* findDev(const std::vector<RawDeviceState>& devs, const std::string& guid) {
    for (auto& d : devs) if (d.guid == guid && d.connected) return &d;
    // Empty guid in a profile means "first connected device" (useful for single-device setups).
    if (guid.empty() || guid == "*") for (auto& d : devs) if (d.connected) return &d;
    return nullptr;
}

static bool readAxis(const AxisCalibration& a, const std::vector<RawDeviceState>& devs, double& out) {
    if (a.axis < 0) return false;
    const RawDeviceState* d = findDev(devs, a.deviceGuid);
    if (!d || a.axis >= static_cast<int>(d->axes.size())) return false;
    out = a.apply(d->axes[static_cast<std::size_t>(a.axis)]);
    return true;
}

static bool readButton(const CalibrationProfile& c, const std::vector<RawDeviceState>& devs, const std::string& name) {
    auto it = c.buttons.find(name);
    if (it == c.buttons.end() || it->second.button < 0) return false;
    const RawDeviceState* d = findDev(devs, it->second.deviceGuid);
    if (!d || it->second.button >= static_cast<int>(d->buttons.size())) return false;
    return d->buttons[static_cast<std::size_t>(it->second.button)];
}

bool bindingDown(const CalibrationProfile& c, const std::vector<RawDeviceState>& devs, const std::string& name) {
    return readButton(c, devs, name);
}

DriverInputs mapInputs(const CalibrationProfile& c, const std::vector<RawDeviceState>& devs,
                       const DriverInputs& prev, bool* pedalsLost) {
    DriverInputs o = prev;
    double v;
    if (readAxis(c.steering, devs, v)) {
        double centred = (v - 0.5) * 2.0;  // -1..1 ; device convention: right = +raw
        o.steeringWheelDeg = -centred * c.wheelRotationDeg * 0.5 * (c.steeringInvert ? -1 : 1);
    }
    bool lost = false;
    if (readAxis(c.throttle, devs, v)) o.throttle = v; else if (c.throttle.axis >= 0) { o.throttle = 0; lost = true; }
    if (readAxis(c.brake, devs, v)) o.brake = v; else if (c.brake.axis >= 0) lost = true;
    if (readAxis(c.clutch, devs, v)) o.clutch = v; else if (c.clutch.axis >= 0) lost = true;
    if (readAxis(c.handbrake, devs, v)) o.handbrake = v;
    if (pedalsLost) *pedalsLost = lost;

    // H-pattern: a gear button held selects that gear; no button = neutral (if any gear binding exists).
    bool anyGearBinding = false; int sel = 0;
    for (int g = 1; g <= 8; ++g) {
        std::string k = "gear" + std::to_string(g);
        if (c.buttons.count(k)) { anyGearBinding = true; if (readButton(c, devs, k)) sel = g; }
    }
    if (c.buttons.count("gearR")) { anyGearBinding = true; if (readButton(c, devs, "gearR")) sel = -1; }
    if (anyGearBinding) o.gear = sel;
    o.shiftUp = readButton(c, devs, "shift_up");
    o.shiftDown = readButton(c, devs, "shift_down");
    if (readButton(c, devs, "auto_P")) o.autoSelector = 'P';
    else if (readButton(c, devs, "auto_R")) o.autoSelector = 'R';
    else if (readButton(c, devs, "auto_N")) o.autoSelector = 'N';
    else if (readButton(c, devs, "auto_D")) o.autoSelector = 'D';
    else o.autoSelector = 0;
    o.starter = readButton(c, devs, "starter");
    if (c.buttons.count("indicator_left")) o.indicatorLeft = readButton(c, devs, "indicator_left");
    if (c.buttons.count("indicator_right")) o.indicatorRight = readButton(c, devs, "indicator_right");
    if (c.buttons.count("horn")) o.horn = readButton(c, devs, "horn");
    if (c.buttons.count("handbrake_button") && readButton(c, devs, "handbrake_button")) o.handbrake = 1.0;
    // Light and wiper stalks: switch positions when bound as held positions, otherwise the
    // station toggles them from button presses (see apps/viewer).
    if (c.buttons.count("headlights")) o.headlights = readButton(c, devs, "headlights");
    if (c.buttons.count("high_beam")) o.highBeam = readButton(c, devs, "high_beam");
    if (c.buttons.count("fog_lights")) o.fogLights = readButton(c, devs, "fog_lights");
    if (c.buttons.count("wipers_fast") || c.buttons.count("wipers_normal") || c.buttons.count("wipers_intermittent"))
        o.wipers = readButton(c, devs, "wipers_fast") ? 3 : readButton(c, devs, "wipers_normal") ? 2 : readButton(c, devs, "wipers_intermittent") ? 1 : 0;
    // Military light switch and night-vision device (held switch positions when bound)
    if (c.buttons.count("blackout")) o.blackout = readButton(c, devs, "blackout");
    if (c.buttons.count("night_vision")) o.nightVision = readButton(c, devs, "night_vision");
    // Four-wheel-drive selector as held positions (lever or rotary switch wired to buttons) and the
    // rear differential lock switch. Press-to-step buttons ("transfer_up"/"transfer_down",
    // "diff_lock_toggle") are handled by the station like keyboard keys (see apps/viewer).
    if (c.buttons.count("transfer_2h") || c.buttons.count("transfer_4h") || c.buttons.count("transfer_4l")) {
        if (readButton(c, devs, "transfer_4l")) o.transfer = 2;
        else if (readButton(c, devs, "transfer_4h")) o.transfer = 1;
        else if (readButton(c, devs, "transfer_2h") || !c.buttons.count("transfer_2h")) o.transfer = 0;
    }
    if (c.buttons.count("diff_lock")) o.diffLock = readButton(c, devs, "diff_lock");
    return o;
}

}  // namespace ids
