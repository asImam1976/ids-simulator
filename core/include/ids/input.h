// IDS Engine - device-independent driver inputs and calibration.
//
// The simulation only ever sees DriverInputs. Physical devices (wheelbases, pedals, shifters,
// handbrakes, custom panels) are read by a platform backend (SDL2/DirectInput/GameInput/HID)
// and converted through a CalibrationProfile, so devices from different vendors can be mixed
// and swapped without touching the vehicle model (spec section 3: "separate device integration
// from the simulation-engine interface").
#pragma once
#include <map>
#include <string>
#include <vector>
#include "ids/json.h"

namespace ids {

struct DriverInputs {
    double steeringWheelDeg = 0;   // absolute steering wheel angle, + = left (counter-clockwise)
    double throttle = 0, brake = 0, clutch = 0, handbrake = 0;  // 0..1
    int gear = 0;                  // H-pattern selection: -1 R, 0 N, 1..n
    bool shiftUp = false, shiftDown = false;
    char autoSelector = 0;         // 'P','R','N','D' or 0 = no change
    bool ignition = false, starter = false;
    bool indicatorLeft = false, indicatorRight = false, horn = false, hazard = false;
    bool seatbelt = false;
    bool mirrorCheckLeft = false, mirrorCheckRight = false, mirrorCheckCentre = false;  // observation cues
    bool headlights = false;       // dipped beam (side and tail lamps)
    bool highBeam = false;         // main beam (lights only with headlights on)
    bool fogLights = false;        // front and rear fog lamps
    int wipers = 0;                // 0 off, 1 intermittent, 2 normal, 3 fast
    // Military light discipline (armoured and tactical vehicles):
    bool blackout = false;         // blackout lighting selected: headlamps, main beam and fog lamps stay dark
                                   // whatever their switches say; only the blackout marker lamps, the dim
                                   // blackout stop lamp and the hooded blackout drive lamp light
    bool nightVision = false;      // the driver is using a night-vision device (goggles head out, the night
                                   // periscope hatch down)
    // Four-wheel drive (docs/FOURWD.md): transfer selector position 0 2H/H4, 1 4H/H4L, 2 4L/L4L,
    // -1 = no selector on this station (the vehicle keeps its mode); rear differential lock switch.
    int transfer = -1;
    bool diffLock = false;

    Json toJson() const;
    static DriverInputs fromJson(const Json& j);
};

// How one physical axis maps onto a logical control.
struct AxisCalibration {
    std::string deviceGuid;   // stable device identity (vendor/product/serial hash)
    int axis = -1;
    double rawMin = -32768, rawMax = 32767;
    double deadzoneLow = 0.02, deadzoneHigh = 0.01;  // fraction of travel
    double gamma = 1.0;       // response curve (1 = linear)
    bool invert = false;
    double apply(double raw) const;  // -> 0..1
};

struct ButtonBinding {
    std::string deviceGuid;
    int button = -1;
};

// A station calibration profile: the saved mapping for one combination of devices.
struct CalibrationProfile {
    std::string name;
    double wheelRotationDeg = 900;     // physical rotation range of the wheelbase
    bool steeringInvert = false;
    AxisCalibration steering, throttle, brake, clutch, handbrake;
    std::map<std::string, ButtonBinding> buttons;  // logical name -> binding ("gear1".."gear6","gearR","shift_up",...)
    double ffbMaxTorqueNm = 8.0;       // torque at 100 % output on this wheelbase
    double ffbGain = 1.0;
    bool ffbInvert = false;

    static CalibrationProfile fromJson(const Json& j);
    Json toJson() const;
};

// Raw device snapshot supplied by a backend each frame.
struct RawDeviceState {
    std::string guid, name;
    std::vector<double> axes;
    std::vector<bool> buttons;
    bool connected = true;
};

// Map raw device snapshots to DriverInputs using a calibration profile. Missing devices leave
// the corresponding controls at safe values (no throttle, full brake when a pedal set drops out
// while moving is handled by the safety layer in World).
// Whether the button bound to logical control `name` is held now (false when not bound). Stations
// use it for press-to-step controls such as "transfer_up" / "transfer_down" / "diff_lock_toggle".
bool bindingDown(const CalibrationProfile& cal, const std::vector<RawDeviceState>& devices, const std::string& name);

DriverInputs mapInputs(const CalibrationProfile& cal, const std::vector<RawDeviceState>& devices,
                       const DriverInputs& previous, bool* pedalsLost = nullptr);

}  // namespace ids
