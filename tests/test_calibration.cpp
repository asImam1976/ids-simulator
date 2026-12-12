// IDS Engine - tests for the guided wheel/pedal/shifter calibration and the "controls look pressed
// at rest" check. A simulated rig of separate USB devices (wheel, rudder-style pedals that rest at
// the top of their range, a handbrake and an H-shifter) is driven through every wizard step.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "ids/calib_wizard.h"
#include "ids/input.h"

using namespace ids;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, ...) do { if (cond) { ++g_pass; } else { ++g_fail; std::printf("  FAIL %s:%d: %s  ", __FILE__, __LINE__, #cond); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

namespace {
struct Rig {
    // order matters: the handbrake is listed first, as Windows may do, so "first device" is wrong
    RawDeviceState hb{"hbp-guid", "HBP Handbrake", {-32768.0}, {}, true};
    RawDeviceState wheel{"wheel-guid", "Generic Wheel", {0, 0, 0}, std::vector<bool>(12, false), true};
    RawDeviceState pedals{"pedal-guid", "Saitek Pro Flight Combat Rudder Pedals", {32767, 32767, 0}, {}, true};
    RawDeviceState clutch{"clutch-guid", "Clutch Pedal", {-32768.0}, {}, true};
    RawDeviceState shifter{"hgp-guid", "HGP Shifter", {}, std::vector<bool>(8, false), true};
    std::vector<RawDeviceState> all() const { return {hb, wheel, pedals, clutch, shifter}; }
};

void run(CalibrationWizard& w, const Rig& r, double seconds) {
    for (double t = 0; t < seconds; t += 0.02) w.update(r.all(), 0.02);
}
}  // namespace

int main() {
    // ---- the shipped single-device profile on a multi-device rig reads pressed controls at rest
    {
        Rig r;
        CalibrationProfile def;
        def.wheelRotationDeg = 900;
        def.steering = AxisCalibration{"", 0, -32768, 32767, 0, 0, 1, false};
        def.throttle = AxisCalibration{"", 1, 32767, -32768, 0.03, 0.02, 1, false};
        def.brake = AxisCalibration{"", 2, 32767, -32768, 0.03, 0.02, 1, false};
        def.clutch = AxisCalibration{"", 3, 32767, -32768, 0.05, 0.05, 1, false};
        DriverInputs in = mapInputs(def, r.all(), DriverInputs{});
        auto bad = suspiciousRestReadings(in, def.wheelRotationDeg);
        CHECK(!bad.empty() && bad[0] == "steering", "first-device profile on the handbrake: steering %.0f deg", in.steeringWheelDeg);
        DriverInputs ok; ok.steeringWheelDeg = 20; ok.brake = 0.1;
        CHECK(suspiciousRestReadings(ok, 900).empty(), "normal rest readings are not flagged");
        DriverInputs pressed; pressed.throttle = 1; pressed.clutch = 1;
        CHECK(suspiciousRestReadings(pressed, 900).size() == 2, "throttle and clutch flagged");
    }

    // ---- full wizard run
    {
        Rig r;
        CalibrationProfile base;
        base.wheelRotationDeg = 900;
        base.brake.gamma = 1.4;
        base.buttons["shift_up"] = ButtonBinding{"", 4};            // "first device": dropped
        base.buttons["diff_lock"] = ButtonBinding{"wheel-guid", 9}; // explicit device: kept
        CalibrationWizard w(base);
        CHECK(w.step() == CalibrationWizard::Step::Release, "starts at release");

        // someone still touching the wheel: no rest capture while it moves
        for (int k = 0; k < 100; ++k) { r.wheel.axes[0] = (k % 2) ? 3000 : -3000; w.update(r.all(), 0.02); }
        CHECK(w.step() == CalibrationWizard::Step::Release, "moving controls delay the rest capture");
        r.wheel.axes[0] = 0;
        run(w, r, 1.5);
        CHECK(w.step() == CalibrationWizard::Step::SteerLeft, "rest learned (step %s)", w.stepKey().c_str());

        // full left = -32768 on this wheel
        r.wheel.axes[0] = -32768; run(w, r, 1.0);
        CHECK(w.waitingForRelease(), "left captured");
        r.wheel.axes[0] = 0; run(w, r, 0.1);
        CHECK(w.step() == CalibrationWizard::Step::SteerRight, "now right");
        r.wheel.axes[0] = -30000; run(w, r, 1.0);   // left again does not count for right
        CHECK(w.step() == CalibrationWizard::Step::SteerRight && !w.waitingForRelease(), "left again ignored for right");
        r.wheel.axes[0] = 32767; run(w, r, 1.0);
        r.wheel.axes[0] = 0; run(w, r, 0.1);
        CHECK(w.step() == CalibrationWizard::Step::Throttle, "steering done");

        // throttle = right toe brake of the rudder pedals, resting at +32767, pressed to -32768
        r.pedals.axes[1] = -32768; r.pedals.axes[2] = 2000;   // a little rudder wobble at the same time
        run(w, r, 1.0);
        r.pedals.axes[1] = 32767; r.pedals.axes[2] = 0; run(w, r, 0.1);
        CHECK(w.step() == CalibrationWizard::Step::Brake, "throttle done");
        // brake = left toe brake; pressing the already-mapped throttle too does not steal it
        r.pedals.axes[0] = -32768; run(w, r, 1.0);
        r.pedals.axes[0] = 32767; run(w, r, 0.1);
        CHECK(w.step() == CalibrationWizard::Step::Clutch, "brake done");
        // clutch on its own device, reads 0..max the normal way round
        r.clutch.axes[0] = 32767; run(w, r, 1.0);
        r.clutch.axes[0] = -32768; run(w, r, 0.1);
        CHECK(w.step() == CalibrationWizard::Step::Handbrake, "clutch done");
        r.hb.axes[0] = 30000; run(w, r, 1.0);
        r.hb.axes[0] = -32768; run(w, r, 0.1);
        CHECK(w.step() == CalibrationWizard::Step::Gear1, "handbrake done");

        // gears 1-5 and R on the shifter (buttons 0-4 and 6), 6th skipped
        int btn[] = {0, 1, 2, 3, 4};
        for (int g = 0; g < 5; ++g) {
            r.shifter.buttons[static_cast<std::size_t>(btn[g])] = true; run(w, r, 0.6);
            r.shifter.buttons[static_cast<std::size_t>(btn[g])] = false; run(w, r, 0.1);
        }
        CHECK(w.step() == CalibrationWizard::Step::Gear6, "five gears captured (at %s)", w.stepKey().c_str());
        CHECK(w.skip(), "6th gear skippable");
        r.shifter.buttons[6] = true; run(w, r, 0.6); r.shifter.buttons[6] = false; run(w, r, 0.1);
        CHECK(w.step() == CalibrationWizard::Step::Starter, "reverse captured");
        r.wheel.buttons[0] = true; run(w, r, 0.6); r.wheel.buttons[0] = false; run(w, r, 0.1);
        while (w.skip()) {}
        CHECK(w.done(), "finished");

        const CalibrationProfile& c = w.result();
        CHECK(c.steering.deviceGuid == "wheel-guid" && c.steering.axis == 0, "steering axis");
        CHECK(c.throttle.deviceGuid == "pedal-guid" && c.throttle.axis == 1, "throttle axis %s/%d", c.throttle.deviceGuid.c_str(), c.throttle.axis);
        CHECK(c.brake.deviceGuid == "pedal-guid" && c.brake.axis == 0, "brake axis");
        CHECK(c.clutch.deviceGuid == "clutch-guid" && c.handbrake.deviceGuid == "hbp-guid", "clutch and handbrake devices");
        CHECK(c.brake.gamma == 1.4 && c.wheelRotationDeg == 900, "unmeasured settings kept");
        CHECK(!c.buttons.count("shift_up") && c.buttons.count("diff_lock"), "first-device binding dropped, explicit kept");
        CHECK(c.buttons.count("gear5") && c.buttons.at("gear5").button == 4 && !c.buttons.count("gear6") && c.buttons.at("gearR").button == 6, "gears");
        CHECK(c.buttons.count("starter") && c.buttons.at("starter").deviceGuid == "wheel-guid", "starter");

        // the saved profile, read back, gives sensible inputs at rest and when driven
        CalibrationProfile back = CalibrationProfile::fromJson(Json::parse(c.toJson().dump()));
        DriverInputs rest = mapInputs(back, r.all(), DriverInputs{});
        CHECK(suspiciousRestReadings(rest, back.wheelRotationDeg).empty() && rest.throttle == 0 && rest.brake == 0 && rest.clutch == 0 && rest.handbrake == 0,
              "rest: steer %.0f thr %.2f brk %.2f clu %.2f hb %.2f", rest.steeringWheelDeg, rest.throttle, rest.brake, rest.clutch, rest.handbrake);
        CHECK(std::fabs(rest.steeringWheelDeg) < 1 && rest.gear == 0, "centred, neutral");
        r.wheel.axes[0] = -32768; r.pedals.axes[1] = -32768; r.shifter.buttons[2] = true;
        DriverInputs d = mapInputs(back, r.all(), DriverInputs{});
        CHECK(std::fabs(d.steeringWheelDeg - 450) < 1 && d.throttle > 0.99 && d.gear == 3, "full left = +450 (left positive), full throttle, 3rd: %.0f %.2f %d", d.steeringWheelDeg, d.throttle, d.gear);
        r.wheel.axes[0] = 32767;
        CHECK(std::fabs(mapInputs(back, r.all(), DriverInputs{}).steeringWheelDeg + 450) < 1, "full right = -450");
    }

    // ---- a handbrake that is a switch, a rig with no gear lever, and no devices at all
    {
        Rig r;
        r.hb.axes.clear(); r.hb.buttons = {false};
        CalibrationWizard w(CalibrationProfile{});
        run(w, r, 1.5);
        CHECK(w.skip() && w.step() == CalibrationWizard::Step::Throttle, "skipping steering skips left and right");
        CHECK(w.skip() && w.skip() && w.skip() && w.step() == CalibrationWizard::Step::Handbrake, "throttle, brake, clutch skipped");
        r.hb.buttons[0] = true; run(w, r, 0.6); r.hb.buttons[0] = false; run(w, r, 0.1);
        CHECK(w.step() == CalibrationWizard::Step::Gear1, "handbrake switch captured (at %s)", w.stepKey().c_str());
        CHECK(w.result().buttons.count("handbrake_button") && w.result().handbrake.axis < 0, "handbrake as a button");
        CHECK(w.skip() && w.step() == CalibrationWizard::Step::Starter, "skipping 1st gear skips the whole lever");
        CalibrationWizard none(CalibrationProfile{});
        none.update({}, 0.1);
        CHECK(none.noDevices() && none.step() == CalibrationWizard::Step::Release, "no devices reported");
    }

    std::printf("calibration tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
