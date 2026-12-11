// IDS Engine - driver display geometry (see display.h).
#include "ids/display.h"
#include <stdexcept>

namespace ids {

DisplayRig::Screen offAxisScreen(const Vec3& pa, const Vec3& pb, const Vec3& pc, const Vec3& pe) {
    DisplayRig::Screen s;
    s.pa = pa; s.pb = pb; s.pc = pc;
    s.right = (pb - pa).normalized();
    s.up = (pc - pa).normalized();
    s.normal = s.right.cross(s.up).normalized();
    Vec3 va = pa - pe, vb = pb - pe, vc = pc - pe;
    double d = -va.dot(s.normal);          // eye to the screen plane
    if (d < 1e-9) d = 1e-9;
    s.l = s.right.dot(va) / d;
    s.r = s.right.dot(vb) / d;
    s.b = s.up.dot(va) / d;
    s.t = s.up.dot(vc) / d;
    return s;
}

double DisplayRig::Screen::hfovDeg() const { return rad2deg(std::atan(r) - std::atan(l)); }
double DisplayRig::Screen::vfovDeg() const { return rad2deg(std::atan(t) - std::atan(b)); }

static DisplayRig::Mode modeFrom(const std::string& m) {
    if (m == "single") return DisplayRig::Mode::Single;
    if (m == "triple") return DisplayRig::Mode::Triple;
    if (m == "vr") return DisplayRig::Mode::Vr;
    if (m.empty() || m == "default") return DisplayRig::Mode::Default;
    throw std::runtime_error("display: unknown mode \"" + m + "\" (single, triple, vr or default)");
}

DisplayRig DisplayRig::fromJson(const Json& j) {
    DisplayRig d;
    d.mode = modeFrom(j.get("mode", "default"));
    d.name = j.get("name", "");
    d.screenWidthMm = j.get("screen_width_mm", d.screenWidthMm);
    d.screenHeightMm = j.get("screen_height_mm", d.screenHeightMm);
    if (j.has("screen_diagonal_in") && !j.has("screen_width_mm")) {   // convenience: diagonal + aspect
        double diag = j["screen_diagonal_in"].num() * 25.4;
        double aw = j.has("aspect") ? j["aspect"][0].num(16) : 16, ah = j.has("aspect") ? j["aspect"][1].num(9) : 9;
        double k = diag / std::sqrt(aw * aw + ah * ah);
        d.screenWidthMm = aw * k; d.screenHeightMm = ah * k;
    }
    d.bezelMm = j.get("bezel_mm", d.bezelMm);
    d.eyeDistanceMm = j.get("eye_distance_mm", d.eyeDistanceMm);
    d.sideAngleDeg = j.get("side_angle_deg", d.sideAngleDeg);
    d.eyeHeightMm = j.get("eye_height_mm", d.eyeHeightMm);
    d.eyeRightMm = j.get("eye_right_mm", d.eyeRightMm);
    d.lookDownDeg = j.get("look_down_deg", d.lookDownDeg);
    d.spanWindow = j.get("window", "span") == "span";
    d.worldMirrors = j.get("mirrors", d.mode == Mode::Single ? "overlay" : "world") == "world";
    std::string hud = j.get("hud_screen", "centre");
    d.hudScreen = hud == "left" ? 0 : (hud == "right" ? 2 : 1);
    d.vrSupersample = static_cast<int>(clamp(j.get("vr_supersample_percent", 100.0), 50, 200));
    if (d.mode != Mode::Triple) d.hudScreen = 0;
    return d;
}

DisplayRig DisplayRig::loadFile(const std::string& path, std::string* err) {
    try { return fromJson(Json::loadFile(path)); }
    catch (const std::exception& e) {
        if (err) *err = e.what();
        DisplayRig d; d.name = "invalid"; return d;
    }
}

Json DisplayRig::toJson() const {
    Json j = Json::object();
    static const char* names[] = {"default", "single", "triple", "vr"};
    j["mode"] = names[static_cast<int>(mode)];
    if (!name.empty()) j["name"] = name;
    j["screen_width_mm"] = screenWidthMm; j["screen_height_mm"] = screenHeightMm;
    j["bezel_mm"] = bezelMm; j["eye_distance_mm"] = eyeDistanceMm; j["side_angle_deg"] = sideAngleDeg;
    j["eye_height_mm"] = eyeHeightMm; j["eye_right_mm"] = eyeRightMm; j["look_down_deg"] = lookDownDeg;
    j["window"] = spanWindow ? "span" : "normal";
    j["mirrors"] = worldMirrors ? "world" : "overlay";
    static const char* hs[] = {"left", "centre", "right"};
    j["hud_screen"] = hs[hudScreen < 0 || hudScreen > 2 ? 1 : hudScreen];
    j["vr_supersample_percent"] = vrSupersample;
    return j;
}

std::vector<DisplayRig::Screen> DisplayRig::screens() const {
    std::vector<Screen> out;
    if (!monitors()) return out;
    const double w = screenWidthMm, h = screenHeightMm, D = eyeDistanceMm, b = std::max(0.0, bezelMm);
    const double y0 = -eyeHeightMm - h / 2, y1 = -eyeHeightMm + h / 2;
    const Vec3 eye{eyeRightMm, 0, 0};
    auto rect = [&](Vec3 lowerLeft, Vec3 lowerRight) {
        Vec3 up{0, y1 - y0, 0};
        return offAxisScreen(lowerLeft, lowerRight, lowerLeft + up, eye);
    };
    Screen centre = rect({-w / 2, y0, -D}, {w / 2, y0, -D});
    if (mode == Mode::Single) { out.push_back(centre); return out; }
    // Side monitors hinge where the two frames meet; turned in by side_angle towards the driver.
    const double a = deg2rad(sideAngleDeg);
    const Vec3 uL{-std::cos(a), 0, std::sin(a)}, uR{std::cos(a), 0, std::sin(a)};
    const Vec3 hL{-w / 2 - b, y0, -D}, hR{w / 2 + b, y0, -D};
    Screen left = rect(hL + uL * (b + w), hL + uL * b);
    Screen right = rect(hR + uR * b, hR + uR * (b + w));
    left.x0 = 0; left.x1 = 1.0 / 3; centre.x0 = 1.0 / 3; centre.x1 = 2.0 / 3; right.x0 = 2.0 / 3; right.x1 = 1;
    out = {left, centre, right};
    return out;
}

double DisplayRig::totalHfovDeg() const {
    auto sc = screens();
    if (sc.empty()) return 0;
    // angle from the far-left picture edge to the far-right picture edge, as seen from the eye
    Vec3 eye{eyeRightMm, 0, 0};
    Vec3 l = sc.front().pa - eye, r = sc.back().pb - eye;
    double al = std::atan2(l.x, -l.z), ar = std::atan2(r.x, -r.z);
    return rad2deg(ar - al);
}

std::vector<std::string> DisplayRig::validate() const {
    std::vector<std::string> p;
    if (!monitors()) return p;
    if (screenWidthMm < 100 || screenHeightMm < 60) p.push_back("screen_width_mm / screen_height_mm look too small: give the visible picture size in millimetres");
    if (eyeDistanceMm < 200) p.push_back("eye_distance_mm is under 200 mm: measure from the driver's eyes to the centre screen");
    if (bezelMm < 0 || bezelMm > 100) p.push_back("bezel_mm should be 0..100 mm (frame width beside one picture)");
    if (mode == Mode::Triple && (sideAngleDeg < 0 || sideAngleDeg > 80)) p.push_back("side_angle_deg should be 0..80");
    for (const auto& s : screens())
        if (s.normal.dot(Vec3{eyeRightMm, 0, 0} - s.pa) <= 0) p.push_back("a screen faces away from the driver: check side_angle_deg and eye_distance_mm");
    return p;
}

}  // namespace ids
