// IDS viewer - driver display cameras (see display_views.h).
#include "display_views.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "raymath.h"
#include "rlgl.h"

namespace ids_view {
using ids::Vec3;

static Vector3 V(const Vec3& p) { return {static_cast<float>(p.x), static_cast<float>(p.z), static_cast<float>(-p.y)}; }

void beginOffAxis3D(const Camera3D& cam, double l, double r, double b, double t) {
    rlDrawRenderBatchActive();
    rlMatrixMode(RL_PROJECTION);
    rlPushMatrix();
    rlLoadIdentity();
    const double n = rlGetCullDistanceNear(), f = rlGetCullDistanceFar();
    rlFrustum(l * n, r * n, b * n, t * n, n, f);
    rlMatrixMode(RL_MODELVIEW);
    rlLoadIdentity();
    Matrix view = MatrixLookAt(cam.position, cam.target, cam.up);
    rlMultMatrixf(MatrixToFloat(view));
    rlEnableDepthTest();
}

Camera3D screenCamera(const Head& h, const ids::DisplayRig::Screen& s) {
    Camera3D c{};
    Vec3 into = h.toWorld(-s.normal), up = h.toWorld(s.up);
    c.position = V(h.eye);
    c.target = V(h.eye + into * 10.0);
    c.up = V(up);
    c.fovy = 60;
    c.projection = CAMERA_PERSPECTIVE;
    return c;
}

// seat space (x right, y up, -z forward) -> vehicle body (x forward, y left, z up)
static Vec3 seatToBody(double x, double y, double z) { return {-z, -x, y}; }
static Vec3 rotate(const float q[4], double x, double y, double z) {
    // v' = q v q*, q = (x, y, z, w)
    double qx = q[0], qy = q[1], qz = q[2], qw = q[3];
    double tx = 2 * (qy * z - qz * y), ty = 2 * (qz * x - qx * z), tz = 2 * (qx * y - qy * x);
    return {x + qw * tx + (qy * tz - qz * ty), y + qw * ty + (qz * tx - qx * tz), z + qw * tz + (qx * ty - qy * tx)};
}

Vec3 headForwardBody(const float quat[4]) {
    Vec3 f = rotate(quat, 0, 0, -1);
    return seatToBody(f.x, f.y, f.z);
}

Camera3D eyeCamera(const ids::Vehicle& v, const Vec3& eyeBody, const float pos[3], const float quat[4]) {
    Vec3 eye = v.bodyToWorld(eyeBody + seatToBody(pos[0], pos[1], pos[2]));
    Vec3 f = rotate(quat, 0, 0, -1), u = rotate(quat, 0, 1, 0);
    Vec3 fw = v.frame() * seatToBody(f.x, f.y, f.z), uw = v.frame() * seatToBody(u.x, u.y, u.z);
    Camera3D c{};
    c.position = V(eye);
    c.target = V(eye + fw * 10.0);
    c.up = V(uw);
    c.fovy = 60;
    c.projection = CAMERA_PERSPECTIVE;
    return c;
}

// Textured quad centred at p facing 'eye'; uv of the top-left and bottom-right corners given.
static void quadFacing(Vector3 p, Vector3 eye, Vector3 upHint, float hw, float hh, unsigned int tex,
                       float u0, float v0, float u1, float v1) {
    Vector3 n = Vector3Normalize(Vector3Subtract(eye, p));
    Vector3 right = Vector3CrossProduct(upHint, n);
    if (Vector3Length(right) < 1e-4f) right = {1, 0, 0};
    right = Vector3Normalize(right);
    Vector3 up = Vector3CrossProduct(n, right);
    auto P = [&](float sx, float sy) { return Vector3Add(p, Vector3Add(Vector3Scale(right, sx * hw), Vector3Scale(up, sy * hh))); };
    Vector3 bl = P(-1, -1), br = P(1, -1), tr = P(1, 1), tl = P(-1, 1);
    rlSetTexture(tex);
    rlBegin(RL_QUADS);
    rlColor4ub(255, 255, 255, 255);
    rlNormal3f(n.x, n.y, n.z);
    rlTexCoord2f(u0, v1); rlVertex3f(bl.x, bl.y, bl.z);
    rlTexCoord2f(u1, v1); rlVertex3f(br.x, br.y, br.z);
    rlTexCoord2f(u1, v0); rlVertex3f(tr.x, tr.y, tr.z);
    rlTexCoord2f(u0, v0); rlVertex3f(tl.x, tl.y, tl.z);
    rlEnd();
    rlSetTexture(0);
}

void drawMirrorsInWorld(const ids::Vehicle& v, const RenderTexture2D* tex, int count, Vector3 eye) {
    const auto& mir = v.profile().mirrors;
    Vector3 up = V(v.frame().c2);
    for (int m = 0; m < count && m < static_cast<int>(mir.size()) && m < 3; ++m) {
        Vector3 p = V(v.bodyToWorld(mir[static_cast<std::size_t>(m)]));
        Vector3 toEye = Vector3Normalize(Vector3Subtract(eye, p));
        p = Vector3Add(p, Vector3Scale(toEye, 0.05f));   // just in front of the mirror housing
        // glass sizes: door mirrors about 22 x 12 cm, interior mirror 26 x 7 cm (render textures 420x220 / 560x160)
        float hw = m == 2 ? 0.13f : 0.11f;
        float hh = hw * static_cast<float>(tex[m].texture.height) / static_cast<float>(tex[m].texture.width);
        // render textures are bottom-up (v = 1 at the top); a mirror shows the picture left-right reversed
        quadFacing(p, eye, up, hw, hh, tex[m].texture.id, 1, 1, 0, 0);
    }
    rlDrawRenderBatchActive();
}

void drawPanelInWorld(const ids::Vehicle& v, const Vec3& eyeBody, Texture2D tex) {
    Vector3 eye = V(v.bodyToWorld(eyeBody));
    Vector3 p = V(v.bodyToWorld(eyeBody + Vec3{0.55, 0.0, -0.30}));
    float hw = 0.16f, hh = hw * static_cast<float>(tex.height) / static_cast<float>(tex.width);
    rlDrawRenderBatchActive();
    rlDisableDepthTest();
    quadFacing(p, eye, V(v.frame().c2), hw, hh, tex.id, 0, 1, 1, 0);
    rlDrawRenderBatchActive();
    rlEnableDepthTest();
}

const char* spanWindowOverMonitors() {
    int n = GetMonitorCount();
    if (n <= 0) return "no monitors reported; window left as it is";
    int x0 = 1 << 30, y0 = 1 << 30, x1 = -(1 << 30), y1 = -(1 << 30);
    for (int i = 0; i < n; ++i) {
        Vector2 p = GetMonitorPosition(i);
        int w = GetMonitorWidth(i), h = GetMonitorHeight(i);
        x0 = std::min(x0, static_cast<int>(p.x)); y0 = std::min(y0, static_cast<int>(p.y));
        x1 = std::max(x1, static_cast<int>(p.x) + w); y1 = std::max(y1, static_cast<int>(p.y) + h);
    }
    SetWindowState(FLAG_WINDOW_UNDECORATED);
    SetWindowPosition(x0, y0);
    SetWindowSize(x1 - x0, y1 - y0);
    static char note[160];
    std::snprintf(note, sizeof note, "window spans %d monitor%s: %d x %d at (%d, %d)%s", n, n == 1 ? "" : "s", x1 - x0, y1 - y0, x0, y0,
                  n == 2 ? " - two monitors found, three expected" : (n == 1 ? " (one wide display, e.g. NVIDIA Surround / AMD Eyefinity)" : ""));
    return note;
}

}  // namespace ids_view
