// ids_viewer - 3D driver station for the IDS engine.
// Renders the soft-body vehicle (deformation visible), terrain, road markings, obstacles, three
// mirror views and a dashboard; reads wheel/pedals/shifter through SDL2 with calibration
// profiles and sends force feedback; accepts instructor commands and streams telemetry.
// Draws AI traffic and pedestrians, and in --join mode works as one driver station of a shared
// session hosted by ids_headless --serve (see docs/MULTIDRIVER.md).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <deque>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>
#include "devices.h"
#include "display_views.h"
#include "render_fx.h"
#include "roads_render.h"
#include "vehicle_model.h"
#include "weather_fx.h"
#include "vr_openxr.h"
#include "ids/display.h"
#include "nightvision_fx.h"
#include "ui_text.h"
#include "ids/i18n.h"
#include "ids/licence.h"
#include "ids/autodriver.h"
#include "ids/beamng.h"
#include "ids/calib_wizard.h"
#include <chrono>
#include <fstream>
#include <map>
#include <thread>
#include "ids/session.h"
#include "ids/station_net.h"
#include "raylib.h"
#include "raymath.h"
#include "rlgl.h"

using namespace ids;

// World (X east, Y north, Z up) -> raylib (x, y up, z towards viewer).
static Vector3 V(const Vec3& p) { return {static_cast<float>(p.x), static_cast<float>(p.z), static_cast<float>(-p.y)}; }

static Color surfaceColor(Surface s, bool wet) {
    Color c;
    switch (s) {
        case Surface::Asphalt: c = {70, 72, 76, 255}; break;
        case Surface::Concrete: c = {150, 150, 145, 255}; break;
        case Surface::Gravel: c = {140, 125, 105, 255}; break;
        case Surface::Dirt: c = {130, 95, 60, 255}; break;
        case Surface::Grass: c = {80, 120, 55, 255}; break;
        case Surface::Mud: c = {90, 70, 45, 255}; break;
        case Surface::Sand: c = {196, 170, 120, 255}; break;
        default: c = GRAY;
    }
    bool sealed = s == Surface::Asphalt || s == Surface::Concrete;
    if (wet && sealed) { c.r = static_cast<unsigned char>(c.r * 0.6); c.g = static_cast<unsigned char>(c.g * 0.6); c.b = static_cast<unsigned char>(std::min(255.0, c.b * 0.75 + 20)); }
    else if (wet) { c.r = static_cast<unsigned char>(c.r * 0.62); c.g = static_cast<unsigned char>(c.g * 0.62); c.b = static_cast<unsigned char>(c.b * 0.66); }   // wet earth, sand and mud darken
    return c;
}

// Terrain mesh: non-indexed triangles with vertex colours from the surface map, split into tiles
// so each view draws only the tiles in front of its camera.
struct TerrainTile { Mesh mesh{}; Vector3 centre{}; float radius = 0; };
static std::vector<TerrainTile> buildTerrain(const Terrain& t, double x0, double x1, double y0, double y1, double step) {
    int nx = static_cast<int>((x1 - x0) / step), ny = static_cast<int>((y1 - y0) / step);
    const int tiles = 8;
    std::vector<TerrainTile> out;
    for (int tx = 0; tx < tiles; ++tx)
        for (int ty = 0; ty < tiles; ++ty) {
            int i0 = nx * tx / tiles, i1 = nx * (tx + 1) / tiles, j0 = ny * ty / tiles, j1 = ny * (ty + 1) / tiles;
            if (i1 <= i0 || j1 <= j0) continue;
            Mesh m{};
            m.vertexCount = (i1 - i0) * (j1 - j0) * 6;
            m.triangleCount = m.vertexCount / 3;
            m.vertices = static_cast<float*>(MemAlloc(sizeof(float) * 3 * m.vertexCount));
            m.normals = static_cast<float*>(MemAlloc(sizeof(float) * 3 * m.vertexCount));
            m.colors = static_cast<unsigned char*>(MemAlloc(4 * m.vertexCount));
            int v = 0;
            float lo = 1e9f, hi = -1e9f;
            auto put = [&](double x, double y) {
                double h = t.height(x, y);
                Vec3 n = t.normal(x, y);
                Color c = surfaceColor(t.surface(x, y), t.mapWet(x, y));   // rain wetness is drawn by the shader
                Vector3 p = V({x, y, h}), nn = V(n);
                lo = std::min(lo, p.y); hi = std::max(hi, p.y);
                m.vertices[v * 3] = p.x; m.vertices[v * 3 + 1] = p.y; m.vertices[v * 3 + 2] = p.z;
                m.normals[v * 3] = nn.x; m.normals[v * 3 + 1] = nn.y; m.normals[v * 3 + 2] = nn.z;
                m.colors[v * 4] = c.r; m.colors[v * 4 + 1] = c.g; m.colors[v * 4 + 2] = c.b; m.colors[v * 4 + 3] = 255;
                ++v;
            };
            for (int i = i0; i < i1; ++i)
                for (int j = j0; j < j1; ++j) {
                    double xa = x0 + i * step, xb = xa + step, ya = y0 + j * step, yb = ya + step;
                    // counter-clockwise when seen from above in raylib space
                    put(xa, ya); put(xb, ya); put(xb, yb);
                    put(xa, ya); put(xb, yb); put(xa, yb);
                }
            UploadMesh(&m, false);
            TerrainTile tile;
            tile.mesh = m;
            double cx = x0 + (i0 + i1) * 0.5 * step, cy = y0 + (j0 + j1) * 0.5 * step;
            tile.centre = V({cx, cy, 0.5 * (lo + hi)});
            double hx = (i1 - i0) * 0.5 * step, hy = (j1 - j0) * 0.5 * step;
            tile.radius = static_cast<float>(std::sqrt(hx * hx + hy * hy + 0.25 * (hi - lo) * (hi - lo)));
            out.push_back(tile);
        }
    return out;
}

// Sphere against the current view frustum (call inside BeginMode3D).
static bool sphereVisible(Vector3 c, float r) {
    Matrix m = MatrixMultiply(rlGetMatrixModelview(), rlGetMatrixProjection());
    float rows[4][4] = {{m.m0, m.m4, m.m8, m.m12}, {m.m1, m.m5, m.m9, m.m13}, {m.m2, m.m6, m.m10, m.m14}, {m.m3, m.m7, m.m11, m.m15}};
    for (int i = 0; i < 3; ++i)
        for (int sgn = -1; sgn <= 1; sgn += 2) {
            float a = rows[3][0] + sgn * rows[i][0], b = rows[3][1] + sgn * rows[i][1], cc = rows[3][2] + sgn * rows[i][2], d = rows[3][3] + sgn * rows[i][3];
            float len = std::sqrt(a * a + b * b + cc * cc);
            if ((a * c.x + b * c.y + cc * c.z + d) / len < -r) return false;
        }
    return true;
}

static void drawGroundQuad(const Terrain& t, const OrientedRect& r, Color c, double lift = 0.03) {
    double cs = std::cos(r.heading), sn = std::sin(r.heading);
    auto P = [&](double s, double q) {
        double x = r.center.x + s * cs - q * sn, y = r.center.y + s * sn + q * cs;
        return V({x, y, t.height(x, y) + lift});
    };
    double hl = r.length / 2, hw = r.width / 2;
    Vector3 a = P(-hl, -hw), b = P(hl, -hw), cc = P(hl, hw), d = P(-hl, hw);
    DrawTriangle3D(a, b, cc, c); DrawTriangle3D(a, cc, d, c);
}

static void drawGroundOutline(const Terrain& t, const OrientedRect& r, Color c, double w = 0.12) {
    double cs = std::cos(r.heading), sn = std::sin(r.heading);
    double hl = r.length / 2, hw = r.width / 2;
    for (int side = 0; side < 4; ++side) {
        OrientedRect e;
        if (side < 2) { e.length = r.length; e.width = w; double off = side == 0 ? -hw : hw; e.center = {r.center.x - off * sn, r.center.y + off * cs, 0}; }
        else { e.length = w; e.width = r.width; double off = side == 2 ? -hl : hl; e.center = {r.center.x + off * cs, r.center.y + off * sn, 0}; }
        e.heading = r.heading;
        drawGroundQuad(t, e, c, 0.035);
    }
}

static void drawLaneMarkings(const Terrain& t) {
    for (const auto& ln : t.lanes()) {
        for (std::size_t i = 1; i < ln.points.size(); ++i) {
            Vec3 a = ln.points[i - 1], b = ln.points[i];
            double len = (b - a).length(), hd = std::atan2(b.y - a.y, b.x - a.x);
            Vec3 dir = (b - a) / len, left{-dir.y, dir.x, 0};
            // right edge: solid; left edge: dashed (centre line for two-way roads)
            OrientedRect solid; solid.heading = hd; solid.length = len; solid.width = 0.12;
            solid.center = (a + b) * 0.5 - left * (ln.width / 2);
            drawGroundQuad(t, solid, RAYWHITE, 0.035);
            for (double s = 0; s < len; s += 9.0) {
                OrientedRect dash; dash.heading = hd; dash.length = 3.0; dash.width = 0.12;
                dash.center = a + dir * (s + 1.5) + left * (ln.width / 2);
                drawGroundQuad(t, dash, RAYWHITE, 0.035);
            }
        }
    }
}

static void drawMarkings(const Terrain& t) {
    for (auto& mk : t.raw()["markings"].items()) {
        OrientedRect r;
        r.center = {mk["center"][0].num(), mk["center"][1].num(), 0};
        r.heading = deg2rad(mk.get("heading_deg", 0.0));
        r.length = mk.get("length", 1.0); r.width = mk.get("width", 1.0);
        std::string k = mk.get("kind", "");
        if (k == "stop_line") drawGroundQuad(t, r, RAYWHITE, 0.04);
        else if (k == "brake_marker") drawGroundQuad(t, r, RED, 0.04);
        else if (k == "bay") drawGroundOutline(t, r, RAYWHITE);
        else if (k == "box") drawGroundOutline(t, r, YELLOW);
    }
}

static void drawObstacles(const Terrain& t, const std::set<std::string>& knocked) {
    for (const auto& ob : t.obstacles()) {
        double gz = t.height(ob.area.center.x, ob.area.center.y);
        if (ob.kind == Obstacle::Kind::Cone) {
            Vec3 base{ob.area.center.x, ob.area.center.y, gz};
            if (knocked.count(ob.id)) {
                DrawCylinderEx(V(base + Vec3{0, 0, 0.12}), V(base + Vec3{0.6, 0.2, 0.12}), 0.17f, 0.03f, 10, ORANGE);
            } else {
                DrawCylinderEx(V(base), V(base + Vec3{0, 0, ob.height}), 0.17f, 0.02f, 12, ORANGE);
                DrawCylinderEx(V(base + Vec3{0, 0, 0.35}), V(base + Vec3{0, 0, 0.45}), 0.10f, 0.08f, 12, RAYWHITE);
            }
        } else {
            Vector3 c = V({ob.area.center.x, ob.area.center.y, gz + ob.height / 2});
            rlPushMatrix();
            rlTranslatef(c.x, c.y, c.z);
            rlRotatef(static_cast<float>(rad2deg(ob.area.heading)), 0, 1, 0);
            DrawCube({0, 0, 0}, static_cast<float>(ob.area.length), static_cast<float>(ob.height), static_cast<float>(ob.area.width), {120, 120, 125, 255});
            DrawCubeWires({0, 0, 0}, static_cast<float>(ob.area.length), static_cast<float>(ob.height), static_cast<float>(ob.area.width), DARKGRAY);
            rlPopMatrix();
        }
    }
}

// Recovery drills (docs/RECOVERY.md): anchor trees and pickets, the winch cable and the tow line.
static void drawRecovery(const World& w) {
    const Recovery& R = w.recovery;
    if (!R.enabled()) return;
    for (const auto& a : R.anchors()) {
        double gz = w.terrain.height(a.x, a.y);
        Vec3 base{a.x, a.y, gz};
        if (a.kind == "tree") {
            DrawCylinderEx(V(base), V(base + Vec3{0, 0, 3.2}), 0.22f, 0.16f, 10, {92, 64, 40, 255});
            DrawSphere(V(base + Vec3{0, 0, 4.2}), 1.6f, {52, 96, 44, 255});
        } else {
            DrawCylinderEx(V(base), V(base + Vec3{0, 0, 0.45}), 0.06f, 0.05f, 8, {150, 150, 150, 255});
        }
    }
    for (const auto& l : R.lines(w)) {
        // slack lines sag, taut ones run straight; a cable through a snatch block runs out and back
        Color col = l.kind == 2 ? Color{60, 60, 64, 255} : (l.kind == 1 ? Color{200, 160, 30, 255} : Color{230, 120, 30, 255});
        float r = l.kind == 1 ? 0.04f : 0.015f;
        double sag = l.kind == 1 ? 0.0 : std::max(0.0, 0.25 - std::fabs(l.tensionFrac) * 2.0);
        int seg = l.kind == 1 ? 1 : 8;
        for (int pass = 0; pass < (l.doubled ? 2 : 1); ++pass) {
            Vec3 off = pass ? Vec3{0, 0, 0.08} : Vec3{};
            for (int k = 0; k < seg; ++k) {
                double t0 = static_cast<double>(k) / seg, t1 = static_cast<double>(k + 1) / seg;
                Vec3 p0 = l.a + (l.b - l.a) * t0 + off, p1 = l.a + (l.b - l.a) * t1 + off;
                p0.z -= sag * 4 * t0 * (1 - t0); p1.z -= sag * 4 * t1 * (1 - t1);
                DrawCylinderEx(V(p0), V(p1), r, r, 5, col);
            }
        }
        if (l.doubled) DrawSphere(V(l.b), 0.09f, {200, 40, 40, 255});   // the snatch block
    }
}

// F2: soft-body lattice overlay (beams coloured by stress, suspension blue, mounts purple).
static void drawBeams(const Vehicle& v) {
    const SoftBody& b = v.body();
    for (const auto& bm : b.beams) {
        if (bm.broken) continue;
        Vec3 pa = b.nodes[static_cast<std::size_t>(bm.a)].pos, pb = b.nodes[static_cast<std::size_t>(bm.b)].pos;
        double stress = clamp(std::fabs(bm.lastForce) / std::max(1.0, bm.stiffness * 0.01 * bm.originalRest), 0.0, 1.0);
        Color c = bm.type == BeamType::Suspension ? SKYBLUE : (bm.type == BeamType::Mount ? PURPLE : ColorLerp(GREEN, RED, static_cast<float>(stress)));
        DrawLine3D(V(pa), V(pb), c);
    }
    for (const auto& n : b.nodes) DrawSphere(V(n.pos), 0.04f, YELLOW);
}

// Simulation time for the traffic-signal aspects (the host's clock at a joined station).
static double gSignalTime = 0;
static std::string gCheckHighlight;   // pre-drive check item being looked at (docs/PREDRIVE.md)

// Where on the vehicle a pre-drive check item is (body frame: x forward from the centre, z up from the ground).
static Vec3 checkPoint(const Vehicle& v, const std::string& where, const Json& item) {
    const auto& P = v.profile();
    double L = P.length, Wd = P.width, Hh = P.height;
    if (where == "wheel") {
        int w = static_cast<int>(item.get("wheel", 0.0));
        if (w >= 0 && w < static_cast<int>(v.wheels().size()) && v.wheels()[static_cast<std::size_t>(w)].hub >= 0)
            return v.body().nodes[static_cast<std::size_t>(v.wheels()[static_cast<std::size_t>(w)].hub)].pos;
    }
    Vec3 b{0, 0, Hh * 0.5};
    if (where == "engine") b = {L / 2 - 0.8, 0, std::min(Hh * 0.62, 1.5)};
    else if (where == "front") b = {L / 2, 0, std::min(Hh * 0.55, 1.4)};
    else if (where == "rear") b = {-L / 2, 0, std::min(Hh * 0.5, 1.3)};
    else if (where == "under") b = {item.get("under_x", 0.0) * L, 0, 0.05};
    else if (where == "track_left") b = {0, Wd / 2, 0.5};
    else if (where == "track_right") b = {0, -Wd / 2, 0.5};
    return v.bodyToWorld(b);
}

// Camera for looking at an item from outside the vehicle (walk-round).
static void checkCamera(const Vehicle& v, const std::string& where, const Json& item, Vec3& eye, Vec3& target) {
    const auto& P = v.profile();
    double L = P.length, Wd = P.width;
    target = checkPoint(v, where, item);
    Vec3 e{L * 0.4 + 3, Wd / 2 + 5, 2.6};
    if (where == "engine") e = {L / 2 + 2.2, 1.2, P.height + 1.2};
    else if (where == "front") e = {L / 2 + 5, 1.6, 1.8};
    else if (where == "rear") e = {-L / 2 - 5, -1.6, 1.8};
    else if (where == "under") e = {item.get("under_x", 0.0) * L + 0.6, Wd / 2 + 2.0, 0.55};
    else if (where == "track_left") e = {1.5, Wd / 2 + 4, 1.6};
    else if (where == "track_right") e = {1.5, -Wd / 2 - 4, 1.6};
    else if (where == "wheel") {
        int w = static_cast<int>(item.get("wheel", 0.0));
        double side = w >= 0 && w < static_cast<int>(v.wheels().size()) ? v.wheels()[static_cast<std::size_t>(w)].side : 1.0;
        Vec3 off = v.frame() * Vec3{0.9, side * 2.4, 0};
        eye = target + off; eye.z = target.z + 0.5;
        return;
    }
    eye = v.bodyToWorld(e);
}

// Leak puddles under the trainee's vehicle and a marker on the item being checked.
static void drawCheckCues(const Session& s, double time) {
    if (!s.predrive.enabled() || s.world.vehicles.empty()) return;
    const Vehicle& v = *s.world.vehicles[0];
    Json st = s.predrive.status(s.world);
    for (auto& it : st["items"].items()) {
        std::string id = it.get("id", ""), state = it.get("state", "ok");
        if (state == "leak") {
            Json at = Json::object(); at["under_x"] = it.get("under_x", 0.3);
            Vec3 p = checkPoint(v, "under", at);
            p.z = s.world.terrain.height(p.x, p.y) + 0.012;
            Color c = id == "engine_oil" ? Color{18, 14, 10, 215} : id == "coolant" ? Color{40, 170, 70, 180} : id == "brake_fluid" ? Color{150, 120, 55, 170} : Color{120, 100, 70, 160};
            DrawCylinder(V(p), 0.45f, 0.45f, 0.004f, 20, c);
            if (id == "fuel_leak") DrawCylinder(V(p + Vec3{0, 0, 0.003}), 0.2f, 0.2f, 0.003f, 16, Fade(SKYBLUE, 0.25f));   // sheen
        }
        if (id == gCheckHighlight && it.get("where", "") != "cab") {
            Vec3 p = checkPoint(v, it.get("where", ""), it);
            float r = 0.18f + 0.05f * static_cast<float>(std::sin(time * 5.0));
            DrawSphereWires(V(p), r, 6, 10, YELLOW);
        }
    }
}

struct Scene {
    std::vector<TerrainTile> terrain;
    Model roads{};
    bool built = false, hasRoads = false;
    ids::Season season = ids::Season::None;   // surface colours change with the season (docs/SEASONS.md)
};

// One view of the world with the lit renderer. interiorOf = the vehicle whose cab we sit in (-1: none).
static void drawWorld(ids_render::Renderer& fx, ids_render::VehicleArt& art, ids_render::WeatherFx& wx, const Session& s, Scene& sc, const Camera3D& cam,
                      int own, int interiorOf, bool debug, double time) {
    using namespace ids_render;
    const bool detail = cam.fovy > 40;
    wx.setupView(fx, s, own, cam, detail);
    fx.beginView(cam, detail);
    BeginShaderMode(fx.lit());
    fx.drawSky(cam);
    fx.drawGroundPlane(cam.position);
    fx.setMode(kGround);
    for (const auto& tile : sc.terrain)
        if (sphereVisible(tile.centre, tile.radius)) DrawMesh(tile.mesh, fx.vertexMaterial(), MatrixIdentity());
    if (sc.hasRoads) DrawModel(sc.roads, {0, 0, 0}, 1.0f, WHITE);  // imported roads: surfaces + markings baked
    fx.setMode(kFlat);
    if (!sc.hasRoads) drawLaneMarkings(s.world.terrain);
    drawMarkings(s.world.terrain);
    drawObstacles(s.world.terrain, s.world.knockedCones());
    rlDrawRenderBatchActive();
    for (std::size_t i = 0; i < s.world.vehicles.size(); ++i) art.drawVehicle(fx, *s.world.vehicles[i], static_cast<int>(i) == interiorOf, time);
    drawCheckCues(s, time);
    if (const Vehicle* cas = s.world.recovery.casualty()) art.drawVehicle(fx, *cas, false, time);
    drawRecovery(s.world);
    // camera in world axes for culling (raylib x, y up, z = -north)
    Vec3 eye{cam.position.x, -cam.position.z, cam.position.y};
    Vec3 fwd{cam.target.x - cam.position.x, -(cam.target.z - cam.position.z), 0};
    if (fwd.length2() > 1e-6) fwd = fwd.normalized();
    // narrow mirror views see less of the world; the camera's field of view sets the range
    art.drawTraffic(fx, s, time, eye, fwd, cam.fovy < 40 ? 180.0 : 320.0);
    wx.drawLamps(fx, s.world.terrain, cam, s.env.streetLightsOn());
    art.drawControls(fx, s.world.terrain, gSignalTime, time, eye, fwd, cam.fovy < 40 ? 180.0 : 400.0);
    EndShaderMode();
    wx.drawOverlays3D(s, own, cam, detail, interiorOf >= 0);
    if (debug) for (const auto& v : s.world.vehicles) drawBeams(*v);
}

// Sun shadow casters: vehicles, traffic, pedestrians and obstacles.
static void drawCasters(ids_render::Renderer& fx, ids_render::VehicleArt& art, const Session& s, double time, const Vec3& focus) {
    for (const auto& v : s.world.vehicles) if ((v->position() - focus).length() < 60) art.drawVehicle(fx, *v, false, time);
    if (const Vehicle* cas = s.world.recovery.casualty(); cas && (cas->position() - focus).length() < 60) art.drawVehicle(fx, *cas, false, time);
    art.drawTraffic(fx, s, time, focus, {0, 0, 0}, 40.0);   // only what falls inside the shadow map
    drawObstacles(s.world.terrain, s.world.knockedCones());
}

static Camera3D mirrorCamera(const Vehicle& v, const Vec3& mirrorBody, double yawOffsetDeg) {
    Camera3D c{};
    Vec3 p = v.bodyToWorld(mirrorBody);
    double yaw = kPi + deg2rad(yawOffsetDeg);
    Vec3 dir = v.frame() * Vec3{std::cos(yaw), std::sin(yaw), -0.04};
    c.position = V(p); c.target = V(p + dir * 10); c.up = V(v.frame().c2);
    c.fovy = 28; c.projection = CAMERA_PERSPECTIVE;
    return c;
}

int main(int argc, char** argv) {
    std::string dataDir = "data", lessonPath = "data/lessons/basic_moveoff_stop.json", devicesPath, telemetry;
    int instructorPort = 9100, width = 1600, height = 900;
    bool fullscreen = false, listDevices = false, autoDrive = false, startDebug = false, startHelp = true, hud = true, startHatchUp = false;
    bool startBlackout = false, startNvg = false, nvgWhite = false;   // blackout lights / night-vision device at the start
    int startCam = 1;
    int quality = 2;
    if (const char* g = std::getenv("IDS_GRAPHICS")) { std::string q = g; quality = q == "low" ? 0 : (q == "medium" ? 1 : 2); }   // station-wide default
    float startOrbit[3] = {0.6f, 0.35f, 14.0f};
    double screenshotAt = -1; std::string screenshotPath = "ids_viewer.png";
    int benchFrames = 0;   // --bench N: draw N frames as fast as possible and print the frame times
    std::string joinHost;    // --join: driver station of a shared session hosted elsewhere
    int joinSlot = 0;
    std::string weatherArg;      // --weather "night rain": conditions at the start (as the instructor command)
    bool othersParked = false;   // local shared lesson: other trainee vehicles parked instead of reference drivers
    std::vector<std::string> motionPaths;   // --motion: motion platform cueing + UDP output (docs/MOTION.md)
    std::string beamngPath;      // --beamng: optional BeamNG.tech vehicle physics (docs/BEAMNG.md)
    std::string displayPath;     // --display: monitor / triple-screen / VR rig file (docs/DISPLAYS.md)
    bool vrArg = false, sizeGiven = false;
    std::string langArg;         // --lang ha|yo|ig|en: on-screen language (docs/LANGUAGES.md)
    bool startCalibrate = false; // --calibrate: open the wheel/pedal calibration at the start (Shift+F1 any time)
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "--lesson") lessonPath = next();
        else if (a == "--data") dataDir = next();
        else if (a == "--devices") devicesPath = next();
        else if (a == "--telemetry") telemetry = next();
        else if (a == "--instructor-port") instructorPort = std::atoi(next().c_str());
        else if (a == "--fullscreen") fullscreen = true;
        else if (a == "--size") { width = std::atoi(next().c_str()); height = std::atoi(next().c_str()); sizeGiven = true; }
        else if (a == "--display") displayPath = next();
        else if (a == "--vr") vrArg = true;
        else if (a == "--list-devices") listDevices = true;
        else if (a == "--calibrate") startCalibrate = true;
        else if (a == "--auto") autoDrive = true;
        else if (a == "--camera") startCam = std::atoi(next().c_str());
        else if (a == "--debug-beams") startDebug = true;
        else if (a == "--no-help") startHelp = false;
        else if (a == "--hatch-up") startHatchUp = true;
        else if (a == "--blackout") startBlackout = true;
        else if (a == "--nvg") startNvg = true;
        else if (a == "--nvg-white") nvgWhite = true;
        else if (a == "--no-hud") hud = false;
        else if (a == "--screenshot") { screenshotAt = std::atof(next().c_str()); screenshotPath = next(); }
        else if (a == "--join") joinHost = next();
        else if (a == "--slot") joinSlot = std::atoi(next().c_str());
        else if (a == "--others-parked") othersParked = true;
        else if (a == "--beamng") beamngPath = next();
        else if (a == "--motion") motionPaths.push_back(next());
        else if (a == "--bench") benchFrames = std::atoi(next().c_str());
        else if (a == "--weather") weatherArg = next();
        else if (a == "--lang") langArg = next();
        else if (a == "--quality") { std::string q = next(); quality = q == "low" ? 0 : (q == "medium" ? 1 : 2); }
        else if (a == "--orbit") { startOrbit[0] = static_cast<float>(std::atof(next().c_str())); startOrbit[1] = static_cast<float>(std::atof(next().c_str())); startOrbit[2] = static_cast<float>(std::atof(next().c_str())); }
        else { std::printf("usage: ids_viewer [--lesson FILE] [--data DIR] [--devices CAL.json] [--telemetry HOST:PORT]\n"
                           "                  [--instructor-port N] [--fullscreen] [--size W H] [--list-devices] [--calibrate] [--auto]\n"
                           "                  [--others-parked] [--quality low|medium|high] [--orbit YAW PITCH DIST] [--no-hud]\n"
                           "                  [--bench FRAMES] [--beamng BRIDGE.json] [--display RIG.json] [--vr]\n"
                           "                  [--motion PLATFORM.json] [--lang en|ha|yo|ig]\n"
                           "                  [--weather \"night rain\" | \"time 21:30 fog 120\"]\n"
                           "       ids_viewer --join HOST_IP --slot N [--instructor-port BASE] [--data DIR] [--devices CAL.json] ...\n"
                           "  --join: drive slot N (0 = Station 1) of a shared session hosted by ids_headless --serve on\n"
                           "          HOST_IP; this station talks to UDP port BASE+N (default 9100+N).\n"
                           "  --others-parked: with a shared lesson run locally, park the other trainee vehicles\n"
                           "          instead of giving them reference drivers.\n"
                           "  --beamng: use a running, separately licensed BeamNG.tech for the vehicle physics\n"
                           "          (docs/BEAMNG.md; example settings in data/beamng/bridge.json).\n"
                           "  --display: one monitor, three monitors (triple screen) or VR headset, measured for this rig\n"
                           "          (docs/DISPLAYS.md; examples in data/display/). Default: data/display/station.json if present.\n"
                           "  --vr: drive in a VR headset through the active OpenXR runtime (same as a display file with mode vr).\n"
                           "  --motion: drive a motion platform (washout cueing + UDP output, docs/MOTION.md;\n"
                           "          example data/motion/generic_6dof.json). Repeatable.\n"
                           "  --calibrate: open the guided wheel, pedal, handbrake and shifter calibration (also Shift+F1\n"
                           "          while driving); it saves to the --devices file, else data/devices/station.json.\n"
                           "  --lang: on-screen language: en English, ha Hausa, yo Yoruba, ig Igbo (F12 changes it while\n"
                           "          driving). Default: IDS_LANG, else data/lang/station.txt, else English.\n"); return 0; }
    }

    DeviceManager devices;
    devices.init();
    if (listDevices) {
        devices.poll();
        std::printf("%s", devices.describe().c_str());
        // Live values: a line is printed whenever an axis moves or a button changes, so each control
        // shows up as you move it. (raylib's WaitTime busy-waits on GetTime(), which stays at 0 with no
        // window open, so this loop sleeps with the standard library instead.)
        std::printf("\nRest values (nothing touched):\n");
        std::map<std::string, std::vector<double>> lastAxes;
        std::map<std::string, std::vector<bool>> lastButtons;
        for (auto& d : devices.states()) {
            std::printf("  %s:", d.name.c_str());
            for (std::size_t a = 0; a < d.axes.size(); ++a) std::printf(" a%zu=%.0f", a, d.axes[a]);
            std::printf("\n");
            lastAxes[d.guid] = d.axes; lastButtons[d.guid] = d.buttons;
        }
        std::printf("\nNow move one control at a time; each change is listed below (Ctrl+C to stop).\n"
                    "Note: some pedals read 0 until they are first pressed.\n\n");
        std::fflush(stdout);
        for (;;) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            devices.poll();
            for (auto& d : devices.states()) {
                auto& la = lastAxes[d.guid];
                auto& lb = lastButtons[d.guid];
                la.resize(d.axes.size(), 0.0); lb.resize(d.buttons.size(), false);
                for (std::size_t a = 0; a < d.axes.size(); ++a)
                    if (std::fabs(d.axes[a] - la[a]) > 3000) {
                        std::printf("%-32s axis %zu = %6.0f\n", d.name.substr(0, 32).c_str(), a, d.axes[a]);
                        la[a] = d.axes[a];
                    }
                for (std::size_t b = 0; b < d.buttons.size(); ++b)
                    if (d.buttons[b] != lb[b]) {
                        std::printf("%-32s button %zu %s\n", d.name.substr(0, 32).c_str(), b, d.buttons[b] ? "pressed" : "released");
                        lb[b] = d.buttons[b];
                    }
            }
            std::fflush(stdout);
        }
        return 0;
    }
    CalibrationProfile cal;
    bool haveCal = false;
    bool rigPedalsSeen = false;   // the calibrated pedals have answered at least once in this run
    if (!devicesPath.empty()) { cal = CalibrationProfile::fromJson(Json::loadFile(devicesPath)); haveCal = true; }

    Session s;
    std::string err;
    const bool joined = !joinHost.empty();
    StationClient client;
    int own = 0;   // the trainee vehicle this station drives
    std::string joinedLesson;
    // Ask the host which shared lesson it runs and load the same one here to draw the world.
    auto joinHostSession = [&]() -> bool {
        Json r = client.request("join", 1.0);
        if (!r.isObject() || !r.getBool("ok", true) || !r.has("lesson_id")) {
            std::fprintf(stderr, "join: %s\n", r.isObject() && r.has("error") ? r["error"].str().c_str() : "no reply from host");
            return false;
        }
        std::string id = r["lesson_id"].str();
        if (id != joinedLesson || s.world.vehicles.empty()) {
            if (!s.load(dataDir + "/lessons/" + id + ".json", dataDir, &err)) { std::fprintf(stderr, "join: cannot load lesson %s here: %s\n", id.c_str(), err.c_str()); return false; }
            joinedLesson = id;
        }
        own = std::min(joinSlot, s.slots() - 1);
        return true;
    };
    if (joined) {
        if (joinSlot < 0 || !client.connect(joinHost, (instructorPort > 0 ? instructorPort : 9100) + joinSlot)) {
            std::fprintf(stderr, "error: cannot reach host %s (give its numeric IPv4 address) on port %d\n", joinHost.c_str(), (instructorPort > 0 ? instructorPort : 9100) + joinSlot);
            return 1;
        }
        bool ok = false;
        for (int attempt = 0; attempt < 10 && !ok; ++attempt) ok = joinHostSession();
        if (!ok) return 1;
        if (joinSlot >= s.slots()) { std::fprintf(stderr, "error: the host's lesson has %d driver slots (0..%d)\n", s.slots(), s.slots() - 1); return 1; }
        std::printf("joined %s as %s (slot %d of %d)\n", joinHost.c_str(), s.slotLabel(own).c_str(), own, s.slots());
        if (!telemetry.empty()) std::printf("note: --telemetry is ignored at a joined station (subscribe at the host instead)\n");
    } else {
        if (!s.load(lessonPath, dataDir, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        if (!telemetry.empty()) { auto c = telemetry.find(':'); s.enableTelemetry(telemetry.substr(0, c), std::atoi(telemetry.substr(c + 1).c_str())); }
        if (instructorPort > 0 && !s.enableInstructorPort(instructorPort)) std::printf("warning: instructor port %d unavailable\n", instructorPort);
        if (!weatherArg.empty()) {
            Json r = s.command("weather " + weatherArg);
            if (!r["ok"].boolean()) { std::fprintf(stderr, "error: --weather: %s\n", r["error"].str().c_str()); return 1; }
        }
    }
    if (!motionPaths.empty()) {
        if (joined) { std::fprintf(stderr, "error: --motion belongs on the host at a shared session (ids_headless --serve --motion CONFIG with \"slot\": N), not on a joined station\n"); return 1; }
        for (auto& mp : motionPaths) {
            err.clear();
            MotionConfig mc = MotionConfig::loadFile(mp, &err);
            if (!err.empty() || !s.addMotion(mc, &err)) { std::fprintf(stderr, "error: --motion %s: %s\n", mp.c_str(), err.c_str()); return 1; }
            std::printf("motion platform \"%s\" (tuning %s) follows slot %d, %zu output(s)\n", mc.name.c_str(), mc.tuningStatus.c_str(), mc.slot, mc.outputs.size());
        }
    }
    std::unique_ptr<BeamngBridge> beamng;
    bool beamngReported = false;
    if (!beamngPath.empty()) {
        if (joined) { std::fprintf(stderr, "error: --beamng belongs on the host (ids_headless --serve --beamng), not on a joined station\n"); return 1; }
        beamng.reset(new BeamngBridge(BeamngConfig::loadFile(beamngPath)));
        if (!beamng->connect(&err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        s.world.external = beamng.get();
        std::printf("BeamNG.tech bridge connected (%s, inputs from %s)\n", beamng->config().lockstep ? "lockstep" : "realtime", beamng->inputsFromBeamng() ? "BeamNG" : "this station");
    }

    // ---- driver display: built-in camera, measured monitor(s), or VR headset
    DisplayRig rig;
    if (displayPath.empty() && std::filesystem::exists(dataDir + "/display/station.json")) displayPath = dataDir + "/display/station.json";
    if (!displayPath.empty()) {
        std::string derr;
        rig = DisplayRig::loadFile(displayPath, &derr);
        if (!derr.empty()) { std::fprintf(stderr, "error: --display: %s\n", derr.c_str()); return 1; }
        for (const auto& p : rig.validate()) std::fprintf(stderr, "display warning (%s): %s\n", displayPath.c_str(), p.c_str());
        if (rig.monitors()) {
            std::printf("display: %s, %zu screen%s, %.0f deg across", rig.name.empty() ? displayPath.c_str() : rig.name.c_str(), rig.screens().size(),
                        rig.screens().size() == 1 ? "" : "s", rig.totalHfovDeg());
            for (const auto& sc : rig.screens()) std::printf(" [%.0f x %.0f deg]", sc.hfovDeg(), sc.vfovDeg());
            std::printf("\n");
        }
    }
    if (vrArg) rig.mode = DisplayRig::Mode::Vr;
    const bool wantVr = rig.mode == DisplayRig::Mode::Vr;
    const std::vector<DisplayRig::Screen> rigScreens = rig.screens();

    SetConfigFlags(FLAG_MSAA_4X_HINT | FLAG_WINDOW_RESIZABLE | (benchFrames > 0 || wantVr ? 0 : FLAG_VSYNC_HINT));
    InitWindow(width, height, "IDS - Indigenous Driving Simulator");
    if (rig.monitors() && rig.spanWindow && !sizeGiven && rigScreens.size() == 3) std::printf("display: %s\n", ids_view::spanWindowOverMonitors());
    else if (fullscreen) ToggleFullscreen();
    SetTargetFPS(benchFrames > 0 ? 0 : 60);
    // On-screen language (trainee text only; the simulation and scoring are the same in every language).
    Lang L;
    {
        std::string code = Lang::chooseCode(dataDir, langArg), lerr;
        if (!L.load(dataDir, code, &lerr) && code != "en") std::fprintf(stderr, "language: %s (using English)\n", lerr.c_str());
        if (!ids_ui::init(L, dataDir)) L.load(dataDir, "en");
        if (L.needsReview()) std::printf("language: %s is a draft machine translation awaiting native-speaker review\n", L.info().name.c_str());
    }
    double langToastUntil = 0;
    // Offline licence (docs/LICENSING.md): off unless the site's policy turns it on.
    const LicenceStatus lic = licence::checkInstalled(dataDir);
    {
        Json si = lic.toJson();
        si["language"] = L.code();
        si["role"] = joined ? "driver_station_joined" : "driver_station";
        si["host"] = licence::hostName();
        s.stationInfo = si;
    }
    if (lic.shouldWarn()) std::fprintf(stderr, "licence: %s\n", lic.message.c_str());
    if (lic.shouldBlock()) {
        // the site has chosen to stop unlicensed stations: say why and how to fix it, then close
        while (!WindowShouldClose()) {
            BeginDrawing();
            ClearBackground({60, 10, 10, 255});
            const int sw = GetScreenWidth();
            int y = GetScreenHeight() / 3;
            auto centre = [&](const std::string& t, int size, Color c) { ids_ui::drawText(t, sw / 2 - ids_ui::measureText(t, size) / 2, y, size, c); y += size + 18; };
            centre(L.trf("licence.unlicensed", {lic.stationId}), 36, RAYWHITE);
            centre(ids_ui::fit(lic.message, 20, sw - 40), 20, LIGHTGRAY);
            centre("Station ID: " + lic.stationId, 28, GOLD);
            centre("ids_licence request --name \"Rig N\"  ->  issuer  ->  ids_licence install licence.json", 18, LIGHTGRAY);
            centre("Esc to close", 16, GRAY);
            EndDrawing();
        }
        ids_ui::shutdown();
        CloseWindow();
        devices.shutdown();
        return 3;
    }
    // VR headset (optional): the headset paces the frames; the desktop window shows the left eye.
    ids_vr::Session vr;
    bool vrOn = false;
    RenderTexture2D eyeRT[2] = {};
    RenderTexture2D vrPanel{};
    unsigned int vrBlitFbo = 0;
    if (wantVr) {
        std::string verr;
        if (!vr.init(rig.vrSupersample, &verr)) {
            std::fprintf(stderr, "VR: %s - continuing on the monitor\n", verr.c_str());
        } else {
            vrOn = true;
            std::printf("VR: %s\n", vr.description().c_str());
            for (auto& e : eyeRT) e = LoadRenderTexture(vr.width(), vr.height());
            vrPanel = LoadRenderTexture(640, 150);
            vrBlitFbo = rlLoadFramebuffer();
        }
    }
    bool vrPacing = false;   // the headset session is running and sets the frame rate
    std::vector<double> benchTimes;
    double benchLast = 0;
    SetExitKey(KEY_NULL);

    ids_render::Renderer fx;
    ids_render::Quality rq; rq.level = quality;
    fx.init(rq);
    ids_render::VehicleArt art;
    art.init(quality);
    ids_render::WeatherFx wx;
    wx.init(quality);
    ids_render::NightVisionFx nv;
    nv.init();
    nv.setWhitePhosphor(nvgWhite);
    Scene sc;
    auto rebuildScene = [&]() {
        if (sc.built) for (auto& tile : sc.terrain) UnloadMesh(tile.mesh);
        if (sc.hasRoads) UnloadModel(sc.roads);
        double gx0, gx1, gy0, gy1, gstep;
        groundMeshRegion(s.world.terrain, gx0, gx1, gy0, gy1, gstep);
        sc.terrain = buildTerrain(s.world.terrain, gx0, gx1, gy0, gy1, gstep);
        sc.hasRoads = buildRoadModel(s.world.terrain, surfaceColor, sc.roads);
        if (sc.hasRoads) sc.roads.materials[0].shader = fx.lit();
        wx.buildLamps(s.world.terrain);
        sc.season = s.world.terrain.season();
        sc.built = true;
    };
    rebuildScene();
    RenderTexture2D mirrorTex[3] = {LoadRenderTexture(420, 220), LoadRenderTexture(420, 220), LoadRenderTexture(560, 160)};

    std::vector<AutoDriverPlan> legs;
    AutoDriver driver; std::size_t leg = 0;
    auto slotLessonFile = [&](int i) { return s.shared ? dataDir + "/lessons/" + s.lessonOf(i).id + ".json" : s.lessonPath; };
    auto loadLegs = [&]() {
        legs = AutoDriverPlan::fromLessonJson(Json::loadFile(slotLessonFile(own))["autodriver"]); leg = 0;
        if (!legs.empty()) driver.setPlan(legs[0]);
    };
    if (autoDrive) loadLegs();
    // Local shared lesson: the other trainee vehicles get reference drivers (or stay parked).
    std::vector<std::vector<AutoDriverPlan>> otherLegs;
    std::vector<AutoDriver> others; std::vector<std::size_t> otherLeg;
    auto loadOthers = [&]() {
        otherLegs.assign(static_cast<std::size_t>(s.slots()), {}); others.assign(static_cast<std::size_t>(s.slots()), AutoDriver{}); otherLeg.assign(static_cast<std::size_t>(s.slots()), 0);
        if (joined || othersParked) return;
        for (int i = 0; i < s.slots(); ++i) {
            if (i == own) continue;
            auto ui = static_cast<std::size_t>(i);
            otherLegs[ui] = AutoDriverPlan::fromLessonJson(Json::loadFile(slotLessonFile(i))["autodriver"]);
            if (!otherLegs[ui].empty()) others[ui].setPlan(otherLegs[ui][0]);
        }
    };
    loadOthers();
    const bool sharedLocal = !joined && (s.slots() > 1 || s.traffic.enabled());
    auto ownAuto = [&]() {
        if ((sharedLocal || (!joined && (!s.world.terrain.controls().empty() || !s.hazards.empty()))) && !driver.plan().reverse) { bool u = false; double cap = s.advisorySpeed(own, driver.plan().path, driver.targetIndex(), &u); driver.setSpeedCap(cap, u); }
        DriverConditions dc = s.driverConditions(own);
        driver.setConditions(dc.headlights, dc.fogLights, dc.wipers, dc.maxKph, dc.blackout, dc.nightVision);
        for (auto& c : driver.takeCommands()) s.command(own > 0 ? "@" + std::to_string(own) + " " + c : c);   // trailer controls
        DriverInputs r = driver.update(*s.world.vehicles[static_cast<std::size_t>(own)], World::kControlDt);
        if (driver.done() && leg + 1 < legs.size()) driver.setPlan(legs[++leg]);
        return r;
    };
    // one 10 ms tick of a local session: this station's inputs plus the other slots' reference drivers
    auto tickLocal = [&](const DriverInputs& mine) {
        if (s.slots() == 1 && !s.traffic.enabled()) { s.tick(mine); return; }
        std::vector<DriverInputs> ins(static_cast<std::size_t>(s.slots()));
        for (int i = 0; i < s.slots(); ++i) {
            auto ui = static_cast<std::size_t>(i);
            if (i == own) { ins[ui] = mine; continue; }
            if (otherLegs[ui].empty() || s.assessorOf(i).finished()) { ins[ui].handbrake = 1; ins[ui].ignition = false; continue; }
            bool u = false; double cap = s.advisorySpeed(i, others[ui].plan().path, others[ui].targetIndex(), &u);
            others[ui].setSpeedCap(cap, u);
            DriverConditions dc = s.driverConditions(i);
            others[ui].setConditions(dc.headlights, dc.fogLights, dc.wipers, dc.maxKph, dc.blackout, dc.nightVision);
            for (auto& c : others[ui].takeCommands()) s.command(i > 0 ? "@" + std::to_string(i) + " " + c : c);
            ins[ui] = others[ui].update(*s.world.vehicles[ui], World::kControlDt);
            if (others[ui].done() && otherLeg[ui] + 1 < otherLegs[ui].size()) others[ui].setPlan(otherLegs[ui][++otherLeg[ui]]);
        }
        s.tickAll(ins);
    };
    double nextLogRequest = 0;
    std::size_t joinedLogSeen = 0;

    // Keyboard driver state
    DriverInputs kb;
    kb.seatbelt = false;
    kb.blackout = startBlackout; kb.nightVision = startNvg;
    int camMode = startCam;  // 0 driver, 1 chase, 2 orbit, 3 top
    float orbitYaw = startOrbit[0], orbitPitch = startOrbit[1], orbitDist = startOrbit[2];
    bool debug = startDebug, help = startHelp, mirrorsOn = true;
    bool hatchUp = startHatchUp;   // tracked / protected vehicles with a driver's hatch: head out (U)
    std::string recoveryMsg; double recoveryMsgUntil = 0;   // last winch / tow action or refusal (recovery lessons)
    bool checkOpen = false; int checkSel = 0;            // first parade check panel (- key; docs/PREDRIVE.md)
    std::string checkMsg; double checkMsgUntil = 0;
    // guided calibration (Shift+F1 / --calibrate) and the "controls look pressed at rest" check
    std::unique_ptr<CalibrationWizard> calib;
    bool calibPaused = false;
    std::string calibMsg; double calibMsgUntil = 0;
    std::vector<std::string> restWarn;          // controls that read pressed with nobody touching them
    double restClock = 0, restSuspectT = 0, restCleanT = 0;
    const std::string calibPath = devicesPath.empty() ? dataDir + "/devices/station.json" : devicesPath;
    auto openCalibration = [&]() {
        calib.reset(new CalibrationWizard(cal));
        if (!joined && !s.paused) { s.command("pause"); calibPaused = true; }
    };
    auto closeCalibration = [&]() {
        calib.reset();
        if (calibPaused && s.paused) s.command("resume");
        calibPaused = false;
    };
    if (startCalibrate) openCalibration();
    double accumulator = 0;
    double lookYaw = 0;
    std::deque<std::string> recentLog;
    std::size_t logSeen = 0;
    std::uint64_t seenGeneration = s.generation();

    ids_vr::Frame vrFrame;
    Vec3 vrHeadFwd{1, 0, 0};   // driver's head direction in body axes, from the headset (mirror checks)
    while (!WindowShouldClose()) {
        if (sc.built && s.world.terrain.season() != sc.season) rebuildScene();   // instructor changed the season
        bool vrFrameBegun = false;
        if (vrOn) {
            if (!vr.poll()) break;   // the runtime asked us to close
            if (vr.running() != vrPacing) { vrPacing = vr.running(); SetTargetFPS(vrPacing || benchFrames > 0 ? 0 : 60); }
            vrFrameBegun = vr.beginFrame(vrFrame);
            if (IsKeyPressed(KEY_HOME)) vr.recenter();
        }
        double frameDt = std::min(0.1, static_cast<double>(GetFrameTime()));
        devices.poll();
        const DriverInputs kbBeforeKeys = kb;
        // Keyboards whose top row sends media keys unless Fn is held: Ctrl+H/P/R/K stand in for F1/F3/F4/Shift+F1.
        const bool ctrlKey = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);   // the calibration screen keeps the driving keys out
        if (calib) {
            calib->update(devices.states(), frameDt);
            if (IsKeyPressed(KEY_ESCAPE)) closeCalibration();
            else if (IsKeyPressed(KEY_BACKSPACE)) calib->restart();
            else if (IsKeyPressed(KEY_S) && calib->canSkip()) calib->skip();
            else if (calib->done() && (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER))) {
                CalibrationProfile res = calib->result();
                std::time_t now = std::time(nullptr);
                char when[40]; std::strftime(when, sizeof when, "%Y-%m-%d %H:%M", std::localtime(&now));
                res.name = std::string("Calibrated on this station ") + when;
                std::error_code ec;
                if (std::filesystem::exists(calibPath)) std::filesystem::copy_file(calibPath, calibPath + ".bak", std::filesystem::copy_options::overwrite_existing, ec);
                std::ofstream f(calibPath, std::ios::binary | std::ios::trunc);
                f << res.toJson().dump(2) << "\n";
                f.close();
                if (f) {
                    cal = res; haveCal = true; rigPedalsSeen = false;
                    restWarn.clear(); restClock = restSuspectT = restCleanT = 0;
                    calibMsg = L.trf("calib.saved", {calibPath});
                    std::printf("calibration saved to %s\n", calibPath.c_str());
                } else calibMsg = L.trf("calib.save_failed", {calibPath});
                calibMsgUntil = GetTime() + 8;
                closeCalibration();
            }
        } else if ((IsKeyPressed(KEY_F1) && (IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT))) || (ctrlKey && IsKeyPressed(KEY_K))) openCalibration();

        // ---- keyboard input (also used alongside devices for buttons)
        // first parade check panel: - opens and closes it; while open the keys work the panel
        // (Up/Down item, Enter inspect, O serviceable, D defect, T top up, F check complete)
        if (IsKeyPressed(KEY_MINUS) || IsKeyPressed(KEY_KP_SUBTRACT)) {
            if (joined || !s.predrive.enabled()) { checkMsg = L.tr(joined ? "check.not_joined" : "check.none"); checkMsgUntil = GetTime() + 4; }
            else checkOpen = !checkOpen;
        }
        if (checkOpen && (joined || !s.predrive.enabled())) checkOpen = false;
        if (IsKeyPressed(KEY_SPACE)) kb.handbrake = kb.handbrake > 0.5 ? 0 : 1;
        if (IsKeyPressed(KEY_I)) kb.ignition = !kb.ignition;
        if (checkOpen) {
            const auto& items = s.predrive.items();
            int n = static_cast<int>(items.size());
            checkSel = std::clamp(checkSel, 0, std::max(0, n - 1));
            if (IsKeyPressed(KEY_DOWN) || IsKeyPressed(KEY_S)) checkSel = (checkSel + 1) % std::max(1, n);
            if (IsKeyPressed(KEY_UP) || IsKeyPressed(KEY_W)) checkSel = (checkSel + n - 1) % std::max(1, n);
            std::string cc;
            if (n > 0) {
                const std::string& id = items[static_cast<std::size_t>(checkSel)].id;
                if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER)) cc = "check inspect " + id;
                if (IsKeyPressed(KEY_O)) cc = "check ok " + id;
                if (IsKeyPressed(KEY_D)) cc = "check defect " + id;
                if (IsKeyPressed(KEY_T)) cc = "check topup " + id;
            }
            if (IsKeyPressed(KEY_F)) cc = "check done";
            if (!cc.empty()) {
                Json r = s.command(cc);
                if (!r["ok"].boolean()) { checkMsg = r.has("refused") ? L.tr("check.refuse." + r.get("refused", "")) : r.get("error", ""); checkMsgUntil = GetTime() + 5; }
                else if (cc == "check done") { checkMsg = L.tr("check.done_msg"); checkMsgUntil = GetTime() + 6; checkOpen = false; }
            }
            // the driver is out of the cab: no pedals or steering from the keyboard
            kb.throttle = 0; kb.brake = 0; kb.clutch = 0; kb.starter = false; kb.horn = false; kb.shiftUp = kb.shiftDown = false;
            kb.steeringWheelDeg *= std::pow(0.15, frameDt);
            if (IsKeyPressed(KEY_V)) { kb.headlights = !kb.headlights; if (!kb.headlights) kb.highBeam = false; }   // lamps can be tried during the check
            if (IsKeyPressed(KEY_H) && !ctrlKey) kb.hazard = !kb.hazard;
            if (IsKeyPressed(KEY_G)) kb.horn = true;
            gCheckHighlight = n > 0 ? items[static_cast<std::size_t>(checkSel)].id : std::string();
        } else {
            gCheckHighlight.clear();
            double steerRate = 360.0 * frameDt;
            double lock = s.world.vehicles[static_cast<std::size_t>(own)]->profile().steering.lockToLockDeg / 2;
            if (IsKeyDown(KEY_LEFT) || IsKeyDown(KEY_A)) kb.steeringWheelDeg = std::min(lock, kb.steeringWheelDeg + steerRate);
            else if (IsKeyDown(KEY_RIGHT) || IsKeyDown(KEY_D)) kb.steeringWheelDeg = std::max(-lock, kb.steeringWheelDeg - steerRate);
            else kb.steeringWheelDeg *= std::pow(0.15, frameDt);  // self-centre
            auto ramp = [&](double& v, bool on, double up, double down) { v = clamp(v + (on ? up : -down) * frameDt, 0.0, 1.0); };
            ramp(kb.throttle, IsKeyDown(KEY_UP) || IsKeyDown(KEY_W), 1.5, 3.0);
            ramp(kb.brake, IsKeyDown(KEY_DOWN) || IsKeyDown(KEY_S), 2.0, 4.0);
            ramp(kb.clutch, IsKeyDown(KEY_Q) || IsKeyDown(KEY_LEFT_SHIFT), 4.0, 1.2);
            for (int g = 1; g <= 6; ++g) if (IsKeyPressed(KEY_ONE + g - 1)) kb.gear = g;
            if (IsKeyPressed(KEY_R) && !ctrlKey) kb.gear = -1;
            if (IsKeyPressed(KEY_N) || IsKeyPressed(KEY_ZERO)) kb.gear = 0;
            kb.shiftUp = IsKeyDown(KEY_E); kb.shiftDown = IsKeyDown(KEY_Z);
            kb.autoSelector = IsKeyPressed(KEY_F5) ? 'P' : IsKeyPressed(KEY_F6) ? 'R' : IsKeyPressed(KEY_F7) ? 'N' : IsKeyPressed(KEY_F8) ? 'D' : kb.autoSelector;
            kb.starter = IsKeyDown(KEY_ENTER);
            if (IsKeyPressed(KEY_ENTER) && !kb.ignition && !calib) {   // the starter does nothing with the ignition off
                checkMsg = L.tr("hud.ignition_first"); checkMsgUntil = GetTime() + 4;
            }
            if (IsKeyPressed(KEY_B)) kb.seatbelt = !kb.seatbelt;
            if (IsKeyPressed(KEY_COMMA)) { kb.indicatorLeft = !kb.indicatorLeft; kb.indicatorRight = false; }
            if (IsKeyPressed(KEY_PERIOD)) { kb.indicatorRight = !kb.indicatorRight; kb.indicatorLeft = false; }
            if (IsKeyPressed(KEY_H) && !ctrlKey) kb.hazard = !kb.hazard;
            kb.horn = IsKeyDown(KEY_G);
            // lights and wipers: V headlights, X main beam, F fog lamps, ; wipers (off, intermittent, normal, fast)
            if (IsKeyPressed(KEY_V)) { kb.headlights = !kb.headlights; if (!kb.headlights) kb.highBeam = false; }
            if (IsKeyPressed(KEY_X)) kb.highBeam = !kb.highBeam;
            if (IsKeyPressed(KEY_F)) kb.fogLights = !kb.fogLights;
            if (IsKeyPressed(KEY_SEMICOLON)) kb.wipers = (kb.wipers + 1) % 4;
            // military light discipline: ' blackout lights (headlamps stay dark), / night-vision goggles or periscope
            if (IsKeyPressed(KEY_APOSTROPHE)) kb.blackout = !kb.blackout;
            // four-wheel drive (docs/FOURWD.md): [ steps the selector towards 4L, ] back towards 2H, = rear diff lock
            if (const Vehicle& ov = *s.world.vehicles[static_cast<std::size_t>(own)]; ov.profile().transfer.present) {
                int base = kb.transfer >= 0 ? kb.transfer : ov.transfer().requested;
                if (IsKeyPressed(KEY_LEFT_BRACKET)) kb.transfer = std::min(2, base + 1);
                if (IsKeyPressed(KEY_RIGHT_BRACKET)) kb.transfer = std::max(0, base - 1);
                if (IsKeyPressed(KEY_EQUAL)) kb.diffLock = !kb.diffLock;
            }
            if (IsKeyPressed(KEY_SLASH)) kb.nightVision = !kb.nightVision;
            if (IsKeyPressed(KEY_BACKSLASH)) nv.setWhitePhosphor(!nv.whitePhosphor());
        }
        // Looking at a mirror (head turn) counts as an observation check.
        lookYaw = IsKeyDown(KEY_J) ? 60 : IsKeyDown(KEY_L) ? -60 : (IsKeyDown(KEY_K) ? 180 : 0);
        kb.mirrorCheckLeft = IsKeyDown(KEY_J); kb.mirrorCheckRight = IsKeyDown(KEY_L); kb.mirrorCheckCentre = IsKeyDown(KEY_K) || IsKeyDown(KEY_M);
        if (vrOn && vrFrame.tracked && camMode == 0) {
            // in the headset a real head turn towards a mirror is the observation check (within 15 degrees)
            const Vehicle& me = *s.world.vehicles[static_cast<std::size_t>(own)];
            const auto& mir = me.profile().mirrors;
            bool* chk[3] = {&kb.mirrorCheckLeft, &kb.mirrorCheckRight, &kb.mirrorCheckCentre};
            for (std::size_t m = 0; m < 3 && m < mir.size(); ++m) {
                Vec3 d = (mir[m] - me.profile().driverEye).normalized();
                if (d.dot(vrHeadFwd) > std::cos(deg2rad(15.0))) *chk[m] = true;
            }
        }

        // ---- instructor / station keys
        if (IsKeyPressed(KEY_C) && !checkOpen) camMode = (camMode + 1) % 4;
        if ((IsKeyPressed(KEY_F1) && !IsKeyDown(KEY_LEFT_SHIFT) && !IsKeyDown(KEY_RIGHT_SHIFT)) || (ctrlKey && IsKeyPressed(KEY_H))) help = !help;
        if (IsKeyPressed(KEY_F12)) {   // next language found in data/lang
            auto langs = Lang::available(dataDir);
            if (!langs.empty()) {
                std::size_t k = 0;
                while (k < langs.size() && langs[k].code != L.code()) ++k;
                std::string next = langs[(k + 1) % langs.size()].code;
                L.load(dataDir, next);
                if (!ids_ui::init(L, dataDir)) L.load(dataDir, "en");
                langToastUntil = GetTime() + 3.0;
            }
        }
        if (IsKeyPressed(KEY_F2)) debug = !debug;
        if ((IsKeyPressed(KEY_F3) || (ctrlKey && IsKeyPressed(KEY_P))) && !joined) s.command(s.paused ? "resume" : "pause");   // a joined station leaves that to the instructor
        if ((IsKeyPressed(KEY_F4) || (ctrlKey && IsKeyPressed(KEY_R))) && !joined) { s.command("reset"); kb = DriverInputs{}; if (autoDrive) loadLegs(); loadOthers(); }
        if (IsKeyPressed(KEY_F9)) mirrorsOn = !mirrorsOn;
        // semi-trailer controls: T landing legs, Y air/electrical lines, P trailer parking brake, O fifth-wheel release
        if (const Vehicle& me = *s.world.vehicles[static_cast<std::size_t>(own)]; me.trailer() && !checkOpen) {
            const auto& h = me.hitch();
            std::string tc;
            if (IsKeyPressed(KEY_T)) tc = h.legsTarget > 0.5 ? "trailer legs up" : "trailer legs down";
            if (IsKeyPressed(KEY_Y)) tc = h.linesConnected ? "trailer lines disconnect" : "trailer lines connect";
            if (IsKeyPressed(KEY_P) && !ctrlKey) tc = h.trailerBrake ? "trailer brake off" : "trailer brake on";
            if (IsKeyPressed(KEY_O)) tc = "trailer release";
            if (!tc.empty()) {
                if (joined) client.request(tc, 0.3);
                else s.command(own > 0 ? "@" + std::to_string(own) + " " + tc : tc);
            }
        }
        // recovery drills (docs/RECOVERY.md): Insert attach winch (Shift: through a snatch block),
        // Page Up winch in, Page Down winch out, End stop, Delete unhook; Tab attach/detach the tow
        if (!joined && !checkOpen && s.world.recovery.enabled()) {
            const Recovery& R = s.world.recovery;
            std::string rc;
            bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
            if (IsKeyPressed(KEY_INSERT)) rc = shift ? "winch attach block" : "winch attach";
            if (IsKeyPressed(KEY_PAGE_UP)) rc = R.winchMode() == "in" ? "winch stop" : "winch in";
            if (IsKeyPressed(KEY_PAGE_DOWN)) rc = R.winchMode() == "out" ? "winch stop" : "winch out";
            if (IsKeyPressed(KEY_END)) rc = "winch stop";
            if (IsKeyPressed(KEY_DELETE)) rc = "winch detach";
            if (IsKeyPressed(KEY_TAB)) rc = R.towAttached() ? "tow detach" : "tow attach";
            if (!rc.empty()) {
                Json r = s.command(rc);
                recoveryMsg = r["ok"].boolean() ? rc : "refused: " + r.get("error", "");
                recoveryMsgUntil = GetTime() + 5.0;
            }
        }
        if (IsKeyPressed(KEY_U)) hatchUp = !hatchUp;
        if (IsKeyPressed(KEY_F10)) { autoDrive = !autoDrive; if (autoDrive) loadLegs(); }

        // ---- compose inputs
        if (calib) kb = kbBeforeKeys;
        DriverInputs in = kb;
        bool pedalsLost = false;
        DriverInputs dev;
        if (haveCal && devices.available()) {
            dev = mapInputs(cal, devices.states(), kb, &pedalsLost);
            // A station with no wheel and pedals plugged in drives on the keyboard. Only pedals that
            // worked earlier in this run and then went missing count as a lost device (controlled stop).
            if (!pedalsLost) rigPedalsSeen = true;
            else if (!rigPedalsSeen) pedalsLost = false;
        }
        if (haveCal && devices.available() && rigPedalsSeen) {
            // keyboard toggles remain usable for procedure items on rigs without those buttons
            dev.seatbelt = kb.seatbelt; dev.ignition = kb.ignition; dev.starter = dev.starter || kb.starter;
            dev.hazard = kb.hazard;
            if (!cal.buttons.count("headlights")) dev.headlights = kb.headlights;
            if (!cal.buttons.count("high_beam")) dev.highBeam = kb.highBeam;
            if (!cal.buttons.count("fog_lights")) dev.fogLights = kb.fogLights;
            if (!cal.buttons.count("blackout")) dev.blackout = kb.blackout;
            if (!cal.buttons.count("night_vision")) dev.nightVision = kb.nightVision;
            {   // four-wheel drive: held selector positions come from mapInputs; press-to-step buttons step the keyboard state
                static bool prevUp = false, prevDn = false, prevLk = false;
                bool up = bindingDown(cal, devices.states(), "transfer_down"), dn = bindingDown(cal, devices.states(), "transfer_up");
                bool lk = bindingDown(cal, devices.states(), "diff_lock_toggle");
                int base = kb.transfer >= 0 ? kb.transfer : s.world.vehicles[static_cast<std::size_t>(own)]->transfer().requested;
                if (up && !prevUp) kb.transfer = std::min(2, base + 1);   // "transfer_down": down a range, towards 4L
                if (dn && !prevDn) kb.transfer = std::max(0, base - 1);   // "transfer_up": towards 2H
                if (lk && !prevLk) kb.diffLock = !kb.diffLock;
                prevUp = up; prevDn = dn; prevLk = lk;
                if (!cal.buttons.count("transfer_2h") && !cal.buttons.count("transfer_4h") && !cal.buttons.count("transfer_4l")) dev.transfer = kb.transfer;
                if (!cal.buttons.count("diff_lock")) dev.diffLock = kb.diffLock;
            }
            if (!cal.buttons.count("wipers_normal") && !cal.buttons.count("wipers_fast") && !cal.buttons.count("wipers_intermittent")) dev.wipers = kb.wipers;
            dev.mirrorCheckLeft = kb.mirrorCheckLeft; dev.mirrorCheckRight = kb.mirrorCheckRight; dev.mirrorCheckCentre = kb.mirrorCheckCentre;
            if (dev.handbrake < 0.01) dev.handbrake = kb.handbrake;
            // The keyboard keeps working next to the rig: pedal keys add to the pedals (so Q is a clutch
            // even when the clutch pedal is unmapped or not working), and a gear key selects that gear
            // until the gear lever is moved.
            dev.throttle = std::max(dev.throttle, kb.throttle);
            dev.brake = std::max(dev.brake, kb.brake);
            dev.clutch = std::max(dev.clutch, kb.clutch);
            {
                static int prevKbGear = 0, prevLeverGear = 0; static bool kbGearOwns = false;
                if (kb.gear != prevKbGear) kbGearOwns = true;          // 1-6, R or N pressed on the keyboard
                if (dev.gear != prevLeverGear) kbGearOwns = false;    // the lever moved: it takes over again
                prevKbGear = kb.gear; prevLeverGear = dev.gear;
                if (kbGearOwns) dev.gear = kb.gear;
            }
            in = dev;
            if (!joined) s.setInputFault(own, pedalsLost);
            // Wheel at full lock or pedals pressed in the first seconds, when nobody is driving yet,
            // means the calibration file does not fit this rig (wrong device, axis or direction).
            if (!calib) {
                auto bad = suspiciousRestReadings(dev, cal.wheelRotationDeg);
                restClock += frameDt;
                if (bad.empty()) { restSuspectT = 0; restCleanT += frameDt; if (restCleanT > 2.0) restWarn.clear(); }
                else {
                    restCleanT = 0; restSuspectT += frameDt;
                    if ((restClock < 6.0 && restSuspectT > 1.0) || !restWarn.empty()) restWarn = bad;
                }
            }
        }
        if (calib) {   // calibrating: the vehicle stands still whatever the controls do
            in.throttle = 0; in.brake = 1; in.clutch = 0; in.steeringWheelDeg = kb.steeringWheelDeg;
            in.starter = false; in.handbrake = 1;
        }
        if (autoDrive && !legs.empty() && !joined) in = ownAuto();
        else if (beamng && beamng->inputsFromBeamng()) {
            // the trainee drives in BeamNG; procedure items BeamNG has no input for stay on this station's keys
            DriverInputs b = beamng->driverInputs(own);
            b.blackout = in.blackout; b.nightVision = in.nightVision; b.transfer = in.transfer; b.diffLock = in.diffLock;
            b.seatbelt = in.seatbelt; b.mirrorCheckLeft = in.mirrorCheckLeft; b.mirrorCheckRight = in.mirrorCheckRight; b.mirrorCheckCentre = in.mirrorCheckCentre;
            in = b;
        }

        if (joined) {
            // ---- driver station of a shared session: the host simulates; send inputs, draw its world.
            // With the pedals lost nothing is sent, so the host brings this vehicle to a controlled stop.
            if (!pedalsLost) client.sendInputs(in);
            client.poll(s);
            if (GetTime() >= nextLogRequest) { client.requestLog(); nextLogRequest = GetTime() + 0.5; }
            if (client.generationChanged()) {   // the instructor loaded or restarted the lesson at the host
                client.clearGenerationChanged();
                std::string before = joinedLesson;
                if (joinHostSession()) {
                    if (joinedLesson != before) rebuildScene();
                    kb = DriverInputs{}; recentLog.clear(); joinedLogSeen = 0;
                }
            }
            while (joinedLogSeen < client.log().size()) { recentLog.push_back(client.log()[joinedLogSeen++]); if (recentLog.size() > 7) recentLog.pop_front(); }
            if (joinedLogSeen > client.log().size()) { joinedLogSeen = 0; recentLog.clear(); }
        } else {
        // ---- fixed-step simulation (100 Hz control, 2 kHz physics)
        accumulator += frameDt;
        int steps = 0;
        while (accumulator >= World::kControlDt && steps < 10) {
            s.pollNetwork();
            tickLocal(in);
            accumulator -= World::kControlDt; ++steps;
            if (autoDrive && !legs.empty() && steps < 10) in = ownAuto();
        }
        if (steps == 0) s.pollNetwork();
        if (beamng && !beamng->ok() && !beamngReported) {
            beamngReported = true;
            std::fprintf(stderr, "BeamNG.tech bridge stopped: %s\n", beamng->error().c_str());
            recentLog.push_back("BeamNG.tech bridge stopped: " + beamng->error());
        }
        if (s.generation() != seenGeneration) {   // lesson loaded or restarted from the instructor station
            seenGeneration = s.generation();
            rebuildScene(); kb = DriverInputs{};
            logSeen = 0; recentLog.clear();
            if (autoDrive) loadLegs();
            loadOthers();
        }
        }
        kb.autoSelector = 0;

        const Vehicle& veh = *s.world.vehicles[static_cast<std::size_t>(own)];
        devices.setForceFeedback(cal, veh.telemetry().ffbTorqueNm, !s.paused && haveCal && (!joined || client.connected()));
        if (!joined) {
            while (logSeen < s.log.size()) { recentLog.push_back(s.log[logSeen++]); if (recentLog.size() > 7) recentLog.pop_front(); }
            if (logSeen > s.log.size()) { logSeen = 0; recentLog.clear(); }
        }

        // ---- cameras
        Camera3D cam{};
        cam.fovy = 55; cam.projection = CAMERA_PERSPECTIVE; cam.up = {0, 1, 0};
        Vec3 vp = veh.position();
        const Mat3& F = veh.frame();
        const Json& drvJ = veh.profile().raw["driver"];
        const bool headOutNow = hatchUp && drvJ.has("eye_hatch_up");
        const Vec3 eyeBody = headOutNow ? Vec3{drvJ["eye_hatch_up"][0].num(), drvJ["eye_hatch_up"][1].num(), drvJ["eye_hatch_up"][2].num()} : veh.profile().driverEye;
        // walk-round: an item outside the cab is looked at from outside (camera 5 until the end of this frame)
        const int camModeSaved = camMode;
        Json checkItemJ;
        if (checkOpen && !gCheckHighlight.empty() && !autoDrive) {
            Json st = s.predrive.status(s.world);
            for (auto& it : st["items"].items()) if (it.get("id", "") == gCheckHighlight) checkItemJ = it;
            if (checkItemJ.isObject() && checkItemJ.get("where", "cab") != "cab") camMode = 5;
        }
        ids_view::Head head;   // driver's head for the measured monitor rig
        const bool rigView = camMode == 0 && !rigScreens.empty();
        if (camMode == 0) {
            Vec3 eye = veh.bodyToWorld(eyeBody);
            double y = deg2rad(lookYaw);
            Vec3 dir = F * Vec3{std::cos(y), std::sin(y), headOutNow ? (veh.lastInputs().nightVision ? -0.12 : -0.3) : -0.06};   // head out of the hatch: looking over the hull front (further ahead with goggles)
            cam.position = V(eye); cam.target = V(eye + dir * 10); cam.up = V(F.c2); cam.fovy = 65;
            // night-vision goggles: a round picture of about 40 degrees (the night periscope keeps the vision blocks)
            bool periscope = !headOutNow && drvJ.has("eye_hatch_up") && drvJ.has("vision");
            if (veh.lastInputs().nightVision && !periscope) cam.fovy = ids_render::NightVisionFx::kGoggleFovy;
            // monitors: straight ahead is level; the screens' own geometry (eye height) sets what is seen
            double pitch = deg2rad(rig.lookDownDeg) + (headOutNow ? std::atan(0.3) : 0.0);
            Vec3 level = F * Vec3{std::cos(y), std::sin(y), 0};
            head.eye = eye;
            head.fwd = (level * std::cos(pitch) - F.c2 * std::sin(pitch)).normalized();
            head.up = (F.c2 * std::cos(pitch) + level * std::sin(pitch)).normalized();
            head.right = head.fwd.cross(head.up).normalized();
        } else if (camMode == 1) {
            double L = veh.profile().length + (veh.trailer() ? veh.trailer()->profile().length * 0.8 : 0.0);
            Vec3 back = F * Vec3{-(L * 0.9 + 5), 0, 0}; back.z = 0;
            cam.position = V(vp + back + Vec3{0, 0, veh.profile().height + 2.0});
            cam.target = V(vp + Vec3{0, 0, veh.profile().height * 0.6});
        } else if (camMode == 2) {
            if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) { Vector2 d = GetMouseDelta(); orbitYaw -= d.x * 0.005f; orbitPitch = static_cast<float>(clamp(orbitPitch + d.y * 0.005f, 0.05, 1.4)); }
            orbitDist = static_cast<float>(clamp(orbitDist - GetMouseWheelMove() * 1.5f, 4.0, 80.0));
            Vec3 off{std::cos(orbitYaw) * std::cos(orbitPitch), std::sin(orbitYaw) * std::cos(orbitPitch), std::sin(orbitPitch)};
            cam.position = V(vp + off * orbitDist + Vec3{0, 0, 1}); cam.target = V(vp + Vec3{0, 0, 1});
        } else if (camMode == 5) {
            Vec3 e, t;
            checkCamera(veh, checkItemJ.get("where", ""), checkItemJ, e, t);
            cam.position = V(e); cam.target = V(t); cam.fovy = 50;
        } else {
            cam.position = V(vp + Vec3{0, -0.01, 45}); cam.target = V(vp); cam.fovy = 50;
        }

        // ---- sun shadows around this station's vehicle
        const double now = GetTime();
        gSignalTime = joined ? client.hostTime() : s.world.time();
        wx.update(s, own, cam, frameDt, camMode == 0);
        wx.setupView(fx, s, own, cam, true);
        if (s.env.sunElevationDeg() > -1.0) fx.renderShadows(V(vp), [&]() { drawCasters(fx, art, s, now, vp); });   // no sun shadows at night

        // ---- mirrors (render-to-texture, horizontally flipped when drawn)
        if (mirrorsOn && !checkOpen) {
            const auto& mir = veh.profile().mirrors;
            for (std::size_t m = 0; m < 3 && m < mir.size(); ++m) {
                Camera3D mc = mirrorCamera(veh, mir[m], m == 0 ? -14 : (m == 1 ? 14 : 0));
                BeginTextureMode(mirrorTex[m]);
                ClearBackground({150, 190, 230, 255});
                BeginMode3D(mc);
                drawWorld(fx, art, wx, s, sc, mc, own, m == 2 ? own : -1, false, now);  // the interior mirror looks through the cab
                EndMode3D();
                EndTextureMode();
            }
        }

        art.setHatchOpen(headOutNow ? &veh : nullptr);
        double shownTime = joined ? client.hostTime() : s.world.time();

        // night-vision device: the driver's view goes through the image intensifier
        const bool nvgView = camMode == 0 && veh.lastInputs().nightVision;
        const bool nvgPeriscope = nvgView && !headOutNow && drvJ.has("eye_hatch_up") && drvJ.has("vision");
        float nvgGain = 1.f, nvgOver = 0.f;
        if (nvgView) {
            nvgGain = ids_render::NightVisionFx::gainFor(wx.ambient(), wx.daylight());
            nvgOver = ids_render::NightVisionFx::overloadFor(wx.daylight());
        }

        // ---- VR headset: both eyes from the driver's seat, mirrors and a small panel in the cab
        const bool vrRender = vrFrameBegun && vrFrame.shouldRender;
        if (vrRender) {
            {   // the panel: speed, gear, score and the latest lesson message
                const auto& ps0 = veh.powertrain().state();
                BeginTextureMode(vrPanel);
                ClearBackground({10, 12, 14, 200});
                char pb[160];
                std::snprintf(pb, sizeof pb, "%3.0f km/h", veh.telemetry().speedKph); ids_ui::drawText(pb, 16, 12, 56, RAYWHITE);
                bool aut = veh.profile().gearbox.type == TransmissionType::Automatic;
                if (aut) std::snprintf(pb, sizeof pb, "%c%s", ps0.autoMode, ps0.autoMode == 'D' ? std::to_string(ps0.gear).c_str() : "");
                else std::snprintf(pb, sizeof pb, "%s", ps0.gear < 0 ? "R" : (ps0.gear == 0 ? "N" : std::to_string(ps0.gear).c_str()));
                ids_ui::drawText(pb, 290, 8, 64, GOLD);
                {
                    char a0[32], a1[32];
                    std::snprintf(a0, sizeof a0, "%.0f", s.assessorOf(own).score()); std::snprintf(a1, sizeof a1, "%.0f", shownTime);
                    ids_ui::drawText(L.trf("vr.status", {a0, a1}) + (s.paused ? "   " + L.tr("vr.paused") : ""), 400, 22, 24, LIGHTGRAY);
                }
                if (!recentLog.empty()) ids_ui::drawText(ids_ui::fit(L.translateLog(recentLog.back()), 24, vrPanel.texture.width - 32), 16, 96, 24, LIGHTGRAY);
                EndTextureMode();
            }
            for (int e = 0; e < 2; ++e) {
                const auto& E = vrFrame.eyes[e];
                Camera3D ec = ids_view::eyeCamera(veh, eyeBody, E.pos, E.quat);
                BeginTextureMode(eyeRT[e]);
                ClearBackground({150, 190, 230, 255});
                ids_view::beginOffAxis3D(ec, std::tan(E.angleLeft), std::tan(E.angleRight), std::tan(E.angleDown), std::tan(E.angleUp));
                wx.setNightVisionGain(nvgGain);   // monitors and headset: intensifier brightness, without the goggle mask
                drawWorld(fx, art, wx, s, sc, ec, own, headOutNow ? -1 : own, debug, now);
                wx.setNightVisionGain(1.f);
                if (mirrorsOn) ids_view::drawMirrorsInWorld(veh, mirrorTex, 3, ec.position);
                if (hud) ids_view::drawPanelInWorld(veh, eyeBody, vrPanel.texture);
                EndMode3D();
                EndTextureMode();
                if (unsigned int tex = vr.acquire(e)) {   // copy into the headset's image (raw bytes: already display-encoded)
                    rlFramebufferAttach(vrBlitFbo, tex, RL_ATTACHMENT_COLOR_CHANNEL0, RL_ATTACHMENT_TEXTURE2D, 0);
                    rlBindFramebuffer(RL_READ_FRAMEBUFFER, eyeRT[e].id);
                    rlBindFramebuffer(RL_DRAW_FRAMEBUFFER, vrBlitFbo);
                    rlBlitFramebuffer(0, 0, vr.width(), vr.height(), 0, 0, vr.width(), vr.height(), 0x00004000);   // GL_COLOR_BUFFER_BIT
                    rlBindFramebuffer(RL_READ_FRAMEBUFFER, 0);
                    rlBindFramebuffer(RL_DRAW_FRAMEBUFFER, 0);
                }
                vr.release(e);
            }
            vrHeadFwd = ids_view::headForwardBody(vrFrame.eyes[0].quat);
        }
        if (vrFrameBegun) vr.endFrame(vrRender);

        int W = GetScreenWidth(), H = GetScreenHeight();
        if (nvgView && !vrRender && !rigView) BeginTextureMode(nv.target(W, H));
        else BeginDrawing();
        ClearBackground({150, 190, 230, 255});
        const bool mirrorsInWorld = rig.worldMirrors && (rigView || vrRender);
        // a mirror no monitor can show (often a door mirror below a narrow screen) stays a panel picture
        bool mirrorOverlay[3] = {!mirrorsInWorld, !mirrorsInWorld, !mirrorsInWorld};
        if (mirrorsInWorld && rigView) {
            const auto& mir = veh.profile().mirrors;
            for (std::size_t m = 0; m < 3 && m < mir.size(); ++m) {
                Vec3 d = veh.bodyToWorld(mir[m]) - head.eye;
                Vec3 e{d.dot(head.right), d.dot(head.up), -d.dot(head.fwd)};   // eye frame
                bool seen = false;
                for (const auto& scr : rigScreens) {
                    double w = -e.dot(scr.normal), u = e.dot(scr.right), v = e.dot(scr.up);
                    double k = 0.06 / std::max(0.2, d.length());   // at least half the glass on a screen
                    if (w > 0 && u / w >= scr.l + k && u / w <= scr.r - k && v / w >= scr.b + k && v / w <= scr.t - k) seen = true;
                }
                mirrorOverlay[m] = !seen;
            }
        }
        int hudX0 = 0;
        if (vrRender) {   // desktop: the left eye, cropped to the window, for the instructor
            float ew = static_cast<float>(eyeRT[0].texture.width), eh = static_cast<float>(eyeRT[0].texture.height);
            float sh = std::min(eh, ew * H / std::max(1, W)), sw = sh * W / std::max(1, H);
            DrawTexturePro(eyeRT[0].texture, {(ew - sw) / 2, (eh - sh) / 2, sw, -sh}, {0, 0, static_cast<float>(W), static_cast<float>(H)}, {0, 0}, 0, WHITE);
        } else if (rigView) {   // measured monitors: one off-axis view per screen
            const int RW = GetRenderWidth(), RH = GetRenderHeight();
            for (const auto& scr : rigScreens) {
                int x0 = static_cast<int>(scr.x0 * RW), x1 = static_cast<int>(scr.x1 * RW);
                rlViewport(x0, 0, x1 - x0, RH);
                Camera3D sc3 = ids_view::screenCamera(head, scr);
                ids_view::beginOffAxis3D(sc3, scr.l, scr.r, scr.b, scr.t);
                wx.setNightVisionGain(nvgGain);
                drawWorld(fx, art, wx, s, sc, sc3, own, headOutNow ? -1 : own, debug, now);
                wx.setNightVisionGain(1.f);
                if (mirrorsInWorld && mirrorsOn) ids_view::drawMirrorsInWorld(veh, mirrorTex, 3, sc3.position);
                EndMode3D();
            }
            rlViewport(0, 0, RW, RH);
            if (rigScreens.size() == 3) {
                const auto& hs = rigScreens[static_cast<std::size_t>(std::clamp(rig.hudScreen, 0, 2))];
                hudX0 = static_cast<int>(hs.x0 * W); W = static_cast<int>(hs.x1 * W) - hudX0;
            }
            const auto& mid = rigScreens[rigScreens.size() / 2];
            rlPushMatrix(); rlTranslatef(static_cast<float>(mid.x0 * GetScreenWidth()), 0, 0);
            if (!headOutNow) wx.drawWindscreen(s, own, static_cast<int>((mid.x1 - mid.x0) * GetScreenWidth()), H);
            rlPopMatrix();
        } else {
            BeginMode3D(cam);
            wx.setNightVisionGain(nvgGain);
            drawWorld(fx, art, wx, s, sc, cam, own, camMode == 0 && !headOutNow ? own : -1, debug, now);
            wx.setNightVisionGain(1.f);
            EndMode3D();
            if (camMode == 0 && !headOutNow) wx.drawWindscreen(s, own, W, H);
            if (nvgView) {
                EndTextureMode();
                BeginDrawing();
                ClearBackground(BLACK);
                nv.composite(nvgPeriscope ? ids_render::NightVisionFx::Mode::Periscope : ids_render::NightVisionFx::Mode::Goggles, nvgGain, nvgOver, GetTime(), W, H);
            }
        }
        if (nvgOver > 0.3f) { std::string m = L.tr("nvg.too_bright"); ids_ui::drawText(m, W / 2 - ids_ui::measureText(m, 22) / 2, 40, 22, ORANGE); }

        if (IsKeyPressed(KEY_F11)) hud = !hud;
        rlPushMatrix();
        rlTranslatef(static_cast<float>(hudX0), 0, 0);   // triple screen: the panels go on the chosen screen
        if (hud) {
        if (mirrorsOn && !checkOpen) {
            const auto& mir = veh.profile().mirrors;
            for (std::size_t m = 0; m < 3 && m < mir.size(); ++m) {
                if (!mirrorOverlay[m]) continue;
                Texture2D t = mirrorTex[m].texture;
                float mw = static_cast<float>(t.width), mh = static_cast<float>(t.height);
                float x = m == 0 ? 10.f : (m == 1 ? W - mw * 0.75f - 10.f : W / 2.f - mw * 0.75f / 2);
                float yy = m == 2 ? 8.f : H * 0.32f;
                Rectangle src{0, 0, -mw, -mh};  // flip both (render texture is upside down; mirror flips left-right)
                DrawTexturePro(t, src, {x, yy, mw * 0.75f, mh * 0.75f}, {0, 0}, 0, WHITE);
                DrawRectangleLinesEx({x - 2, yy - 2, mw * 0.75f + 4, mh * 0.75f + 4}, 3, BLACK);
            }
        }

        // ---- this station's status (from the host when joined)
        bool ownFault = s.inputFaultOf(own), ownFinished = s.assessorOf(own).finished(), ownPassed = s.assessorOf(own).passed();
        double ownScore = s.assessorOf(own).score(), ownPass = s.lessonOf(own).passMark;
        bool ownExam = !s.examOf(own).empty();   // driving test: no score or scored events on the trainee display
        if (joined) {
            const auto& st = client.slotStatus();
            if (own < static_cast<int>(st.size())) {
                ownScore = st[static_cast<std::size_t>(own)].score; ownPass = st[static_cast<std::size_t>(own)].passMark;
                ownFinished = st[static_cast<std::size_t>(own)].flags & 1u; ownPassed = st[static_cast<std::size_t>(own)].flags & 2u;
                ownFault = st[static_cast<std::size_t>(own)].flags & 4u;
                ownExam = st[static_cast<std::size_t>(own)].flags & (1u << 25);
            }
        }

        // ---- dashboard
        const auto& ps = veh.powertrain().state();
        const auto& tel = veh.telemetry();
        int dy = H - 120;
        DrawRectangle(0, dy, W, 120, Fade(BLACK, 0.65f));
        char buf[256];
        std::snprintf(buf, sizeof buf, "%3.0f km/h", tel.speedKph); ids_ui::drawText(buf, 30, dy + 20, 48, RAYWHITE);
        std::snprintf(buf, sizeof buf, "%4.0f rpm", ps.engineRpm); ids_ui::drawText(buf, 30, dy + 72, 26, ps.engineRpm > veh.profile().engine.redlineRpm ? RED : LIGHTGRAY);
        bool automatic = veh.profile().gearbox.type == TransmissionType::Automatic;
        if (automatic) std::snprintf(buf, sizeof buf, "%c%s", ps.autoMode, ps.autoMode == 'D' ? std::to_string(ps.gear).c_str() : "");
        else std::snprintf(buf, sizeof buf, "%s", ps.gear < 0 ? "R" : (ps.gear == 0 ? "N" : std::to_string(ps.gear).c_str()));
        ids_ui::drawText(buf, 290, dy + 18, 64, GOLD);
        {   // fuel gauge E..F under the gear (docs/PREDRIVE.md)
            float fr = static_cast<float>(veh.fuelLitres() / std::max(1.0, veh.fuelTankLitres()));
            int gx = 205, gy = dy + 84, gw = 70;
            ids_ui::drawText("E", gx - 12, gy - 3, 14, GRAY); ids_ui::drawText("F", gx + gw + 4, gy - 3, 14, GRAY);
            DrawRectangle(gx, gy, gw, 10, Fade(DARKGRAY, 0.8f));
            DrawRectangle(gx, gy, static_cast<int>(gw * std::clamp(fr, 0.f, 1.f)), 10, fr < 0.12f ? ORANGE : Color{200, 200, 200, 255});
        }
        int lx = 400, lrow = dy + 20;
        auto lamp = [&](const char* key, bool on, Color c) {
            const std::string label = L.tr(key);
            int lw = ids_ui::measureText(label, 16) + 14;
            DrawRectangle(lx, lrow, lw, 26, on ? c : Fade(DARKGRAY, 0.6f)); ids_ui::drawText(label, lx + 7, lrow + 5, 16, on ? BLACK : GRAY); lx += lw + 6;
        };
        lamp("hud.ignition", ps.ignition, YELLOW);
        lamp("hud.engine", ps.running, GREEN);
        lamp("hud.handbrake", in.handbrake > 0.5 || ps.springBrakesApplied, RED);
        lamp("hud.belt", !in.seatbelt, RED);
        lamp("hud.ind_left", in.indicatorLeft || (in.hazard && std::fmod(GetTime(), 1.0) < 0.5), GREEN);
        lamp("hud.ind_right", in.indicatorRight || (in.hazard && std::fmod(GetTime(), 1.0) < 0.5), GREEN);
        lamp("hud.abs", veh.faults().absFailure, ORANGE);
        // oil-pressure and charging lamps light with the ignition on and go out once the engine runs (First Parade stage 5)
        lamp("hud.oil", veh.faults().oilPressureWarning || (ps.ignition && !ps.running), RED);
        lamp("hud.charge", veh.faults().chargingFault || (ps.ignition && !ps.running), RED);
        lamp("hud.temp", veh.faults().overheatWarning, RED);
        lamp("hud.fuel_low", veh.fuelLitres() < 0.12 * veh.fuelTankLitres(), ORANGE);
        if (veh.profile().brakes.airBrakes) lamp("hud.low_air", ps.lowAirWarning, RED);
        const DriverInputs& li = veh.lastInputs();
        lamp("hud.lights", li.headlights, GREEN);
        lamp("hud.main_beam", li.headlights && li.highBeam, SKYBLUE);
        lamp("hud.fog", li.fogLights, GREEN);
        { static const char* wl[4] = {"hud.wipers", "hud.wipers_int", "hud.wipers", "hud.wipers_fast"}; lamp(wl[std::clamp(li.wipers, 0, 3)], li.wipers > 0, GREEN); }
        if (veh.profile().transfer.present) {   // four-wheel drive selector on a strip above the rev counter
            const TransferSpec& T = veh.profile().transfer; const TransferState& x = veh.transfer();
            int sx = lx, sr = lrow; lx = 270; lrow = dy - 32;
            const std::string modeText = L.trf("hud.4wd_mode", {T.modeName(x.mode)});
            int tw = ids_ui::measureText(modeText, 16) + 12;
            DrawRectangle(lx - 6, lrow - 3, tw + (T.rearDiffLock ? ids_ui::measureText(L.tr("hud.diff_lock"), 16) + 26 : 6), 32, Fade(BLACK, 0.55f));
            bool blink = x.pending && std::fmod(GetTime(), 0.8) < 0.4;   // selector moved, not engaged yet
            Color c = x.low ? ORANGE : (x.centreLocked || T.fullTime) ? GREEN : LIGHTGRAY;
            ids_ui::drawText(modeText, lx + 4, lrow + 5, 16, blink ? YELLOW : c);
            lx += tw;
            if (T.rearDiffLock) lamp("hud.diff_lock", x.rearLocked || (x.rearLockRequested && blink), ORANGE);
            lx = sx; lrow = sr;
        }
        if (li.blackout || li.nightVision) {   // light discipline lamps on a strip above the speedometer
            int sx = lx, sr = lrow; lx = 30; lrow = dy - 32;
            DrawRectangle(lx - 6, lrow - 3, 230, 32, Fade(BLACK, 0.55f));
            lamp("hud.blackout", li.blackout, Color{110, 160, 255, 255});
            lamp("hud.nvg", li.nightVision, Color{120, 255, 110, 255});
            lx = sx; lrow = sr;
        }
        if (veh.trailer()) {   // semi-trailer lamps on a strip above the dashboard
            const auto& h = veh.hitch();
            lx = 400; lrow = dy - 32;
            DrawRectangle(lx - 6, lrow - 3, 560, 32, Fade(BLACK, 0.55f));
            lamp("hud.coupled", h.coupled, GREEN);
            lamp(h.legs > 0.98 ? "hud.legs_down" : (h.legs < 0.02 ? "hud.legs_up" : "hud.legs_moving"), h.legs > 0.02, ORANGE);
            lamp("hud.lines", h.linesConnected, GREEN);
            lamp("hud.trl_brake", h.trailerBrake, RED);
            std::snprintf(buf, sizeof buf, "%+4.0f", rad2deg(h.articulation));
            ids_ui::drawText(L.trf("hud.articulation", {buf}), lx + 4, lrow + 5, 16, std::fabs(rad2deg(h.articulation)) > 45 ? ORANGE : LIGHTGRAY);
        }
        {
            char a[5][24];
            std::snprintf(a[0], sizeof a[0], "%+5.0f", tel.steeringWheelDeg); std::snprintf(a[1], sizeof a[1], "%3.0f", in.throttle * 100);
            std::snprintf(a[2], sizeof a[2], "%3.0f", in.brake * 100); std::snprintf(a[3], sizeof a[3], "%3.0f", in.clutch * 100);
            std::snprintf(a[4], sizeof a[4], "%+5.1f", tel.ffbTorqueNm);
            ids_ui::drawText(L.trf("hud.inputs", {a[0], a[1], a[2], a[3], a[4]}) + (ownFault ? "   " + L.tr("hud.input_lost") : ""), 400, dy + 60, 18, ownFault ? RED : LIGHTGRAY);
        }
        if (veh.profile().brakes.airBrakes) { std::snprintf(buf, sizeof buf, "%.1f", ps.airPressureBar); ids_ui::drawText(L.trf("hud.air", {buf}), 400, dy + 88, 18, LIGHTGRAY); }
        std::snprintf(buf, sizeof buf, "%.0f", veh.trailer() ? veh.trailer()->payload() : (joined ? client.payloadKg(own) : veh.payload()));
        ids_ui::drawText(L.trf("hud.payload", {buf, L.tr(std::string("surface.") + surfaceName(veh.wheels()[0].surface)),
                                               s.world.terrain.globalWet() ? L.tr("hud.wet") : "", s.env.summary()}), 600, dy + 88, 18, LIGHTGRAY);

        // ---- lesson panel
        DrawRectangle(W - 560, H * 0.32f + 180, 550, 240, Fade(BLACK, 0.55f));
        int px = W - 550, py = static_cast<int>(H * 0.32f) + 188;
        {
            std::string title = s.lessonOf(own).title;
            if (s.slots() > 1) title = s.slotLabel(own) + ": " + title;
            if (joined && !client.connected()) title = L.trf("panel.no_connection", {joinHost}) + " - " + title;
            ids_ui::drawText(ids_ui::fit(title, 18, 540), px, py, 18, joined && !client.connected() ? RED : RAYWHITE);
        }
        if (ownExam) {
            // Test conditions: the examiner gives the result; the trainee sees neither score nor faults.
            std::snprintf(buf, sizeof buf, "%.1f", shownTime);
            ids_ui::drawText(ids_ui::fit(L.trf("panel.test_status", {buf, L.tr(ownFinished ? "panel.part_complete" : "panel.in_progress")}) +
                                         (s.paused ? "   " + L.tr("panel.paused") : ""), 18, 540), px, py + 26, 18, SKYBLUE);
            ids_ui::drawText(ids_ui::fit(L.tr("panel.test_advice"), 15, 540), px, py + 54, 15, LIGHTGRAY);
        } else {
            {
                char a0[24], a1[24], a2[24];
                std::snprintf(a0, sizeof a0, "%.1f", shownTime); std::snprintf(a1, sizeof a1, "%.0f", ownScore); std::snprintf(a2, sizeof a2, "%.0f", ownPass);
                std::snprintf(buf, sizeof buf, "%s", (L.trf("panel.status", {a0, a1, a2, L.tr(ownFinished ? (ownPassed ? "panel.passed" : "panel.not_passed") : "panel.in_progress")}) +
                                                      (s.paused ? "   " + L.tr("panel.paused") : "")).c_str());
            }
            ids_ui::drawText(ids_ui::fit(buf, 18, 540), px, py + 26, 18, ownFinished ? (ownPassed ? GREEN : RED) : GOLD);
            int ly = py + 54;
            if (!joined && !checkOpen && s.world.recovery.enabled()) {
                // recovery: winch and tow state, and the last refusal from the crew
                Json rs = s.world.recovery.status(s.world);
                std::string rl;
                if (rs["winch"].getBool("attached", false))
                    rl = TextFormat("winch %s on %s: %.1f m out, %.0f / %.0f kg", rs["winch"].get("mode", "").c_str(), rs["winch"].get("anchor", "").c_str(),
                                    rs["winch"].get("cable_out_m", 0.0), rs["winch"].get("tension_kg", 0.0), rs["winch"].get("rated_kg", 0.0));
                else if (rs["casualty"].isObject())
                    rl = TextFormat("tow %s %s: gap %.1f m, %.0f kg", rs["casualty"].get("tow_type", "").c_str(), rs["casualty"].getBool("tow_attached", false) ? "on" : "off",
                                    rs["casualty"].get("gap_m", 0.0), rs["casualty"].get("tow_tension_kg", 0.0));
                else if (rs["winch"].getBool("fitted", false)) rl = "winch stowed (Insert to attach)";
                if (GetTime() < recoveryMsgUntil) rl += "   " + recoveryMsg;
                DrawText(rl.substr(0, 90).c_str(), px, ly, 15, GetTime() < recoveryMsgUntil && recoveryMsg.rfind("refused", 0) == 0 ? ORANGE : SKYBLUE);
                ly += 22;
            }
            if (!joined && s.convoy.enabled()) {
                // convoy: place in the line, gap to the vehicle ahead and the band to keep (docs/CONVOY.md)
                std::string cl = s.convoy.hudLine(s.world, own);
                int k = s.convoy.config().memberOfSlot(own);
                double g = k > 0 ? s.convoy.gapAhead(k) : 0;
                bool out = s.convoy.started() && k > 0 && (g < s.convoy.config().minGap || g > s.convoy.config().maxGap);
                ids_ui::drawText(ids_ui::fit(L.translateLog(cl), 15, 540), px, ly, 15, out ? ORANGE : SKYBLUE);
                ly += 22;
            }
            std::size_t skip = !joined && s.convoy.enabled() && recentLog.size() > 6 ? recentLog.size() - 6 : 0;   // room for the convoy line
            for (auto& l : recentLog) { if (skip) { --skip; continue; } ids_ui::drawText(ids_ui::fit(L.translateLog(l), 15, 540), px, ly, 15, LIGHTGRAY); ly += 22; }
        }
        ids_ui::drawText(ids_ui::fit(veh.profile().name, 14, 540), px, py + 214, 14, GRAY);

        // ---- first parade check (docs/PREDRIVE.md)
        if (!joined && s.predrive.enabled() && s.predrive.required() && !s.predrive.evaluated() && !checkOpen && !ownFinished) {
            std::string m = L.tr("check.required_hint");
            int mw = ids_ui::measureText(m, 20) + 24;
            DrawRectangle(W / 2 - mw / 2, 56, mw, 34, Fade(Color{120, 70, 0, 255}, 0.85f));
            ids_ui::drawText(m, W / 2 - mw / 2 + 12, 63, 20, RAYWHITE);
        }
        if (checkOpen) {
            const auto& items = s.predrive.items();
            Json st = s.predrive.status(s.world);
            const int pw = 720, rowH = 21, x0 = 10, y0 = 10;
            // a long list (big vehicles) scrolls with the selection
            const int maxRows = std::max(8, (H - 330) / rowH);
            const int nItems = static_cast<int>(items.size());
            const int shown = std::min(nItems, maxRows);
            const int first = std::clamp(checkSel - shown / 2, 0, std::max(0, nItems - shown));
            int ph = 74 + shown * rowH + 110;
            DrawRectangle(x0, y0, pw, ph, Fade(BLACK, 0.78f));
            {
                std::string stage;
                if (!items.empty()) {
                    std::string n = s.predrive.letter(items[static_cast<std::size_t>(std::clamp(checkSel, 0, nItems - 1))]);
                    stage = L.trf("check.stage_of", {n, L.tr("check.stage." + n)});
                }
                ids_ui::drawText(L.tr("check.title") + "   " + stage, x0 + 12, y0 + 10, 22, GOLD);
            }
            ids_ui::drawText(ids_ui::fit(L.tr("check.subtitle"), 13, pw - 24), x0 + 12, y0 + 42, 13, LIGHTGRAY);
            int y = y0 + 66;
            const double tnow = s.world.time();
            for (std::size_t i = static_cast<std::size_t>(first); i < items.size() && static_cast<int>(i) < first + shown; ++i) {
                const CheckItemDef& d = items[i];
                const Json& it = st["items"][i];
                bool sel = static_cast<int>(i) == checkSel;
                if (sel) DrawRectangle(x0 + 4, y - 2, pw - 8, rowH, Fade(SKYBLUE, 0.28f));
                std::string name;
                if (d.wheel >= 0 && d.wheel < static_cast<int>(veh.wheels().size())) {
                    const Wheel& w = veh.wheels()[static_cast<std::size_t>(d.wheel)];
                    name = L.trf(w.tyre.dual ? "check.item.tyre_twin" : "check.item.tyre", {std::to_string(w.axle + 1), L.tr(w.side > 0 ? "check.left" : "check.right")});
                } else name = L.has("check.item." + d.id) ? L.tr("check.item." + d.id) : d.label;
                ids_ui::drawText(s.predrive.letter(d), x0 + 12, y, 17, GOLD);
                ids_ui::drawText(ids_ui::fit(name, 17, 330), x0 + 40, y, 17, RAYWHITE);
                double prog = s.predrive.inspectProgress(static_cast<int>(i), tnow);
                std::string mark = it.get("mark", "");
                int sx = x0 + 380;
                if (mark == "ok") ids_ui::drawText(L.tr("check.status.ok"), sx, y, 17, GREEN);
                else if (mark == "defect") ids_ui::drawText(L.tr(it.getBool("rectified", false) ? "check.status.topped" : "check.status.defect"), sx, y, 17, it.getBool("rectified", false) ? SKYBLUE : ORANGE);
                else if (it.getBool("inspected", false)) ids_ui::drawText(L.tr("check.status.looked"), sx, y, 17, LIGHTGRAY);
                else if (prog > 0) {
                    DrawRectangle(sx, y + 4, 150, 10, Fade(DARKGRAY, 0.9f));
                    DrawRectangle(sx, y + 4, static_cast<int>(150 * prog), 10, YELLOW);
                } else ids_ui::drawText(L.tr("check.status.none"), sx, y, 17, GRAY);
                y += rowH;
            }
            y += 6;
            DrawLine(x0 + 8, y, x0 + pw - 8, y, GRAY); y += 8;
            if (!items.empty()) {
                const CheckItemDef& d = items[static_cast<std::size_t>(std::clamp(checkSel, 0, static_cast<int>(items.size()) - 1))];
                const Json& it = st["items"][static_cast<std::size_t>(checkSel)];
                if (it.getBool("inspected", false)) {
                    auto rd = s.predrive.reading(d.id, s.world);
                    ids_ui::drawText(ids_ui::fit(L.trf(rd.first, rd.second), 17, pw - 24), x0 + 12, y, 17, WHITE);
                } else {
                    std::string how = L.tr("check.how." + (d.needs.empty() ? std::string(d.where == "cab" ? "cab" : "outside") : d.needs));
                    ids_ui::drawText(ids_ui::fit(how, 16, pw - 24), x0 + 12, y, 16, LIGHTGRAY);
                }
            }
            y += 28;
            if (GetTime() < checkMsgUntil) ids_ui::drawText(ids_ui::fit(checkMsg, 16, pw - 24), x0 + 12, y, 16, ORANGE);
            y += 26;
            ids_ui::drawText(ids_ui::fit(L.tr("check.keys"), 15, pw - 24), x0 + 12, y, 15, SKYBLUE);
            y += 22;
            ids_ui::drawText(ids_ui::fit(L.tr("check.keys2"), 15, pw - 24), x0 + 12, y, 15, SKYBLUE);
        } else if (GetTime() < checkMsgUntil) {
            int mw = ids_ui::measureText(checkMsg, 18) + 24;
            DrawRectangle(W / 2 - mw / 2, 96, mw, 30, Fade(BLACK, 0.7f));
            ids_ui::drawText(checkMsg, W / 2 - mw / 2 + 12, 102, 18, ORANGE);
        }

        if (help && !checkOpen) {
            int hw = 470;
            for (int k = 1; k <= 20; ++k) hw = std::max(hw, ids_ui::measureText(L.tr("help." + std::to_string(k)), 17) + 20);
            DrawRectangle(10, 10, hw, 630, Fade(BLACK, 0.55f));
            int hy = 20;
            for (int k = 1; k <= 20; ++k) { ids_ui::drawText(L.tr("help." + std::to_string(k)), 20, hy, 17, RAYWHITE); hy += 30; }
        }
        DrawFPS(W - 90, H - 140);
        if (GetTime() < langToastUntil) {   // after F12: which language is now on screen
            std::string m = L.trf("lang.changed", {L.info().nativeName});
            int mw = ids_ui::measureText(m, 28);
            DrawRectangle(W / 2 - mw / 2 - 16, H / 2 - 30, mw + 32, 50, Fade(BLACK, 0.7f));
            ids_ui::drawText(m, W / 2 - mw / 2, H / 2 - 18, 28, RAYWHITE);
        }
        if (lic.shouldWarn()) {   // site policy "warn": the station runs, with the licence problem on screen
            std::string m = lic.state == LicenceState::Grace ? L.trf("licence.grace", {std::to_string(lic.data.graceDays + lic.daysLeft)})
                                                               : L.trf("licence.unlicensed", {lic.stationId});
            int mw = ids_ui::measureText(m, 20);
            DrawRectangle(W / 2 - mw / 2 - 10, 4, mw + 20, 30, Fade(lic.state == LicenceState::Grace ? ORANGE : MAROON, 0.8f));
            ids_ui::drawText(m, W / 2 - mw / 2, 9, 20, RAYWHITE);
        }
        if (L.needsReview()) {   // draft translations stay marked on screen until a native speaker signs them off
            std::string m = L.tr("lang.review_note");
            ids_ui::drawText(m, W - ids_ui::measureText(m, 14) - 10, H - 160, 14, Fade(ORANGE, 0.85f));
        }
        if (!joined && !calib && (ownFinished || s.paused)) {   // the simulation is not running: say why and how to go on
            std::string m = s.paused ? L.tr("hud.paused_banner")
                                     : L.trf("hud.lesson_over", {L.tr(ownPassed ? "panel.passed" : "panel.not_passed")});
            m = ids_ui::fit(m, 22, W - 60);
            int mw = ids_ui::measureText(m, 22) + 28;
            DrawRectangle(W / 2 - mw / 2, H / 2 - 200, mw, 40, Fade(BLACK, 0.8f));
            ids_ui::drawText(m, W / 2 - mw / 2 + 14, H / 2 - 191, 22, s.paused ? SKYBLUE : (ownPassed ? GREEN : ORANGE));
        }
        if (!restWarn.empty() && !calib) {   // the controls read pressed with nobody touching them
            std::string what;
            for (std::size_t k = 0; k < restWarn.size(); ++k) what += (k ? ", " : "") + L.tr("calib.ctl." + restWarn[k]);
            std::string m = ids_ui::fit(L.trf("calib.warn", {what}), 20, W - 60);
            int mw = ids_ui::measureText(m, 20) + 24;
            DrawRectangle(W / 2 - mw / 2, H / 2 - 150, mw, 36, Fade(MAROON, 0.9f));
            ids_ui::drawText(m, W / 2 - mw / 2 + 12, H / 2 - 142, 20, RAYWHITE);
        }
        if (GetTime() < calibMsgUntil && !calib) {
            std::string m = ids_ui::fit(calibMsg, 20, W - 60);
            int mw = ids_ui::measureText(m, 20) + 24;
            DrawRectangle(W / 2 - mw / 2, H / 2 - 150, mw, 36, Fade(DARKGREEN, 0.9f));
            ids_ui::drawText(m, W / 2 - mw / 2 + 12, H / 2 - 142, 20, RAYWHITE);
        }
        if (calib) {   // guided calibration panel
            const int pw = std::min(W - 40, 900), ph = 470, x0 = (W - pw) / 2, y0 = std::max(10, (H - ph) / 2 - 40);
            DrawRectangle(x0, y0, pw, ph, Fade(BLACK, 0.95f));
            int y = y0 + 14;
            auto wrapText = [&](const std::string& text, int size, Color c) {   // word-wrapped lines
                std::string line, word;
                auto flush = [&]() { if (!line.empty()) { ids_ui::drawText(line, x0 + 16, y, size, c); y += size + 8; line.clear(); } };
                for (std::size_t k = 0; k <= text.size(); ++k) {
                    if (k == text.size() || text[k] == ' ') {
                        std::string trial = line.empty() ? word : line + " " + word;
                        if (!line.empty() && ids_ui::measureText(trial, size) > pw - 32) { flush(); line = word; }
                        else line = trial;
                        word.clear();
                    } else word += text[k];
                }
                flush();
            };
            DrawRectangleLines(x0, y0, pw, ph, SKYBLUE);
            ids_ui::drawText(L.tr("calib.title"), x0 + 16, y, 26, RAYWHITE);
            if (!calib->done()) {
                std::string n = L.trf("calib.step", {std::to_string(calib->stepNumber()), std::to_string(CalibrationWizard::stepCount())});
                ids_ui::drawText(n, x0 + pw - 16 - ids_ui::measureText(n, 18), y + 6, 18, LIGHTGRAY);
            }
            y += 46;
            if (calib->noDevices()) {
                wrapText(L.tr("calib.no_devices"), 20, ORANGE);
            } else if (calib->done()) {
                wrapText(L.tr("calib.done"), 20, GREEN);
                y += 8;
                for (auto& line : calib->summary()) {
                    if (y > y0 + ph - 60) break;
                    ids_ui::drawText(ids_ui::fit(line, 16, pw - 32), x0 + 16, y, 16, RAYWHITE);
                    y += 22;
                }
            } else {
                wrapText(L.tr("calib." + calib->stepKey()), 24, YELLOW);
                y += 12;
                float prog = static_cast<float>(calib->holdProgress());
                DrawRectangle(x0 + 16, y, pw - 32, 16, Fade(DARKGRAY, 0.9f));
                DrawRectangle(x0 + 16, y, static_cast<int>((pw - 32) * prog), 16, calib->waitingForRelease() ? GREEN : SKYBLUE);
                y += 28;
                if (calib->waitingForRelease()) ids_ui::drawText(L.tr("calib.let_go"), x0 + 16, y, 20, GREEN);
                else if (!calib->live().empty()) ids_ui::drawText(ids_ui::fit(L.trf("calib.seeing", {calib->live()}), 18, pw - 32), x0 + 16, y, 18, LIGHTGRAY);
                else if (calib->step() != CalibrationWizard::Step::Release) ids_ui::drawText(L.tr("calib.none_moving"), x0 + 16, y, 18, GRAY);
                y += 34;
                auto lines = calib->summary();
                std::size_t first = lines.size() > 8 ? lines.size() - 8 : 0;
                for (std::size_t k = first; k < lines.size(); ++k) {
                    ids_ui::drawText(ids_ui::fit(lines[k], 15, pw - 32), x0 + 16, y, 15, Fade(RAYWHITE, 0.8f));
                    y += 20;
                }
            }
            ids_ui::drawText(ids_ui::fit(L.tr(calib->done() ? "calib.keys_done" : "calib.keys"), 16, pw - 32), x0 + 16, y0 + ph - 30, 16, SKYBLUE);
        }
        }
        rlPopMatrix();
        EndDrawing();
        camMode = camModeSaved;

        if (screenshotAt >= 0 && (calib ? GetTime() : shownTime) >= screenshotAt) { TakeScreenshot(screenshotPath.c_str()); break; }
        if (benchFrames > 0) {
            double t = GetTime();
            if (benchLast > 0) benchTimes.push_back((t - benchLast) * 1000.0);
            benchLast = t;
            if (static_cast<int>(benchTimes.size()) >= benchFrames) {
                std::sort(benchTimes.begin(), benchTimes.end());
                double sum = 0; for (double x : benchTimes) sum += x;
                std::printf("bench: %zu frames, mean %.1f ms (%.0f fps), median %.1f ms, 95%% %.1f ms\n", benchTimes.size(), sum / benchTimes.size(),
                            1000.0 * benchTimes.size() / sum, benchTimes[benchTimes.size() / 2], benchTimes[benchTimes.size() * 95 / 100]);
                break;
            }
        }
    }

    if (joined) {   // the host keeps the recording and report of a shared session
        client.request("leave", 0.3);
        for (auto& t : mirrorTex) UnloadRenderTexture(t);
        if (vrOn) { vr.shutdown(); for (auto& e : eyeRT) UnloadRenderTexture(e); UnloadRenderTexture(vrPanel); rlUnloadFramebuffer(vrBlitFbo); }
        art.clear();
        nv.shutdown();
        fx.shutdown();
        for (auto& tile : sc.terrain) UnloadMesh(tile.mesh);
        if (sc.hasRoads) UnloadModel(sc.roads);
        ids_ui::shutdown();
        CloseWindow();
        devices.shutdown();
        return 0;
    }
    // Save the session record (replay + report) for after-action review.
    std::filesystem::create_directories("sessions");
    char stamp[64]; std::time_t now = std::time(nullptr); std::strftime(stamp, sizeof stamp, "%Y%m%d_%H%M%S", std::localtime(&now));
    std::string base = std::string("sessions/") + stamp + "_" + (s.shared ? s.sharedId : s.lesson.id);
    s.recording().saveFile(base + "_replay.json", -1);
    if (s.slots() > 1) {   // shared lesson run on one PC: one report per slot
        for (int i = 0; i < s.slots(); ++i) s.assessorOf(i).report().saveFile(base + "_slot" + std::to_string(i) + "_report.json");
    } else s.assessor.report().saveFile(base + "_report.json");
    std::printf("session saved: %s_replay.json / _report.json\n", base.c_str());

    for (auto& t : mirrorTex) UnloadRenderTexture(t);
    if (vrOn) { vr.shutdown(); for (auto& e : eyeRT) UnloadRenderTexture(e); UnloadRenderTexture(vrPanel); rlUnloadFramebuffer(vrBlitFbo); }
    art.clear();
    nv.shutdown();
    fx.shutdown();
    for (auto& tile : sc.terrain) UnloadMesh(tile.mesh);
    if (sc.hasRoads) UnloadModel(sc.roads);
    ids_ui::shutdown();
    CloseWindow();
    devices.shutdown();
    return 0;
}
