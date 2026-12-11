// Viewer input backend: SDL2 joysticks (wheelbases, pedals, shifters, handbrakes, button boxes)
// with stable device GUIDs, hot-plug/reconnection and constant-force feedback.
#pragma once
#include <string>
#include <vector>
#include "ids/input.h"

namespace ids {

class DeviceManager {
public:
    bool init();                      // false if no backend available (keyboard only)
    void shutdown();
    void poll();                      // pump events, handle hot-plug, refresh states
    const std::vector<RawDeviceState>& states() const { return states_; }
    // Send steering force (Nm, + = toward the left) to the device bound to steering.
    void setForceFeedback(const CalibrationProfile& cal, double torqueNm, bool enabled);
    std::string describe() const;     // human readable list with GUIDs
    bool available() const { return ok_; }

private:
    struct Impl;
    Impl* impl_ = nullptr;
    bool ok_ = false;
    std::vector<RawDeviceState> states_;
};

}  // namespace ids
