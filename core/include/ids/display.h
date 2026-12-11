// IDS Engine - driver display geometry: one monitor, three monitors (triple screen) or a VR headset.
//
// For monitors the picture on each screen is drawn with an off-axis (asymmetric) frustum from the
// driver's eye to that screen's corners, so the world lines up across the screens and nothing is
// drawn where the monitor frames (bezels) hide it. Measure the rig once and put the sizes in a
// display file (data/display/*.json, docs/DISPLAYS.md).
//
// Eye frame used below: origin at the driver's eye, x right, y up, z backwards (towards the
// driver's back), so the screens are at negative z. Lengths in millimetres.
#pragma once
#include <string>
#include <vector>
#include "ids/json.h"
#include "ids/math.h"

namespace ids {

struct DisplayRig {
    enum class Mode { Default, Single, Triple, Vr };
    Mode mode = Mode::Default;       // Default: the viewer's built-in camera (65 deg), no rig file
    std::string name;
    double screenWidthMm = 597.9;    // visible picture of ONE monitor (27 inch 16:9 = 597.9 x 336.3)
    double screenHeightMm = 336.3;
    double bezelMm = 10.0;           // monitor frame beside the picture (each monitor), so 2x between pictures
    double eyeDistanceMm = 650.0;    // eye to the centre screen, straight ahead
    double sideAngleDeg = 45.0;      // how far each side monitor is turned in towards the driver (0 = flat row)
    double eyeHeightMm = 0.0;        // eye above the middle of the picture (+ above, - below)
    double eyeRightMm = 0.0;         // eye to the right of the middle of the centre screen
    double lookDownDeg = 0.0;        // optional extra downward tilt of the whole view (0 = true geometry)
    bool spanWindow = true;          // one borderless window over all monitors ("window": "span")
    bool worldMirrors = true;        // mirrors drawn where they are on the vehicle (else 2D overlays)
    int hudScreen = 1;               // which screen carries the dashboard panels (0 left, 1 centre, 2 right)
    int vrSupersample = 100;         // VR: render size in % of the headset's recommended size

    // One monitor's view.
    struct Screen {
        Vec3 pa, pb, pc;             // lower-left, lower-right, upper-left picture corners (eye frame)
        Vec3 right, up, normal;      // picture axes; normal points towards the eye
        double l = 0, r = 0, b = 0, t = 0;   // frustum at distance 1 in front of the eye (l < 0 < r usually)
        double x0 = 0, x1 = 1;       // share of the window width this screen covers
        double hfovDeg() const;      // horizontal angle this screen covers as seen from the eye
        double vfovDeg() const;
    };

    static DisplayRig fromJson(const Json& j);
    static DisplayRig loadFile(const std::string& path, std::string* err = nullptr);
    Json toJson() const;
    bool monitors() const { return mode == Mode::Single || mode == Mode::Triple; }

    // Screens left to right (1 or 3). Empty for Default and Vr.
    std::vector<Screen> screens() const;
    // Total horizontal field of view across all screens and bezels [deg].
    double totalHfovDeg() const;
    // Problems a technician should fix (missing or impossible sizes). Empty = fine.
    std::vector<std::string> validate() const;
};

// Off-axis frustum from the eye 'pe' to a rectangle with corners pa (lower-left), pb (lower-right),
// pc (upper-left), after Kooima, "Generalized Perspective Projection" (2008).
DisplayRig::Screen offAxisScreen(const Vec3& pa, const Vec3& pb, const Vec3& pc, const Vec3& pe = {0, 0, 0});

}  // namespace ids
