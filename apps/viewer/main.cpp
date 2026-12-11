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
#include "render_fx.h"
#include "roads_render.h"
#include "vehicle_model.h"
#include "weather_fx.h"
#include "nightvision_fx.h"
#include "ids/autodriver.h"
#include "ids/beamng.h"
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
        default: c = GRAY;
    }
    if (wet) { c.r = static_cast<unsigned char>(c.r * 0.6); c.g = static_cast<unsigned char>(c.g * 0.6); c.b = static_cast<unsigned char>(std::min(255.0, c.b * 0.75 + 20)); }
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

struct Scene {
    std::vector<TerrainTile> terrain;
    Model roads{};
    bool built = false, hasRoads = false;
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
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "--lesson") lessonPath = next();
        else if (a == "--data") dataDir = next();
        else if (a == "--devices") devicesPath = next();
        else if (a == "--telemetry") telemetry = next();
        else if (a == "--instructor-port") instructorPort = std::atoi(next().c_str());
        else if (a == "--fullscreen") fullscreen = true;
        else if (a == "--size") { width = std::atoi(next().c_str()); height = std::atoi(next().c_str()); }
        else if (a == "--list-devices") listDevices = true;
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
        else if (a == "--quality") { std::string q = next(); quality = q == "low" ? 0 : (q == "medium" ? 1 : 2); }
        else if (a == "--orbit") { startOrbit[0] = static_cast<float>(std::atof(next().c_str())); startOrbit[1] = static_cast<float>(std::atof(next().c_str())); startOrbit[2] = static_cast<float>(std::atof(next().c_str())); }
        else { std::printf("usage: ids_viewer [--lesson FILE] [--data DIR] [--devices CAL.json] [--telemetry HOST:PORT]\n"
                           "                  [--instructor-port N] [--fullscreen] [--size W H] [--list-devices] [--auto]\n"
                           "                  [--others-parked] [--quality low|medium|high] [--orbit YAW PITCH DIST] [--no-hud]\n"
                           "                  [--bench FRAMES] [--beamng BRIDGE.json] [--motion PLATFORM.json]\n"
                           "                  [--weather \"night rain\" | \"time 21:30 fog 120\"]\n"
                           "       ids_viewer --join HOST_IP --slot N [--instructor-port BASE] [--data DIR] [--devices CAL.json] ...\n"
                           "  --join: drive slot N (0 = Station 1) of a shared session hosted by ids_headless --serve on\n"
                           "          HOST_IP; this station talks to UDP port BASE+N (default 9100+N).\n"
                           "  --others-parked: with a shared lesson run locally, park the other trainee vehicles\n"
                           "          instead of giving them reference drivers.\n"
                           "  --beamng: use a running, separately licensed BeamNG.tech for the vehicle physics\n"
                           "          (docs/BEAMNG.md; example settings in data/beamng/bridge.json).\n"
                           "  --motion: drive a motion platform (washout cueing + UDP output, docs/MOTION.md;\n"
                           "          example data/motion/generic_6dof.json). Repeatable.\n"); return 0; }
    }

    DeviceManager devices;
    devices.init();
    if (listDevices) {
        devices.poll();
        std::printf("%s", devices.describe().c_str());
        std::printf("\nLive raw values (Ctrl+C to stop):\n");
        for (int k = 0; k < 100000; ++k) {
            devices.poll();
            for (auto& d : devices.states()) {
                std::printf("%s:", d.name.substr(0, 20).c_str());
                for (std::size_t a = 0; a < d.axes.size(); ++a) std::printf(" a%zu=%6.0f", a, d.axes[a]);
                std::printf("  buttons:");
                for (std::size_t b = 0; b < d.buttons.size(); ++b) if (d.buttons[b]) std::printf(" %zu", b);
                std::printf("   ");
            }
            std::printf("\r"); std::fflush(stdout);
            WaitTime(0.05);
        }
        return 0;
    }
    CalibrationProfile cal;
    bool haveCal = false;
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

    SetConfigFlags(FLAG_MSAA_4X_HINT | FLAG_WINDOW_RESIZABLE | (benchFrames > 0 ? 0 : FLAG_VSYNC_HINT));
    InitWindow(width, height, "IDS - Indigenous Driving Simulator");
    if (fullscreen) ToggleFullscreen();
    SetTargetFPS(benchFrames > 0 ? 0 : 60);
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
        if ((sharedLocal || (!joined && !s.world.terrain.controls().empty())) && !driver.plan().reverse) { bool u = false; double cap = s.advisorySpeed(own, driver.plan().path, driver.targetIndex(), &u); driver.setSpeedCap(cap, u); }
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
    double accumulator = 0;
    double lookYaw = 0;
    std::deque<std::string> recentLog;
    std::size_t logSeen = 0;
    std::uint64_t seenGeneration = s.generation();

    while (!WindowShouldClose()) {
        double frameDt = std::min(0.1, static_cast<double>(GetFrameTime()));
        devices.poll();

        // ---- keyboard input (also used alongside devices for buttons)
        double steerRate = 360.0 * frameDt;
        double lock = s.world.vehicles[static_cast<std::size_t>(own)]->profile().steering.lockToLockDeg / 2;
        if (IsKeyDown(KEY_LEFT) || IsKeyDown(KEY_A)) kb.steeringWheelDeg = std::min(lock, kb.steeringWheelDeg + steerRate);
        else if (IsKeyDown(KEY_RIGHT) || IsKeyDown(KEY_D)) kb.steeringWheelDeg = std::max(-lock, kb.steeringWheelDeg - steerRate);
        else kb.steeringWheelDeg *= std::pow(0.15, frameDt);  // self-centre
        auto ramp = [&](double& v, bool on, double up, double down) { v = clamp(v + (on ? up : -down) * frameDt, 0.0, 1.0); };
        ramp(kb.throttle, IsKeyDown(KEY_UP) || IsKeyDown(KEY_W), 1.5, 3.0);
        ramp(kb.brake, IsKeyDown(KEY_DOWN) || IsKeyDown(KEY_S), 2.0, 4.0);
        ramp(kb.clutch, IsKeyDown(KEY_Q) || IsKeyDown(KEY_LEFT_SHIFT), 4.0, 1.2);
        if (IsKeyPressed(KEY_SPACE)) kb.handbrake = kb.handbrake > 0.5 ? 0 : 1;
        for (int g = 1; g <= 6; ++g) if (IsKeyPressed(KEY_ONE + g - 1)) kb.gear = g;
        if (IsKeyPressed(KEY_R)) kb.gear = -1;
        if (IsKeyPressed(KEY_N) || IsKeyPressed(KEY_ZERO)) kb.gear = 0;
        kb.shiftUp = IsKeyDown(KEY_E); kb.shiftDown = IsKeyDown(KEY_Z);
        kb.autoSelector = IsKeyPressed(KEY_F5) ? 'P' : IsKeyPressed(KEY_F6) ? 'R' : IsKeyPressed(KEY_F7) ? 'N' : IsKeyPressed(KEY_F8) ? 'D' : kb.autoSelector;
        if (IsKeyPressed(KEY_I)) kb.ignition = !kb.ignition;
        kb.starter = IsKeyDown(KEY_ENTER);
        if (IsKeyPressed(KEY_B)) kb.seatbelt = !kb.seatbelt;
        if (IsKeyPressed(KEY_COMMA)) { kb.indicatorLeft = !kb.indicatorLeft; kb.indicatorRight = false; }
        if (IsKeyPressed(KEY_PERIOD)) { kb.indicatorRight = !kb.indicatorRight; kb.indicatorLeft = false; }
        if (IsKeyPressed(KEY_H)) kb.hazard = !kb.hazard;
        kb.horn = IsKeyDown(KEY_G);
        // lights and wipers: V headlights, X main beam, F fog lamps, ; wipers (off, intermittent, normal, fast)
        if (IsKeyPressed(KEY_V)) { kb.headlights = !kb.headlights; if (!kb.headlights) kb.highBeam = false; }
        if (IsKeyPressed(KEY_X)) kb.highBeam = !kb.highBeam;
        if (IsKeyPressed(KEY_F)) kb.fogLights = !kb.fogLights;
        if (IsKeyPressed(KEY_SEMICOLON)) kb.wipers = (kb.wipers + 1) % 4;
        // military light discipline: ' blackout lights (headlamps stay dark), / night-vision goggles or periscope
        if (IsKeyPressed(KEY_APOSTROPHE)) kb.blackout = !kb.blackout;
        if (IsKeyPressed(KEY_SLASH)) kb.nightVision = !kb.nightVision;
        if (IsKeyPressed(KEY_BACKSLASH)) nv.setWhitePhosphor(!nv.whitePhosphor());
        // Looking at a mirror (head turn) counts as an observation check.
        lookYaw = IsKeyDown(KEY_J) ? 60 : IsKeyDown(KEY_L) ? -60 : (IsKeyDown(KEY_K) ? 180 : 0);
        kb.mirrorCheckLeft = IsKeyDown(KEY_J); kb.mirrorCheckRight = IsKeyDown(KEY_L); kb.mirrorCheckCentre = IsKeyDown(KEY_K) || IsKeyDown(KEY_M);

        // ---- instructor / station keys
        if (IsKeyPressed(KEY_C)) camMode = (camMode + 1) % 4;
        if (IsKeyPressed(KEY_F1)) help = !help;
        if (IsKeyPressed(KEY_F2)) debug = !debug;
        if (IsKeyPressed(KEY_F3) && !joined) s.command(s.paused ? "resume" : "pause");   // a joined station leaves that to the instructor
        if (IsKeyPressed(KEY_F4) && !joined) { s.command("reset"); kb = DriverInputs{}; if (autoDrive) loadLegs(); loadOthers(); }
        if (IsKeyPressed(KEY_F9)) mirrorsOn = !mirrorsOn;
        // semi-trailer controls: T landing legs, Y air/electrical lines, P trailer parking brake, O fifth-wheel release
        if (const Vehicle& me = *s.world.vehicles[static_cast<std::size_t>(own)]; me.trailer()) {
            const auto& h = me.hitch();
            std::string tc;
            if (IsKeyPressed(KEY_T)) tc = h.legsTarget > 0.5 ? "trailer legs up" : "trailer legs down";
            if (IsKeyPressed(KEY_Y)) tc = h.linesConnected ? "trailer lines disconnect" : "trailer lines connect";
            if (IsKeyPressed(KEY_P)) tc = h.trailerBrake ? "trailer brake off" : "trailer brake on";
            if (IsKeyPressed(KEY_O)) tc = "trailer release";
            if (!tc.empty()) {
                if (joined) client.request(tc, 0.3);
                else s.command(own > 0 ? "@" + std::to_string(own) + " " + tc : tc);
            }
        }
        if (IsKeyPressed(KEY_U)) hatchUp = !hatchUp;
        if (IsKeyPressed(KEY_F10)) { autoDrive = !autoDrive; if (autoDrive) loadLegs(); }

        // ---- compose inputs
        DriverInputs in = kb;
        bool pedalsLost = false;
        if (haveCal && devices.available()) {
            DriverInputs dev = mapInputs(cal, devices.states(), kb, &pedalsLost);
            // keyboard toggles remain usable for procedure items on rigs without those buttons
            dev.seatbelt = kb.seatbelt; dev.ignition = kb.ignition; dev.starter = dev.starter || kb.starter;
            dev.hazard = kb.hazard;
            if (!cal.buttons.count("headlights")) dev.headlights = kb.headlights;
            if (!cal.buttons.count("high_beam")) dev.highBeam = kb.highBeam;
            if (!cal.buttons.count("fog_lights")) dev.fogLights = kb.fogLights;
            if (!cal.buttons.count("blackout")) dev.blackout = kb.blackout;
            if (!cal.buttons.count("night_vision")) dev.nightVision = kb.nightVision;
            if (!cal.buttons.count("wipers_normal") && !cal.buttons.count("wipers_fast") && !cal.buttons.count("wipers_intermittent")) dev.wipers = kb.wipers;
            dev.mirrorCheckLeft = kb.mirrorCheckLeft; dev.mirrorCheckRight = kb.mirrorCheckRight; dev.mirrorCheckCentre = kb.mirrorCheckCentre;
            if (dev.handbrake < 0.01) dev.handbrake = kb.handbrake;
            in = dev;
            if (!joined) s.setInputFault(own, pedalsLost);
        }
        if (autoDrive && !legs.empty() && !joined) in = ownAuto();
        else if (beamng && beamng->inputsFromBeamng()) {
            // the trainee drives in BeamNG; procedure items BeamNG has no input for stay on this station's keys
            DriverInputs b = beamng->driverInputs(own);
            b.blackout = in.blackout; b.nightVision = in.nightVision;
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
        if (camMode == 0) {
            const Json& dj = veh.profile().raw["driver"];
            bool headOut = hatchUp && dj.has("eye_hatch_up");
            Vec3 eyeB = headOut ? Vec3{dj["eye_hatch_up"][0].num(), dj["eye_hatch_up"][1].num(), dj["eye_hatch_up"][2].num()} : veh.profile().driverEye;
            Vec3 eye = veh.bodyToWorld(eyeB);
            double y = deg2rad(lookYaw);
            Vec3 dir = F * Vec3{std::cos(y), std::sin(y), headOut ? (veh.lastInputs().nightVision ? -0.12 : -0.3) : -0.06};   // head out of the hatch: looking over the hull front (further ahead with goggles)
            cam.position = V(eye); cam.target = V(eye + dir * 10); cam.up = V(F.c2); cam.fovy = 65;
            // night-vision goggles: a round picture of about 40 degrees (the night periscope keeps the vision blocks)
            bool periscope = !headOut && dj.has("eye_hatch_up") && dj.has("vision");
            if (veh.lastInputs().nightVision && !periscope) cam.fovy = ids_render::NightVisionFx::kGoggleFovy;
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
        if (mirrorsOn) {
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

        int W = GetScreenWidth(), H = GetScreenHeight();
        bool headOutNow = hatchUp && veh.profile().raw["driver"].has("eye_hatch_up");
        // night-vision device: the driver's view goes through the image intensifier
        const bool nvgView = camMode == 0 && veh.lastInputs().nightVision;
        const bool nvgPeriscope = nvgView && !headOutNow && veh.profile().raw["driver"].has("eye_hatch_up") && veh.profile().raw["driver"].has("vision");
        float nvgGain = 1.f, nvgOver = 0.f;
        if (nvgView) {
            nvgGain = ids_render::NightVisionFx::gainFor(wx.ambient(), wx.daylight());
            nvgOver = ids_render::NightVisionFx::overloadFor(wx.daylight());
            BeginTextureMode(nv.target(W, H));
        } else BeginDrawing();
        ClearBackground({150, 190, 230, 255});
        BeginMode3D(cam);
        art.setHatchOpen(headOutNow ? &veh : nullptr);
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
            if (nvgOver > 0.3f) DrawText("NIGHT VISION: TOO BRIGHT - take the device off in daylight", W / 2 - 300, 40, 22, ORANGE);
        }

        if (IsKeyPressed(KEY_F11)) hud = !hud;
        double shownTime = joined ? client.hostTime() : s.world.time();
        if (hud) {
        if (mirrorsOn) {
            const auto& mir = veh.profile().mirrors;
            for (std::size_t m = 0; m < 3 && m < mir.size(); ++m) {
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
        std::snprintf(buf, sizeof buf, "%3.0f km/h", tel.speedKph); DrawText(buf, 30, dy + 20, 48, RAYWHITE);
        std::snprintf(buf, sizeof buf, "%4.0f rpm", ps.engineRpm); DrawText(buf, 30, dy + 72, 26, ps.engineRpm > veh.profile().engine.redlineRpm ? RED : LIGHTGRAY);
        bool automatic = veh.profile().gearbox.type == TransmissionType::Automatic;
        if (automatic) std::snprintf(buf, sizeof buf, "%c%s", ps.autoMode, ps.autoMode == 'D' ? std::to_string(ps.gear).c_str() : "");
        else std::snprintf(buf, sizeof buf, "%s", ps.gear < 0 ? "R" : (ps.gear == 0 ? "N" : std::to_string(ps.gear).c_str()));
        DrawText(buf, 290, dy + 18, 64, GOLD);
        int lx = 400, lrow = dy + 20;
        auto lamp = [&](const char* label, bool on, Color c) { int lw = MeasureText(label, 16) + 14; DrawRectangle(lx, lrow, lw, 26, on ? c : Fade(DARKGRAY, 0.6f)); DrawText(label, lx + 7, lrow + 5, 16, on ? BLACK : GRAY); lx += lw + 6; };
        lamp("IGNITION", ps.ignition, YELLOW);
        lamp("ENGINE", ps.running, GREEN);
        lamp("HANDBRAKE", in.handbrake > 0.5 || ps.springBrakesApplied, RED);
        lamp("BELT", !in.seatbelt, RED);
        lamp("< IND", in.indicatorLeft || (in.hazard && std::fmod(GetTime(), 1.0) < 0.5), GREEN);
        lamp("IND >", in.indicatorRight || (in.hazard && std::fmod(GetTime(), 1.0) < 0.5), GREEN);
        lamp("ABS", veh.faults().absFailure, ORANGE);
        lamp("OIL", veh.faults().oilPressureWarning, RED);
        lamp("TEMP", veh.faults().overheatWarning, RED);
        if (veh.profile().brakes.airBrakes) lamp("LOW AIR", ps.lowAirWarning, RED);
        const DriverInputs& li = veh.lastInputs();
        lamp("LIGHTS", li.headlights, GREEN);
        lamp("MAIN BEAM", li.headlights && li.highBeam, SKYBLUE);
        lamp("FOG", li.fogLights, GREEN);
        { static const char* wl[4] = {"WIPERS", "WIPERS INT", "WIPERS", "WIPERS FAST"}; lamp(wl[std::clamp(li.wipers, 0, 3)], li.wipers > 0, GREEN); }
        if (li.blackout || li.nightVision) {   // light discipline lamps on a strip above the speedometer
            int sx = lx, sr = lrow; lx = 30; lrow = dy - 32;
            DrawRectangle(lx - 6, lrow - 3, 230, 32, Fade(BLACK, 0.55f));
            lamp("BLACKOUT", li.blackout, Color{110, 160, 255, 255});
            lamp("NVG", li.nightVision, Color{120, 255, 110, 255});
            lx = sx; lrow = sr;
        }
        if (veh.trailer()) {   // semi-trailer lamps on a strip above the dashboard
            const auto& h = veh.hitch();
            lx = 400; lrow = dy - 32;
            DrawRectangle(lx - 6, lrow - 3, 560, 32, Fade(BLACK, 0.55f));
            lamp("COUPLED", h.coupled, GREEN);
            lamp(h.legs > 0.98 ? "LEGS DOWN" : (h.legs < 0.02 ? "LEGS UP" : "LEGS ..."), h.legs > 0.02, ORANGE);
            lamp("LINES", h.linesConnected, GREEN);
            lamp("TRL BRAKE", h.trailerBrake, RED);
            std::snprintf(buf, sizeof buf, "articulation %+4.0f deg", rad2deg(h.articulation));
            DrawText(buf, lx + 4, lrow + 5, 16, std::fabs(rad2deg(h.articulation)) > 45 ? ORANGE : LIGHTGRAY);
        }
        std::snprintf(buf, sizeof buf, "steer %+5.0f deg  thr %3.0f%%  brk %3.0f%%  clutch %3.0f%%  FFB %+5.1f Nm%s%s",
                      tel.steeringWheelDeg, in.throttle * 100, in.brake * 100, in.clutch * 100, tel.ffbTorqueNm,
                      veh.profile().brakes.airBrakes ? "" : "", ownFault ? "   INPUT DEVICE LOST - CONTROLLED STOP" : "");
        DrawText(buf, 400, dy + 60, 18, ownFault ? RED : LIGHTGRAY);
        if (veh.profile().brakes.airBrakes) { std::snprintf(buf, sizeof buf, "air %.1f bar", ps.airPressureBar); DrawText(buf, 400, dy + 88, 18, LIGHTGRAY); }
        std::snprintf(buf, sizeof buf, "payload %.0f kg   surface %s%s   %s", veh.trailer() ? veh.trailer()->payload() : (joined ? client.payloadKg(own) : veh.payload()), surfaceName(veh.wheels()[0].surface), s.world.terrain.globalWet() ? " (wet)" : "", s.env.summary().c_str());
        DrawText(buf, 600, dy + 88, 18, LIGHTGRAY);

        // ---- lesson panel
        DrawRectangle(W - 560, H * 0.32f + 180, 550, 240, Fade(BLACK, 0.55f));
        int px = W - 550, py = static_cast<int>(H * 0.32f) + 188;
        {
            std::string title = s.lessonOf(own).title;
            if (s.slots() > 1) title = s.slotLabel(own) + ": " + title;
            if (joined && !client.connected()) title = "NO CONNECTION TO HOST " + joinHost + " - " + title;
            DrawText(title.substr(0, 60).c_str(), px, py, 18, joined && !client.connected() ? RED : RAYWHITE);
        }
        if (ownExam) {
            // Test conditions: the examiner gives the result; the trainee sees neither score nor faults.
            std::snprintf(buf, sizeof buf, "DRIVING TEST   time %.1f s   %s%s", shownTime,
                          ownFinished ? "part complete - wait for the examiner" : "in progress", s.paused ? "   [PAUSED]" : "");
            DrawText(buf, px, py + 26, 18, SKYBLUE);
            DrawText("Drive as you would on the road. Your examiner will give you the result.", px, py + 54, 15, LIGHTGRAY);
        } else {
            std::snprintf(buf, sizeof buf, "time %.1f s   score %.0f / pass %.0f   %s%s", shownTime, ownScore, ownPass,
                          ownFinished ? (ownPassed ? "PASSED" : "NOT PASSED") : "in progress", s.paused ? "   [PAUSED]" : "");
            DrawText(buf, px, py + 26, 18, ownFinished ? (ownPassed ? GREEN : RED) : GOLD);
            int ly = py + 54;
            if (!joined && s.convoy.enabled()) {
                // convoy: place in the line, gap to the vehicle ahead and the band to keep (docs/CONVOY.md)
                std::string cl = s.convoy.hudLine(s.world, own);
                int k = s.convoy.config().memberOfSlot(own);
                double g = k > 0 ? s.convoy.gapAhead(k) : 0;
                bool out = s.convoy.started() && k > 0 && (g < s.convoy.config().minGap || g > s.convoy.config().maxGap);
                DrawText(cl.substr(0, 70).c_str(), px, ly, 15, out ? ORANGE : SKYBLUE);
                ly += 22;
            }
            std::size_t skip = !joined && s.convoy.enabled() && recentLog.size() > 6 ? recentLog.size() - 6 : 0;   // room for the convoy line
            for (auto& l : recentLog) { if (skip) { --skip; continue; } DrawText(l.substr(0, 64).c_str(), px, ly, 15, LIGHTGRAY); ly += 22; }
        }
        DrawText(veh.profile().name.substr(0, 60).c_str(), px, py + 214, 14, GRAY);

        if (help) {
            DrawRectangle(10, 10, 470, 360, Fade(BLACK, 0.55f));
            const char* lines[] = {
                "Arrows/WASD steer, throttle, brake   Q/Shift clutch",
                "1-6 gears, R reverse, N neutral, E/Z seq up/down",
                "F5-F8 automatic P R N D   Space handbrake",
                "I ignition   Enter starter   B seatbelt",
                ", . indicators   H hazards   G horn",
                "V headlights  X main beam  F fog lamps  ; wipers",
                "J/K/L look at left/centre/right mirror",
                "C camera  F2 beams  F3 pause  F4 reset",
                "F9 mirrors  F10 auto-driver  F11 hide panels  F1 hide help",
                "Trailer: T legs  Y air lines  P trailer brake  O release",
                "U driver's hatch up/down (armoured vehicles)",
                "' blackout lights  / night vision  \\ green/white phosphor",
                "Instructor UDP port: see README (pause, fault, ...)",
            };
            int hy = 20;
            for (auto* l : lines) { DrawText(l, 20, hy, 17, RAYWHITE); hy += 30; }
        }
        DrawFPS(W - 90, H - 140);
        }
        EndDrawing();

        if (screenshotAt >= 0 && shownTime >= screenshotAt) { TakeScreenshot(screenshotPath.c_str()); break; }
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
        art.clear();
        nv.shutdown();
        fx.shutdown();
        for (auto& tile : sc.terrain) UnloadMesh(tile.mesh);
        if (sc.hasRoads) UnloadModel(sc.roads);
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
    art.clear();
    nv.shutdown();
    fx.shutdown();
    for (auto& tile : sc.terrain) UnloadMesh(tile.mesh);
    if (sc.hasRoads) UnloadModel(sc.roads);
    CloseWindow();
    devices.shutdown();
    return 0;
}
