// IDS Engine - driver display geometry tests (single, triple screen, bezels, rig files).
#include <cstdio>
#include <functional>
#include <string>
#include <vector>
#include "ids/display.h"

using namespace ids;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, ...) do { if (cond) { ++g_pass; } else { ++g_fail; std::printf("  FAIL %s:%d: %s  ", __FILE__, __LINE__, #cond); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static const std::string D = IDS_DATA_DIR;
static bool near(double a, double b, double tol = 1e-6) { return std::fabs(a - b) <= tol; }

// direction (in the eye frame) of a point on a screen given in frustum units
static Vec3 rayOf(const DisplayRig::Screen& s, double u, double v) { return (s.right * u + s.up * v - s.normal).normalized(); }

static void testSingle() {
    DisplayRig d; d.mode = DisplayRig::Mode::Single;
    d.screenWidthMm = 600; d.screenHeightMm = 340; d.eyeDistanceMm = 600; d.eyeHeightMm = 0;
    auto sc = d.screens();
    CHECK(sc.size() == 1, "one screen");
    CHECK(near(sc[0].l, -0.5) && near(sc[0].r, 0.5), "symmetric l/r %f %f", sc[0].l, sc[0].r);
    CHECK(near(sc[0].hfovDeg(), 2 * rad2deg(std::atan(300.0 / 600.0))), "true field of view %f", sc[0].hfovDeg());
    CHECK(near(sc[0].normal.z, 1) && near(sc[0].right.x, 1) && near(sc[0].up.y, 1), "faces the eye");
    d.eyeHeightMm = 100;   // eye above the middle of the picture: frustum shifts down, not tilts
    sc = d.screens();
    CHECK(near(sc[0].t, (170.0 - 100.0) / 600.0) && near(sc[0].b, (-170.0 - 100.0) / 600.0), "asymmetric vertical %f %f", sc[0].b, sc[0].t);
    CHECK(near(sc[0].normal.z, 1), "still faces straight back");
}

static void testTripleNoBezel() {
    DisplayRig d; d.mode = DisplayRig::Mode::Triple;
    d.screenWidthMm = 600; d.screenHeightMm = 340; d.eyeDistanceMm = 650; d.bezelMm = 0; d.sideAngleDeg = 45;
    auto sc = d.screens();
    CHECK(sc.size() == 3, "three screens");
    // with no bezel the side picture starts exactly where the centre one ends: same ray at the joint
    Vec3 cL = rayOf(sc[1], sc[1].l, 0), sR = rayOf(sc[0], sc[0].r, 0);
    CHECK((cL - sR).length() < 1e-9, "left joint continuous");
    Vec3 cR = rayOf(sc[1], sc[1].r, 0), sL = rayOf(sc[2], sc[2].l, 0);
    CHECK((cR - sL).length() < 1e-9, "right joint continuous");
    CHECK(near(sc[0].hfovDeg(), sc[2].hfovDeg()), "left and right mirror each other");
    CHECK(sc[0].normal.x > 0.6 && sc[2].normal.x < -0.6, "side screens turned in %f %f", sc[0].normal.x, sc[2].normal.x);
    CHECK(near(sc[0].x0, 0) && near(sc[1].x0, 1.0 / 3) && near(sc[2].x1, 1), "window thirds");
    double total = sc[0].hfovDeg() + sc[1].hfovDeg() + sc[2].hfovDeg();
    CHECK(near(d.totalHfovDeg(), total, 1e-6), "total = sum without bezels %f %f", d.totalHfovDeg(), total);
    CHECK(d.totalHfovDeg() > 120 && d.totalHfovDeg() < 180, "wide view %f", d.totalHfovDeg());
    // flat row: side screens parallel to the centre one
    d.sideAngleDeg = 0;
    sc = d.screens();
    CHECK(near(sc[0].normal.z, 1) && near(sc[0].l, -(900.0) / 650.0) && near(sc[0].r, -300.0 / 650.0), "flat row %f %f", sc[0].l, sc[0].r);
    CHECK(d.validate().empty(), "valid");
}

static void testBezelHidesWorld() {
    DisplayRig d; d.mode = DisplayRig::Mode::Triple;
    d.screenWidthMm = 600; d.screenHeightMm = 340; d.eyeDistanceMm = 650; d.bezelMm = 15; d.sideAngleDeg = 0;
    auto sc = d.screens();
    // flat row: the 30 mm gap between pictures is an angle of world nobody sees (as through a window frame)
    double gapDeg = rad2deg(std::atan(330.0 / 650.0) - std::atan(300.0 / 650.0));
    double seen = sc[0].hfovDeg() + sc[1].hfovDeg() + sc[2].hfovDeg();
    CHECK(near(d.totalHfovDeg() - seen, 2 * gapDeg, 1e-6), "bezel angle %f vs %f", d.totalHfovDeg() - seen, 2 * gapDeg);
    // angled: the joint rays differ by a small angle, same sign on both sides
    d.sideAngleDeg = 40;
    sc = d.screens();
    double a = std::acos(rayOf(sc[1], sc[1].l, 0).dot(rayOf(sc[0], sc[0].r, 0)));
    double b = std::acos(rayOf(sc[1], sc[1].r, 0).dot(rayOf(sc[2], sc[2].l, 0)));
    CHECK(a > deg2rad(1) && a < deg2rad(5) && near(a, b, 1e-9), "angled bezel gap %f deg", rad2deg(a));
}

static void testFiles() {
    for (const char* f : {"triple_27in_45deg", "triple_32in_flat", "single_27in", "vr_headset"}) {
        std::string err;
        DisplayRig d = DisplayRig::loadFile(D + "/display/" + f + ".json", &err);
        CHECK(err.empty(), "%s loads: %s", f, err.c_str());
        CHECK(d.mode != DisplayRig::Mode::Default, "%s has a mode", f);
        CHECK(d.validate().empty(), "%s valid", f);
        DisplayRig r = DisplayRig::fromJson(d.toJson());
        CHECK(r.mode == d.mode && near(r.screenWidthMm, d.screenWidthMm) && near(r.sideAngleDeg, d.sideAngleDeg) && r.worldMirrors == d.worldMirrors,
              "%s round trip", f);
    }
    Json j = Json::parse(R"({"mode": "triple", "screen_diagonal_in": 27, "eye_distance_mm": 700})");
    DisplayRig d = DisplayRig::fromJson(j);
    CHECK(near(d.screenWidthMm, 597.7, 0.5) && near(d.screenHeightMm, 336.2, 0.5), "27 inch from diagonal %f x %f", d.screenWidthMm, d.screenHeightMm);
    std::string err;
    DisplayRig::loadFile(D + "/display/nope.json", &err);
    CHECK(!err.empty(), "missing file reported");
    bool threw = false;
    try { DisplayRig::fromJson(Json::parse(R"({"mode": "quad"})")); } catch (const std::exception&) { threw = true; }
    CHECK(threw, "unknown mode rejected");
    d.eyeDistanceMm = 50;
    CHECK(!d.validate().empty(), "impossible distance flagged");
}

int main() {
    std::vector<std::pair<const char*, std::function<void()>>> tests = {
        {"single screen true field of view", testSingle}, {"triple screen joints line up", testTripleNoBezel},
        {"bezels hide the world behind them", testBezelHidesWorld}, {"display files", testFiles},
    };
    for (auto& [name, fn] : tests) {
        int before = g_fail;
        fn();
        std::printf("%-40s %s\n", name, g_fail == before ? "ok" : "FAILED");
    }
    std::printf("\n%d checks passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
