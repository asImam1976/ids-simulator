// IDS viewer - procedural vehicle models. See vehicle_model.h.
#include "vehicle_model.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <functional>
#include <map>
#include <vector>
#include "rlgl.h"

using ids::Mat3;
using ids::Vec3;

namespace ids_render {
namespace {

constexpr double kPi = 3.14159265358979323846;
// vertex-colour alpha codes understood by the lit shader (mode 0)
constexpr unsigned char kPaint = 100, kBrakeLamp = 150, kIndL = 168, kIndR = 182, kGlow = 200, kSolid = 255;

Vector3 V(const Vec3& p) { return {static_cast<float>(p.x), static_cast<float>(p.z), static_cast<float>(-p.y)}; }
double smooth(double e0, double e1, double x) { double t = std::clamp((x - e0) / (e1 - e0), 0.0, 1.0); return t * t * (3 - 2 * t); }
Mat3 rotX(double a) { Mat3 m; double c = std::cos(a), s = std::sin(a); m.c0 = {1, 0, 0}; m.c1 = {0, c, s}; m.c2 = {0, -s, c}; return m; }
// body-frame rotation + translation -> raylib model matrix
Matrix toMatrix(const Mat3& R, const Vec3& t) {
    Vector3 a = V(R.c0), b = V(R.c1), c = V(R.c2), p = V(t);
    Matrix m{};
    m.m0 = a.x; m.m1 = a.y; m.m2 = a.z; m.m3 = 0;
    m.m4 = b.x; m.m5 = b.y; m.m6 = b.z; m.m7 = 0;
    m.m8 = c.x; m.m9 = c.y; m.m10 = c.z; m.m11 = 0;
    m.m12 = p.x; m.m13 = p.y; m.m14 = p.z; m.m15 = 1;
    return m;
}
Color rgb(int r, int g, int b, unsigned char a = kSolid) { return {static_cast<unsigned char>(r), static_cast<unsigned char>(g), static_cast<unsigned char>(b), a}; }

// ---------------------------------------------------------------- mesh building
struct MeshData {
    std::vector<float> pos, nrm, uv, uv2;
    std::vector<unsigned char> col;
    std::size_t count() const { return pos.size() / 3; }
    void vert(const Vec3& p, const Vec3& n, float u, float v, Color c) {
        pos.insert(pos.end(), {static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)});
        nrm.insert(nrm.end(), {static_cast<float>(n.x), static_cast<float>(n.y), static_cast<float>(n.z)});
        uv.insert(uv.end(), {u, v});
        uv2.insert(uv2.end(), {0.f, 0.f});
        col.insert(col.end(), {c.r, c.g, c.b, c.a});
    }
    // flat triangle in vertex-material mode: uv = (roughness, metallic)
    void tri(const Vec3& a, const Vec3& b, const Vec3& c, Color k, float rough, float metal) {
        Vec3 n = (b - a).cross(c - a);
        double l = n.length();
        if (l < 1e-12) return;
        n = n / l;
        vert(a, n, rough, metal, k); vert(b, n, rough, metal, k); vert(c, n, rough, metal, k);
    }
    void quad(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, Color k, float rough, float metal) {
        tri(a, b, c, k, rough, metal); tri(a, c, d, k, rough, metal);
    }
    // oriented box: centre, half extents along R's axes
    void box(const Vec3& c, const Vec3& h, const Mat3& R, Color k, float rough, float metal) {
        Vec3 p[8];
        for (int i = 0; i < 8; ++i) p[i] = c + R * Vec3{(i & 1 ? h.x : -h.x), (i & 2 ? h.y : -h.y), (i & 4 ? h.z : -h.z)};
        const int f[6][4] = {{0, 2, 6, 4}, {1, 5, 7, 3}, {0, 4, 5, 1}, {2, 3, 7, 6}, {0, 1, 3, 2}, {4, 6, 7, 5}};
        for (auto& q : f) quad(p[q[0]], p[q[1]], p[q[2]], p[q[3]], k, rough, metal);
    }
    void box(const Vec3& c, const Vec3& h, Color k, float rough, float metal) { box(c, h, Mat3{}, k, rough, metal); }
    // smooth cylinder / cone between a and b
    void cyl(const Vec3& a, const Vec3& b, double ra, double rb, int seg, Color k, float rough, float metal, bool caps = true) {
        Vec3 ax = (b - a).normalized();
        Vec3 t = std::fabs(ax.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{1, 0, 0};
        Vec3 u = ax.cross(t).normalized(), w = ax.cross(u);
        for (int i = 0; i < seg; ++i) {
            double a0 = 2 * kPi * i / seg, a1 = 2 * kPi * (i + 1) / seg;
            Vec3 d0 = u * std::cos(a0) + w * std::sin(a0), d1 = u * std::cos(a1) + w * std::sin(a1);
            Vec3 p0 = a + d0 * ra, p1 = a + d1 * ra, q0 = b + d0 * rb, q1 = b + d1 * rb;
            vert(p0, d0, rough, metal, k); vert(p1, d1, rough, metal, k); vert(q1, d1, rough, metal, k);
            vert(p0, d0, rough, metal, k); vert(q1, d1, rough, metal, k); vert(q0, d0, rough, metal, k);
            if (caps) { tri(a, p1, p0, k, rough, metal); tri(b, q0, q1, k, rough, metal); }
        }
    }
    // torus around axis 'ax' through c
    void torus(const Vec3& c, const Vec3& ax, double R, double r, int seg, int sides, Color k, float rough, float metal) {
        Vec3 t = std::fabs(ax.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{1, 0, 0};
        Vec3 u = ax.cross(t).normalized(), w = ax.cross(u);
        auto P = [&](int i, int j, Vec3& n) {
            double a = 2 * kPi * i / seg, b = 2 * kPi * j / sides;
            Vec3 d = u * std::cos(a) + w * std::sin(a);
            n = d * std::cos(b) + ax * std::sin(b);
            return c + d * R + n * r;
        };
        for (int i = 0; i < seg; ++i)
            for (int j = 0; j < sides; ++j) {
                Vec3 n00, n10, n11, n01;
                Vec3 p00 = P(i, j, n00), p10 = P(i + 1, j, n10), p11 = P(i + 1, j + 1, n11), p01 = P(i, j + 1, n01);
                vert(p00, n00, rough, metal, k); vert(p10, n10, rough, metal, k); vert(p11, n11, rough, metal, k);
                vert(p00, n00, rough, metal, k); vert(p11, n11, rough, metal, k); vert(p01, n01, rough, metal, k);
            }
    }
    void append(const MeshData& o) {
        pos.insert(pos.end(), o.pos.begin(), o.pos.end()); nrm.insert(nrm.end(), o.nrm.begin(), o.nrm.end());
        uv.insert(uv.end(), o.uv.begin(), o.uv.end()); uv2.insert(uv2.end(), o.uv2.begin(), o.uv2.end());
        col.insert(col.end(), o.col.begin(), o.col.end());
    }
    Mesh upload() const {
        Mesh m{};
        m.vertexCount = static_cast<int>(count());
        m.triangleCount = m.vertexCount / 3;
        if (m.vertexCount == 0) return m;
        auto cp = [](const std::vector<float>& v) { float* p = static_cast<float*>(MemAlloc(static_cast<unsigned int>(v.size() * sizeof(float)))); std::memcpy(p, v.data(), v.size() * sizeof(float)); return p; };
        m.vertices = cp(pos); m.normals = cp(nrm); m.texcoords = cp(uv); m.texcoords2 = cp(uv2);
        m.colors = static_cast<unsigned char*>(MemAlloc(static_cast<unsigned int>(col.size())));
        std::memcpy(m.colors, col.data(), col.size());
        UploadMesh(&m, false);
        return m;
    }
};

// Chassis lattice of the soft body (rest positions), used to bend the shell with the physics.
struct SkinInfo {
    std::vector<double> xs, zt;
    double zb = 0.5, halfW = 0.9;
    int stations() const { return static_cast<int>(xs.size()); }
    void apply(MeshData& m) const {
        if (xs.size() < 2) return;
        for (std::size_t i = 0; i < m.count(); ++i) {
            double x = m.pos[i * 3], z = m.pos[i * 3 + 2];
            std::size_t k = 0;
            while (k + 2 < xs.size() && x > xs[k + 1]) ++k;
            double tx = std::clamp((x - xs[k]) / (xs[k + 1] - xs[k]), 0.0, 1.0);
            double top = zt[k] + (zt[k + 1] - zt[k]) * tx;
            m.uv2[i * 2] = static_cast<float>(k + tx);
            m.uv2[i * 2 + 1] = static_cast<float>(std::clamp((z - zb) / std::max(0.2, top - zb), 0.0, 1.0));
        }
    }
};

// ---------------------------------------------------------------- body shell (loft)
struct Track {
    std::vector<std::pair<double, double>> k;
    Track& add(double x, double v) { k.push_back({x, v}); std::sort(k.begin(), k.end()); return *this; }
    double at(double x) const {
        if (k.empty()) return 0;
        if (x <= k.front().first) return k.front().second;
        if (x >= k.back().first) return k.back().second;
        for (std::size_t i = 1; i < k.size(); ++i)
            if (x <= k[i].first) {
                double t = (x - k[i - 1].first) / std::max(1e-9, k[i].first - k[i - 1].first);
                return k[i - 1].second + (k[i].second - k[i - 1].second) * t;
            }
        return k.back().second;
    }
};

struct Loft {
    double x0 = -2, x1 = 2, rR = 0.2, rF = 0.2;
    Track zb, belt, top, wb, wt, bed;
    double crown = 0.03, rb = 0.06, rr = 0.1, tuck = 0.03, inset = 0.03;
};

enum Seg { SegBottom = 0, SegCorner, SegSide, SegBelt, SegGreen, SegRoofEdge, SegRoof };
struct SecPt { double y, z; int seg; double t; };

const int kSegHi[7] = {3, 3, 7, 2, 6, 3, 6};
const int kSegLo[7] = {2, 2, 4, 1, 4, 2, 4};

double endShrink(const Loft& L, double x) {
    if (L.rF > 0 && x > L.x1 - L.rF) { double t = std::min(1.0, (x - (L.x1 - L.rF)) / L.rF); return 1 - std::sqrt(std::max(0.0, 1 - t * t)); }
    if (L.rR > 0 && x < L.x0 + L.rR) { double t = std::min(1.0, ((L.x0 + L.rR) - x) / L.rR); return 1 - std::sqrt(std::max(0.0, 1 - t * t)); }
    return 0;
}

// Right half of the cross-section at x, bottom centre to top centre (y >= 0, mirrored later).
std::vector<SecPt> section(const Loft& L, double x, bool hi) {
    const int* n = hi ? kSegHi : kSegLo;
    double zb = L.zb.at(x), top = L.top.at(x), belt = std::clamp(L.belt.at(x), zb + 0.1, top);
    double wb = L.wb.at(x), wt = std::min(L.wt.at(x), wb), bed = L.bed.at(x);
    double rb = std::min(L.rb, (belt - zb) * 0.4);
    double gh = top - belt;
    double rr = std::clamp(std::min(L.rr, gh * 0.6), 0.0, wt * 0.5);
    double wg = wb - L.inset;
    std::vector<SecPt> out;
    auto put = [&](double y, double z, int s, double t) { out.push_back({std::max(0.0, y), z, s, t}); };
    for (int i = 0; i < n[0]; ++i) { double t = double(i) / n[0]; put(t * (wb - rb), zb, SegBottom, t); }
    for (int i = 0; i < n[1]; ++i) { double t = double(i) / n[1], a = -kPi / 2 + t * kPi / 2; put(wb - rb + rb * std::cos(a), zb + rb + rb * std::sin(a), SegCorner, t); }
    for (int i = 0; i < n[2]; ++i) { double t = double(i) / n[2]; put(wb - L.tuck * std::pow(1 - t, 3), zb + rb + t * (belt - zb - rb), SegSide, t); }
    double gz0 = std::min(belt + 0.015, top);
    for (int i = 0; i < n[3]; ++i) { double t = double(i) / n[3]; put(wb - L.inset * t, belt + (gz0 - belt) * t, SegBelt, t); }
    double zE = top - rr;
    zE = std::max(zE, gz0);
    for (int i = 0; i < n[4]; ++i) { double t = double(i) / n[4]; put(wg + (wt - wg) * t + (gh > 0.2 ? 0.012 * std::sin(kPi * t) : 0), gz0 + (zE - gz0) * t, SegGreen, t); }
    for (int i = 0; i < n[5]; ++i) { double t = double(i) / n[5], a = t * kPi / 2; put(wt - rr + rr * std::cos(a), zE + rr * std::sin(a), SegRoofEdge, t); }
    double yr = std::max(0.0, wt - rr);
    double bf = std::clamp(bed / 0.03, 0.0, 1.0);
    for (int i = 0; i <= n[6]; ++i) {
        double t = double(i) / n[6];
        double ry = yr * (1 - t), rz = top + L.crown * (1 - (1 - t) * (1 - t)) * (yr > 0.2 ? 1 : 0);
        double by, bz;   // open load bed: rail top, inner wall, floor
        if (t < 0.15) { double u = t / 0.15; by = yr + (wt - 0.07 - yr) * u; bz = top; }
        else if (t < 0.45) { double u = (t - 0.15) / 0.30; by = wt - 0.07 - 0.015 * u; bz = top - bed * u; }
        else { double u = (t - 0.45) / 0.55; by = (wt - 0.085) * (1 - u); bz = top - bed; }
        put(ry + (by - ry) * bf, rz + (bz - rz) * bf, SegRoof, t);
    }
    double shrink = endShrink(L, x);
    if (shrink > 0) for (auto& p : out) p.y = std::max(0.0, p.y - wb * shrink);
    return out;
}

struct Arch { double x, zc, r, yIn; };
double trunkTail(double zb) { return zb + 0.52; }

struct Px { Color c{255, 255, 255, 255}; float rough = 0.4f, metal = 0.f, paint = 1.f; int lamp = 0; };
struct Rect { double y0 = 0, y1 = 0, z0 = 0, z1 = 0; bool in(double ay, double z, double wb, double m = 0) const { return ay >= y0 * wb + m && ay <= y1 * wb - m && z >= z0 + m && z <= z1 - m; } bool valid() const { return z1 > z0; } };
struct Span { double a, b; int side; };   // side 0 both, +1 left, -1 right

// What is painted where on a shell: windows, pillars, seams, lamps, grille, plates, trim, dust.
struct Look {
    double x0 = 0, x1 = 0, roof = 2, belt = 1;
    bool wsRamp = false; double wsBase = 0, wsTop = 0;
    bool rwRamp = false; double rwBase = 0, rwTop = 0;
    bool fGlass = false; Rect fg; bool rGlass = false; Rect rg;
    std::vector<Span> windows, seams, handles;
    bool blackPillars = true;
    double frontZone = 0.2, rearZone = 0.15;
    Rect head, ind, fog, grille, plate; double bumperF = 0; Color bumperFCol{40, 40, 42, 255}; bool bumperFPaint = false;
    Rect tail, rplate; double bumperR = 0; Color bumperRCol{40, 40, 42, 255}; bool bumperRPaint = false;
    double sill = 0;
    bool stripe = false; double s0 = 0, s1 = 0; Color stripeCol{30, 30, 30, 255};
    bool cargo = false;
    double dust = 0.35;
    bool hoodSeam = false; double hoodX = 0;
};

Px glassPx() { Px p; p.c = rgb(22, 26, 30); p.rough = 0.04f; p.metal = 0; p.paint = 0; return p; }
Px sealPx() { Px p; p.c = rgb(12, 12, 12); p.rough = 0.5f; p.paint = 0; return p; }
Px plasticPx(int g = 34) { Px p; p.c = rgb(g, g, g + 1); p.rough = 0.65f; p.paint = 0; return p; }

Px classify(const Look& lk, const Loft& L, double x, double y, double z, int seg) {
    double ay = std::fabs(y);
    int side = y >= 0 ? 1 : -1;
    double wb = L.wb.at(x), zb = L.zb.at(x), belt = L.belt.at(x), top = L.top.at(x);
    bool front = x > lk.x1 - lk.frontZone, rear = x < lk.x0 + lk.rearZone;
    Px p;
    if (seg == SegBottom || (seg == SegCorner && !front && !rear)) { p = plasticPx(22); p.rough = 0.9f; return p; }
    // ---- glass
    auto aLine = [&](double zz) { return lk.wsBase + (zz - lk.belt) / std::max(0.1, lk.roof - lk.belt) * (lk.wsTop - lk.wsBase); };
    auto cLine = [&](double zz) { return lk.rwBase + (zz - lk.belt) / std::max(0.1, lk.roof - lk.belt) * (lk.rwTop - lk.rwBase); };
    bool greenSide = (seg == SegGreen || seg == SegRoofEdge || (seg == SegBelt && z > belt + 0.005)) && top - belt > 0.15;
    double wtx = L.wt.at(x);
    // windscreen / rear screen on the sloped part of the roof line (wrapping into the roof edge)
    if (seg == SegRoof || seg == SegRoofEdge) {
        for (double m : {0.02, 0.0}) {
            if (lk.wsRamp && x > lk.wsTop + 0.03 + m && x < lk.wsBase - 0.02 - m && ay < wtx - 0.045 - m) return m > 0 ? glassPx() : sealPx();
            if (lk.rwRamp && x > lk.rwBase + 0.02 + m && x < lk.rwTop - 0.03 - m && ay < wtx - 0.06 - m) return m > 0 ? glassPx() : sealPx();
        }
    }
    if (greenSide && !front && !rear) {
        for (double m : {0.02, 0.0}) {
            for (const auto& w : lk.windows) {
                if (w.side != 0 && w.side != side) continue;
                double xa = w.b, xc = w.a;
                if (lk.wsRamp) xa = std::min(xa, aLine(z) - 0.025);
                if (lk.rwRamp) xc = std::max(xc, cLine(z) + 0.03);
                if (x > xc + m && x < xa - m && z > belt + 0.02 + m && z < top - L.rr * 0.15 - m) return m > 0 ? glassPx() : sealPx();
            }
        }
        if (lk.blackPillars) return plasticPx(18);
    }
    if ((seg == SegRoof || seg == SegRoofEdge) && lk.hoodSeam && std::fabs(x - lk.hoodX) < 0.004) return sealPx();
    if (front && lk.fGlass) for (double m : {0.02, 0.0}) if (lk.fg.in(ay, z, wb, m)) return m > 0 ? glassPx() : sealPx();
    if (rear && lk.rGlass) for (double m : {0.02, 0.0}) if (lk.rg.in(ay, z, wb, m)) return m > 0 ? glassPx() : sealPx();
    // ---- front face
    if (front) {
        if (lk.head.valid() && lk.head.in(ay, z, wb)) {
            if (!lk.head.in(ay, z, wb, 0.012)) return sealPx();
            Px h; h.c = rgb(205, 208, 212); h.rough = 0.12f; h.metal = 0.85f; h.paint = 0; h.lamp = 1;
            double cy = (lk.head.y0 + lk.head.y1) * 0.5 * wb, cz = (lk.head.z0 + lk.head.z1) * 0.5;
            double rr = std::min((lk.head.y1 - lk.head.y0) * wb, lk.head.z1 - lk.head.z0) * 0.32;
            if ((ay - cy) * (ay - cy) + (z - cz) * (z - cz) < rr * rr) h.c = rgb(240, 240, 235);
            return h;
        }
        if (lk.ind.valid() && lk.ind.in(ay, z, wb)) { Px h; h.c = rgb(235, 130, 25); h.rough = 0.15f; h.paint = 0; h.lamp = side > 0 ? 3 : 4; return h; }
        if (lk.fog.valid() && lk.fog.in(ay, z, wb)) { Px h; h.c = rgb(215, 215, 210); h.rough = 0.1f; h.metal = 0.6f; h.paint = 0; return h; }
        if (lk.plate.valid() && lk.plate.in(ay * (y >= 0 ? 1 : 1), z, wb)) {
            Px h; h.paint = 0; h.rough = 0.5f; h.c = rgb(236, 236, 230);
            if (!lk.plate.in(ay, z, wb, 0.008)) h.c = rgb(30, 110, 60);
            else if (z > lk.plate.z0 + 0.035 && z < lk.plate.z1 - 0.03) {
                double cell = std::fmod(y + 1.0, 0.045);
                if (cell > 0.008 && cell < 0.034) h.c = rgb(25, 90, 50);
            }
            return h;
        }
        if (lk.grille.valid() && lk.grille.in(ay, z, wb)) {
            if (!lk.grille.in(ay, z, wb, 0.015)) { Px h; h.c = rgb(185, 188, 192); h.rough = 0.15f; h.metal = 1; h.paint = 0; return h; }
            Px h = plasticPx(14);
            if (std::fmod(z - lk.grille.z0, 0.045) < 0.016) h.c = rgb(55, 56, 58);
            return h;
        }
        if (z < lk.bumperF) {
            if (lk.bumperFPaint && z > zb + 0.07) return p;
            Px h; h.c = lk.bumperFCol; h.rough = 0.55f; h.paint = 0; if (z < zb + 0.07) h.c = rgb(28, 28, 28); return h;
        }
    }
    if (rear) {
        if (lk.tail.valid() && lk.tail.in(ay, z, wb)) {
            if (!lk.tail.in(ay, z, wb, 0.01)) return sealPx();
            double f = (z - lk.tail.z0) / (lk.tail.z1 - lk.tail.z0);
            Px h; h.rough = 0.12f; h.paint = 0;
            if (f < 0.2) { h.c = rgb(230, 230, 228); h.lamp = 5; }
            else if (f > 0.78) { h.c = rgb(235, 125, 25); h.lamp = side > 0 ? 3 : 4; }
            else { h.c = rgb(175, 18, 16); h.lamp = 2; }
            return h;
        }
        if (lk.rplate.valid() && lk.rplate.in(ay, z, wb)) {
            Px h; h.paint = 0; h.rough = 0.5f; h.c = rgb(236, 236, 230);
            if (!lk.rplate.in(ay, z, wb, 0.008)) h.c = rgb(30, 110, 60);
            else if (z > lk.rplate.z0 + 0.035 && z < lk.rplate.z1 - 0.03) { double cell = std::fmod(y + 1.0, 0.045); if (cell > 0.008 && cell < 0.034) h.c = rgb(25, 90, 50); }
            return h;
        }
        if (z < lk.bumperR) {
            if (lk.bumperRPaint && z > zb + 0.07) return p;
            Px h; h.c = lk.bumperRCol; h.rough = 0.5f; h.paint = 0; h.metal = lk.bumperRCol.r > 120 ? 0.8f : 0.f; if (z < zb + 0.06) h.c = rgb(28, 28, 28); return h;
        }
    }
    // ---- cargo body planks
    if (lk.cargo) {
        Px h; h.paint = 0; h.rough = 0.8f;
        double post = std::fmod(x - lk.x0 + 10.0, 1.05);
        if (seg == SegRoof) { h.c = rgb(70, 52, 36); return h; }   // floor and inner walls
        if (z > top - 0.06 || z < zb + 0.07) { h.c = rgb(45, 48, 52); h.metal = 0.5f; h.rough = 0.45f; return h; }   // steel rails
        if (!rear && !front && post < 0.07) { h.c = rgb(50, 53, 58); h.metal = 0.5f; h.rough = 0.45f; return h; }    // posts
        int plank = static_cast<int>((z - zb) / 0.2);
        double gap = std::fmod(z - zb, 0.2);
        int tone = 120 + ((plank * 37) % 23) - 11;
        h.c = gap < 0.012 ? rgb(40, 30, 22) : rgb(tone, static_cast<int>(tone * 0.72), static_cast<int>(tone * 0.48));
        if (rear && lk.tail.valid() && lk.tail.in(ay, z, wb)) { h.c = rgb(175, 18, 16); h.lamp = 2; h.rough = 0.15f; }
        return h;
    }
    // ---- sides: seams, handles, sill trim, stripes
    if (seg == SegSide || seg == SegBelt || seg == SegCorner) {
        if (!front && !rear) {
            for (const auto& s : lk.seams)
                if ((s.side == 0 || s.side == side) && std::fabs(x - s.a) < 0.0035 && z > zb + 0.06 && z < std::min(belt, s.b)) return sealPx();
            for (const auto& h : lk.handles)
                if ((h.side == 0 || h.side == side) && std::fabs(x - h.a) < 0.075 && std::fabs(z - h.b) < 0.016) { Px q = plasticPx(30); q.rough = 0.35f; return q; }
        }
        if (lk.sill > 0 && z < zb + lk.sill && !front && !rear) return plasticPx(30);
        if (lk.stripe && z > lk.s0 && z < lk.s1) { Px q; q.c = lk.stripeCol; q.rough = 0.35f; q.paint = 0; return q; }
    }
    // ---- paint with road dust towards the bottom
    double d = smooth(zb + 0.55, zb, z) * lk.dust;
    if (d > 0.01) { p.c = rgb(150, 128, 98); p.paint = static_cast<float>(1 - d * 0.85); p.rough = static_cast<float>(0.4 + 0.4 * d); }
    return p;
}

// Shell grid: stations along x (spaced by arc length so noses and screens get detail).
struct Shell {
    std::vector<double> xs, ss;
    double S = 1;
    std::vector<std::vector<SecPt>> secs;
};

Shell makeStations(const Loft& L, double ds, bool hi) {
    std::vector<double> fx, fs;
    double s = 0, px = L.x0;
    auto metric = [&](double x) { double sh = endShrink(L, x); return std::array<double, 4>{L.wb.at(x) * (1 - sh), L.top.at(x), L.zb.at(x), L.belt.at(x)}; };
    auto pm = metric(px);
    for (int i = 0; i <= 4000; ++i) {
        double x = L.x0 + (L.x1 - L.x0) * i / 4000.0;
        auto m = metric(x);
        if (i > 0) s += std::sqrt((x - px) * (x - px) + (m[0] - pm[0]) * (m[0] - pm[0]) + (m[1] - pm[1]) * (m[1] - pm[1]) + 0.5 * (m[2] - pm[2]) * (m[2] - pm[2]));
        fx.push_back(x); fs.push_back(s);
        px = x; pm = m;
    }
    Shell sh;
    sh.S = s;
    int n = std::max(4, static_cast<int>(std::ceil(s / ds)) + 1);
    std::size_t j = 0;
    for (int k = 0; k < n; ++k) {
        double target = s * k / (n - 1);
        while (j + 1 < fs.size() && fs[j + 1] < target) ++j;
        double x = fx[j];
        if (j + 1 < fs.size() && fs[j + 1] > fs[j]) x = fx[j] + (fx[j + 1] - fx[j]) * std::clamp((target - fs[j]) / (fs[j + 1] - fs[j]), 0.0, 1.0);
        sh.xs.push_back(k == 0 ? L.x0 : (k == n - 1 ? L.x1 : x));
        sh.ss.push_back(target);
    }
    for (double x : sh.xs) sh.secs.push_back(section(L, x, hi));
    return sh;
}

double xAtS(const Shell& sh, double s) {
    if (s <= 0) return sh.xs.front();
    for (std::size_t k = 1; k < sh.ss.size(); ++k)
        if (s <= sh.ss[k]) { double t = (s - sh.ss[k - 1]) / std::max(1e-9, sh.ss[k] - sh.ss[k - 1]); return sh.xs[k - 1] + (sh.xs[k] - sh.xs[k - 1]) * t; }
    return sh.xs.back();
}

// loop index u (0..NU) -> point on the full section (right side first, y < 0)
SecPt loopPt(const std::vector<SecPt>& half, int u) {
    int nh = static_cast<int>(half.size()), nu = 2 * (nh - 1);
    u = ((u % nu) + nu) % nu;
    if (u <= nh - 1) { SecPt p = half[static_cast<std::size_t>(u)]; p.y = -p.y; return p; }
    return half[static_cast<std::size_t>(nu - u)];
}

struct ShellOut { MeshData mesh; Texture2D albedo{}, mat{}; };

// Exterior shell mesh + baked look texture.
ShellOut buildShell(const Loft& L, const Look& look, const std::vector<Arch>& arches, bool hi, bool texture, int texW, int texH) {
    ShellOut out;
    Shell sh = makeStations(L, hi ? 0.05 : 0.11, hi);
    int ns = static_cast<int>(sh.xs.size()), nh = static_cast<int>(sh.secs[0].size()), nu = 2 * (nh - 1);
    std::vector<std::vector<Vec3>> P(static_cast<std::size_t>(ns), std::vector<Vec3>(static_cast<std::size_t>(nu + 1)));
    std::vector<std::vector<char>> inside(static_cast<std::size_t>(ns), std::vector<char>(static_cast<std::size_t>(nu + 1), 0));
    for (int k = 0; k < ns; ++k)
        for (int u = 0; u <= nu; ++u) {
            SecPt q = loopPt(sh.secs[static_cast<std::size_t>(k)], u);
            Vec3 p{sh.xs[static_cast<std::size_t>(k)], q.y, q.z};
            P[static_cast<std::size_t>(k)][static_cast<std::size_t>(u)] = p;
            for (const auto& a : arches)
                if (std::fabs(p.y) > a.yIn && (p.x - a.x) * (p.x - a.x) + (p.z - a.zc) * (p.z - a.zc) < a.r * a.r) inside[static_cast<std::size_t>(k)][static_cast<std::size_t>(u)] = 1;
        }
    // pull the rim of each wheel-arch hole onto the circle so the cut-out is round
    auto P0 = P;
    for (int k = 0; k < ns; ++k)
        for (int u = 0; u <= nu; ++u) {
            if (!inside[static_cast<std::size_t>(k)][static_cast<std::size_t>(u)]) continue;
            bool edge = false;
            for (int dk = -1; dk <= 1 && !edge; ++dk)
                for (int du = -1; du <= 1; ++du) {
                    int kk = k + dk, uu = u + du;
                    if (kk < 0 || kk >= ns) continue;
                    uu = (uu + nu) % nu;
                    if (!inside[static_cast<std::size_t>(kk)][static_cast<std::size_t>(uu)]) { edge = true; break; }
                }
            if (!edge) continue;
            Vec3& p = P[static_cast<std::size_t>(k)][static_cast<std::size_t>(u)];
            for (const auto& a : arches) {
                double dx = P0[static_cast<std::size_t>(k)][static_cast<std::size_t>(u)].x - a.x, dz = P0[static_cast<std::size_t>(k)][static_cast<std::size_t>(u)].z - a.zc, d = std::sqrt(dx * dx + dz * dz);
                if (d < a.r && d > 1e-6) { p.x = a.x + dx / d * a.r; p.z = a.zc + dz / d * a.r; }
            }
        }
    // quad normals
    auto qn = [&](int k, int u) { Vec3 n = (P[k + 1][u + 1] - P[k][u]).cross(P[k][u + 1] - P[k + 1][u]); double l = n.length(); return l > 1e-10 ? n / l : Vec3{0, 0, 0}; };
    auto removed = [&](int k, int u) { return inside[k][u] && inside[k + 1][u] && inside[k + 1][u + 1] && inside[k][u + 1]; };
    std::vector<std::vector<Vec3>> QN(static_cast<std::size_t>(ns - 1), std::vector<Vec3>(static_cast<std::size_t>(nu)));
    for (int k = 0; k + 1 < ns; ++k) for (int u = 0; u < nu; ++u) QN[k][u] = removed(k, u) ? Vec3{0, 0, 0} : qn(k, u);
    const double cosLim = std::cos(42.0 * kPi / 180.0);
    auto vnormal = [&](int k, int u, const Vec3& self) {
        Vec3 acc{0, 0, 0};
        for (int dk = -1; dk <= 0; ++dk)
            for (int du = -1; du <= 0; ++du) {
                int kk = k + dk, uu = ((u + du) % nu + nu) % nu;
                if (kk < 0 || kk >= ns - 1) continue;
                const Vec3& n = QN[kk][uu];
                if (n.length2() < 0.5) continue;
                if (n.dot(self) >= cosLim) acc += n;
            }
        double l = acc.length();
        return l > 1e-9 ? acc / l : self;
    };
    for (int k = 0; k + 1 < ns; ++k)
        for (int u = 0; u < nu; ++u) {
            if (removed(k, u)) continue;
            Vec3 self = QN[k][u];
            if (self.length2() < 0.5) continue;
            float u0 = static_cast<float>(sh.ss[k] / sh.S), u1 = static_cast<float>(sh.ss[k + 1] / sh.S);
            float v0 = static_cast<float>(double(u) / nu), v1 = static_cast<float>(double(u + 1) / nu);
            Color w{255, 255, 255, 255};
            auto put = [&](int kk, int uu, float tu, float tv) { out.mesh.vert(P[kk][uu], vnormal(kk, uu, self), tu, tv, w); };
            put(k, u, u0, v0); put(k + 1, u, u1, v0); put(k + 1, u + 1, u1, v1);
            put(k, u, u0, v0); put(k + 1, u + 1, u1, v1); put(k, u + 1, u0, v1);
        }
    if (texture) {
        Image alb = GenImageColor(texW, texH, WHITE), mat = GenImageColor(texW, texH, WHITE);
        Color* A = static_cast<Color*>(alb.data);
        Color* M = static_cast<Color*>(mat.data);
        for (int i = 0; i < texW; ++i) {
            double x = xAtS(sh, (i + 0.5) / texW * sh.S);
            auto half = section(L, x, hi);
            for (int j = 0; j < texH; ++j) {
                double uf = (j + 0.5) / texH * nu;
                int ua = static_cast<int>(std::floor(uf));
                double t = uf - ua;
                SecPt a = loopPt(half, ua), b = loopPt(half, ua + 1);
                double y = a.y + (b.y - a.y) * t, z = a.z + (b.z - a.z) * t;
                int seg = t < 0.5 ? a.seg : b.seg;
                Px px = classify(look, L, x, y, z, seg);
                A[j * texW + i] = {px.c.r, px.c.g, px.c.b, 255};
                M[j * texW + i] = {static_cast<unsigned char>(std::clamp(px.rough, 0.f, 1.f) * 255), static_cast<unsigned char>(std::clamp(px.metal, 0.f, 1.f) * 255),
                                   static_cast<unsigned char>(std::clamp(px.paint, 0.f, 1.f) * 255), static_cast<unsigned char>(px.lamp * 32)};
            }
        }
        out.albedo = LoadTextureFromImage(alb);
        out.mat = LoadTextureFromImage(mat);
        GenTextureMipmaps(&out.albedo);
        GenTextureMipmaps(&out.mat);
        SetTextureFilter(out.albedo, TEXTURE_FILTER_TRILINEAR);
        SetTextureFilter(out.mat, TEXTURE_FILTER_TRILINEAR);
        SetTextureWrap(out.albedo, TEXTURE_WRAP_CLAMP);
        SetTextureWrap(out.mat, TEXTURE_WRAP_CLAMP);
        UnloadImage(alb); UnloadImage(mat);
    }
    return out;
}

// Inside of the cab: same sections shrunk inwards, without the glass, faces pointing inwards.
void buildInnerShell(MeshData& m, const Loft& L, const Look& look, double ix0, double ix1) {
    Loft in = L;
    in.x0 = ix0; in.x1 = ix1; in.rF = in.rR = 0;
    Track zb, top, wb, wt;
    for (double x = ix0; x <= ix1 + 1e-6; x += 0.02) {
        zb.add(x, L.zb.at(x) + 0.12); top.add(x, L.top.at(x) - 0.05);
        double sh = endShrink(L, x);
        wb.add(x, (L.wb.at(x) - 0.05) * (1 - sh)); wt.add(x, (L.wt.at(x) - 0.05) * (1 - sh));
    }
    in.zb = zb; in.top = top; in.wb = wb; in.wt = wt; in.bed = Track().add(0, 0);
    Shell sh = makeStations(in, 0.05, true);
    int ns = static_cast<int>(sh.xs.size()), nh = static_cast<int>(sh.secs[0].size()), nu = 2 * (nh - 1);
    for (int k = 0; k + 1 < ns; ++k) {
        double xm = 0.5 * (sh.xs[k] + sh.xs[k + 1]);
        auto outer = section(L, xm, true);
        for (int u = 0; u < nu; ++u) {
            SecPt a = loopPt(sh.secs[k], u), b = loopPt(sh.secs[k + 1], u), c = loopPt(sh.secs[k + 1], u + 1), d = loopPt(sh.secs[k], u + 1);
            SecPt oa = loopPt(outer, u), ob = loopPt(outer, u + 1);
            Px px = classify(look, L, xm, 0.5 * (oa.y + ob.y), 0.5 * (oa.z + ob.z), oa.seg);
            if (px.rough < 0.05f && px.c.r < 40 && px.metal < 0.5f) continue;   // glass: leave open
            double zmid = 0.25 * (a.z + b.z + c.z + d.z);
            Color col; float rough = 0.85f;
            if ((a.seg == SegRoof || a.seg == SegRoofEdge) && L.top.at(xm) > look.roof - 0.05) { col = rgb(150, 146, 138); rough = 0.95f; }   // headliner
            else if (a.seg == SegBottom || a.seg == SegCorner) { col = rgb(24, 24, 24); }                 // floor mat
            else if (zmid > L.belt.at(xm) + 0.01) { col = rgb(34, 34, 36); }                             // pillar trim
            else { col = rgb(44, 44, 46); rough = 0.7f; }                                                // door cards
            Vec3 pa{sh.xs[k], a.y, a.z}, pb{sh.xs[k + 1], b.y, b.z}, pc{sh.xs[k + 1], c.y, c.z}, pd{sh.xs[k], d.y, d.z};
            m.quad(pa, pd, pc, pb, col, rough, 0);   // reversed: faces the cabin
        }
    }
}

// ---------------------------------------------------------------- wheels
struct WheelStyle { bool steel = false; bool truck = false; Color face{190, 192, 196, 255}; };

// Wheel in local coordinates: axle along +y (outer face at +y), centred at the origin.
void buildWheel(MeshData& m, double R, double w, const WheelStyle& st, bool hi) {
    int seg = hi ? 40 : 14;
    double rim = R * (st.truck ? 0.6 : 0.6);
    Color rubber = rgb(16, 16, 17), side = rgb(26, 26, 27);
    // tyre: revolve a profile (radius, y)
    std::vector<std::pair<double, double>> prof = {
        {rim + 0.005, -w * 0.46}, {rim + (R - rim) * 0.45, -w * 0.52}, {R - 0.03, -w * 0.50}, {R - 0.008, -w * 0.44},
        {R, -w * 0.36}, {R, -w * 0.12}, {R - 0.007, -w * 0.10}, {R - 0.007, -w * 0.06}, {R, -w * 0.04}, {R, w * 0.04}, {R - 0.007, w * 0.06}, {R - 0.007, w * 0.10}, {R, w * 0.12},
        {R, w * 0.36}, {R - 0.008, w * 0.44}, {R - 0.03, w * 0.50}, {rim + (R - rim) * 0.45, w * 0.52}, {rim + 0.005, w * 0.46}};
    for (int i = 0; i < seg; ++i) {
        double a0 = 2 * kPi * i / seg, a1 = 2 * kPi * (i + 1) / seg;
        bool lug = (i % 2) == 0;
        for (std::size_t j = 0; j + 1 < prof.size(); ++j) {
            double r0 = prof[j].first, r1 = prof[j + 1].first;
            bool tread = j >= 4 && j <= 12;
            if (tread && !lug && hi) { r0 -= 0.004; r1 -= 0.004; }
            Vec3 p00{r0 * std::cos(a0), prof[j].second, r0 * std::sin(a0)}, p01{r1 * std::cos(a0), prof[j + 1].second, r1 * std::sin(a0)};
            Vec3 p10{r0 * std::cos(a1), prof[j].second, r0 * std::sin(a1)}, p11{r1 * std::cos(a1), prof[j + 1].second, r1 * std::sin(a1)};
            Color c = tread ? rubber : side;
            m.quad(p00, p10, p11, p01, c, tread ? 0.9f : 0.75f, 0);
        }
    }
    // rim barrel (inside), lip, face
    double lipY = w * 0.44, faceY = w * (st.truck ? 0.22 : 0.30);
    Color metal = st.face;
    m.cyl({0, -w * 0.45, 0}, {0, lipY, 0}, rim - 0.008, rim - 0.008, seg, rgb(90, 92, 95), 0.4f, 0.8f, false);
    for (int i = 0; i < seg; ++i) {   // lip ring
        double a0 = 2 * kPi * i / seg, a1 = 2 * kPi * (i + 1) / seg;
        auto P = [&](double r, double y, double a) { return Vec3{r * std::cos(a), y, r * std::sin(a)}; };
        m.quad(P(rim + 0.006, lipY + 0.004, a0), P(rim + 0.006, lipY + 0.004, a1), P(rim - 0.02, lipY, a1), P(rim - 0.02, lipY, a0), metal, 0.2f, 0.9f);
    }
    double hubR = st.truck ? R * 0.30 : R * 0.2;
    if (st.steel) {
        // pressed steel disc with hand holes
        int holes = st.truck ? 8 : 6;
        for (int i = 0; i < seg; ++i) {
            double a0 = 2 * kPi * i / seg, a1 = 2 * kPi * (i + 1) / seg, am = 0.5 * (a0 + a1);
            double hp = std::fmod(am * holes / (2 * kPi), 1.0);
            bool hole = std::fabs(hp - 0.5) < 0.17;
            auto P = [&](double r, double y, double a) { return Vec3{r * std::cos(a), y, r * std::sin(a)}; };
            double rm0 = hubR + (rim - hubR) * 0.35, rm1 = hubR + (rim - hubR) * 0.75;
            m.quad(P(rim - 0.02, lipY, a0), P(rim - 0.02, lipY, a1), P(rm1, faceY, a1), P(rm1, faceY, a0), metal, 0.45f, 0.5f);
            if (!hole) m.quad(P(rm1, faceY, a0), P(rm1, faceY, a1), P(rm0, faceY, a1), P(rm0, faceY, a0), metal, 0.45f, 0.5f);
            else m.quad(P(rm1, faceY - 0.06, a0), P(rm1, faceY - 0.06, a1), P(rm0, faceY - 0.06, a1), P(rm0, faceY - 0.06, a0), rgb(20, 20, 20), 0.8f, 0);
            m.quad(P(rm0, faceY, a0), P(rm0, faceY, a1), P(hubR, faceY + 0.01, a1), P(hubR, faceY + 0.01, a0), metal, 0.45f, 0.5f);
        }
    } else {
        // cast wheel: six twin spokes over a dark brake disc
        int spokes = 6;
        for (int i = 0; i < spokes; ++i) {
            double a = 2 * kPi * i / spokes;
            for (double off : {-0.11, 0.11}) {
                double aa = a + off;
                Vec3 d{std::cos(aa), 0, std::sin(aa)}, t{-std::sin(aa), 0, std::cos(aa)};
                Vec3 h0 = d * hubR + Vec3{0, faceY + 0.025, 0}, h1 = d * (rim - 0.02) + Vec3{0, lipY - 0.005, 0};
                double wh = 0.022, wr = 0.03;
                m.quad(h0 - t * wh, h1 - t * wr, h1 + t * wr, h0 + t * wh, metal, 0.22f, 0.9f);
                Vec3 back{0, -0.025, 0};
                m.quad(h0 + t * wh, h1 + t * wr, h1 + t * wr + back, h0 + t * wh + back, metal, 0.3f, 0.9f);
                m.quad(h0 - t * wh + back, h1 - t * wr + back, h1 - t * wr, h0 - t * wh, metal, 0.3f, 0.9f);
            }
        }
        m.cyl({0, -0.02, 0}, {0, 0.0, 0}, rim - 0.04, rim - 0.04, seg, rgb(70, 68, 66), 0.45f, 0.8f, true);   // brake disc
        m.box({0.0, -0.03, rim - 0.09}, {0.06, 0.03, 0.035}, rgb(60, 60, 62), 0.5f, 0.3f);                    // caliper
    }
    // hub with wheel nuts and centre cap
    m.cyl({0, faceY, 0}, {0, faceY + (st.truck ? 0.06 : 0.03), 0}, hubR, hubR * 0.92, hi ? 24 : 10, metal, 0.3f, 0.8f, true);
    int nuts = st.truck ? 10 : 6;
    for (int i = 0; i < nuts; ++i) {
        double a = 2 * kPi * i / nuts, r = hubR * 0.72;
        Vec3 c{r * std::cos(a), faceY + (st.truck ? 0.06 : 0.03), r * std::sin(a)};
        m.cyl(c, c + Vec3{0, 0.018, 0}, st.truck ? 0.014 : 0.009, st.truck ? 0.012 : 0.008, 6, rgb(150, 150, 152), 0.3f, 0.9f, true);
    }
    if (!st.truck) m.cyl({0, faceY + 0.03, 0}, {0, faceY + 0.042, 0}, hubR * 0.45, hubR * 0.35, 16, rgb(25, 25, 27), 0.3f, 0.3f, true);
}

}  // namespace

// ---------------------------------------------------------------- visual definition
struct VehicleVisual {
    struct Part { Mesh mesh{}; Texture2D albedo{}, mat{}; bool textured = false, skinned = true, cull = true, interior = false, cargo = false; };
    std::vector<Part> parts;
    struct WheelSet { Mesh mesh{}; bool dual = false; double width = 0.2; };
    std::vector<WheelSet> axleWheels;     // per axle
    Mesh steering{}, dial{}, needle{};
    bool hasSteering = false;
    Vec3 steerPos; double steerTilt = 0.4;
    Vec3 dialPos[2]; Vec3 dialNormal{-1, 0, 0};
    SkinInfo skin;
    std::vector<int> chassis;
    std::vector<Vec3> rest;
    Color paint{200, 200, 200, 255};
    float flake = 0, matte = 0;
    // traffic
    double tLength = 4.5, tWidth = 1.8, tHeight = 1.5;
    std::vector<std::pair<Vec3, double>> tWheels;   // (centre body coords, radius) for traffic
    Mesh tWheel{};
    double tWheelR = 0.3;
    // protected / tracked vehicles (vehicle_armour.inl)
    bool tracked = false, hasHatch = false;
    Mesh sprocket{}, idler{}, trackLink{}, hatchLid{};
    double linkPitch = 0.15;
    Vec3 hatchPos;
    ~VehicleVisual() {
        for (Mesh* m : {&sprocket, &idler, &trackLink, &hatchLid}) if (m->vertexCount) UnloadMesh(*m);
        for (auto& p : parts) { UnloadMesh(p.mesh); if (p.albedo.id) UnloadTexture(p.albedo); if (p.mat.id) UnloadTexture(p.mat); }
        for (auto& w : axleWheels) UnloadMesh(w.mesh);
        if (hasSteering) { UnloadMesh(steering); UnloadMesh(dial); UnloadMesh(needle); }
        if (tWheel.vertexCount) UnloadMesh(tWheel);
    }
};

struct VehicleArt::PedMesh { Mesh walk{}, down{}; ~PedMesh() { UnloadMesh(walk); UnloadMesh(down); } };
struct VehicleArt::HazardMesh {
    Mesh goat{}, cow{}, drum{}, pole{}, post{}, hole{}, water{};
    Mesh flood{};                                   // flood water around the camera (docs/SEASONS.md)
    double floodStage = -1; long long floodX = 0, floodY = 0; double floodRange = 0;
    ~HazardMesh() { for (Mesh* m : {&goat, &cow, &drum, &pole, &post, &hole, &water}) UnloadMesh(*m); if (flood.vertexCount) UnloadMesh(flood); }
};

namespace {

enum class Style { Pickup, Suv, Van, Bus, Truck, Sedan, Danfo, Armoured, Tractor, Flatbed };

Style styleFor(const ids::VehicleProfile& p) {
    std::string s = p.raw["render"].isObject() ? p.raw["render"].get("style", "") : std::string();
    if (s == "pickup") return Style::Pickup;
    if (s == "suv") return Style::Suv;
    if (s == "van") return Style::Van;
    if (s == "bus") return Style::Bus;
    if (s == "truck") return Style::Truck;
    if (s == "sedan") return Style::Sedan;
    if (s == "danfo") return Style::Danfo;
    if (s == "armoured" || p.tracks.enabled) return Style::Armoured;
    if (s == "tractor") return Style::Tractor;
    if (s == "flatbed") return Style::Flatbed;
    if (p.coupling.kingpin) return Style::Flatbed;
    if (p.coupling.fifthWheel) return Style::Tractor;
    const std::string& id = p.id;
    if (id.find("tata") != std::string::npos || p.length > 7.5) return Style::Truck;
    if (id.find("coaster") != std::string::npos || p.height > 2.4) return Style::Bus;
    if (id.find("hiace") != std::string::npos) return Style::Van;
    if (id.find("prado") != std::string::npos) return Style::Suv;
    if (id.find("hilux") != std::string::npos) return Style::Pickup;
    return p.sections.size() >= 3 ? Style::Pickup : Style::Suv;
}

Color paintFor(const ids::VehicleProfile& p, Style st, float& flake, float& matte) {
    flake = 0; matte = 0;
    if (p.raw["render"].isObject() && p.raw["render"]["colour"].isArray()) {
        const ids::Json& c = p.raw["render"]["colour"];
        flake = static_cast<float>(p.raw["render"].get("metallic", 0.0));
        matte = static_cast<float>(p.raw["render"].get("matte", 0.0));
        return rgb(static_cast<int>(c[0].num()), static_cast<int>(c[1].num()), static_cast<int>(c[2].num()));
    }
    switch (st) {
        case Style::Pickup: matte = 0.55f; return rgb(88, 98, 70);
        case Style::Suv: matte = 0.5f; return rgb(70, 80, 60);
        case Style::Van: return rgb(222, 222, 218);
        case Style::Bus: return rgb(224, 224, 220);
        case Style::Truck: return rgb(190, 45, 32);
        case Style::Tractor: return rgb(220, 222, 224);
        case Style::Flatbed: return rgb(56, 60, 68);
        default: return rgb(200, 200, 205);
    }
}

struct Dims {
    double L, W, H, x0, x1, wb, zf;
    double cabX0, cabX1, cabTop, frontTop, rearTop;
};

Dims dimsOf(const ids::VehicleProfile& p) {
    Dims d{};
    d.L = p.length; d.W = p.width; d.H = p.height; d.x0 = -p.length / 2; d.x1 = p.length / 2; d.wb = p.width / 2 - 0.012; d.zf = p.frameHeight;
    d.cabX0 = d.x0; d.cabX1 = d.x1; d.cabTop = p.height; d.frontTop = p.height; d.rearTop = p.height;
    if (!p.sections.empty()) {
        const auto* best = &p.sections[0];
        for (const auto& s : p.sections) if (s.top > best->top) best = &s;
        d.cabX0 = best->xFrom; d.cabX1 = best->xTo; d.cabTop = best->top;
        double fx = -1e9, rx = 1e9;
        for (const auto& s : p.sections) { if (s.xTo > fx) { fx = s.xTo; d.frontTop = s.top; } if (s.xFrom < rx) { rx = s.xFrom; d.rearTop = s.top; } }
    }
    return d;
}

std::vector<Arch> archesFor(const ids::VehicleProfile& p, bool truck) {
    std::vector<Arch> a;
    for (const auto& ax : p.axles) {
        double R = ax.tyre.radius, w = ax.tyre.width * (ax.tyre.dual ? 2.2 : 1.0);
        a.push_back({ax.x, R + 0.015, R + (truck ? 0.08 : 0.05), ax.track / 2 - w / 2 - 0.05});
    }
    return a;
}

void addArchLiners(MeshData& m, const Loft& L, const std::vector<Arch>& arches) {
    Color c = rgb(18, 18, 18);
    for (const auto& a : arches) {
        double zb = L.zb.at(a.x);
        double s0 = std::clamp((zb - 0.02 - a.zc) / a.r, -0.5, 0.95);
        double th0 = std::asin(s0), th1 = kPi - th0;
        double yo = L.wb.at(a.x) + 0.005;
        if (a.zc + a.r < zb) continue;
        for (int side : {-1, 1}) {
            int n = 24;
            for (int i = 0; i < n; ++i) {
                double t0 = th0 + (th1 - th0) * i / n, t1 = th0 + (th1 - th0) * (i + 1) / n;
                Vec3 p0{a.x + a.r * std::cos(t0), 0, a.zc + a.r * std::sin(t0)}, p1{a.x + a.r * std::cos(t1), 0, a.zc + a.r * std::sin(t1)};
                Vec3 o0 = p0, o1 = p1, i0 = p0, i1 = p1;
                o0.y = o1.y = side * yo; i0.y = i1.y = side * a.yIn;
                m.quad(o0, o1, i1, i0, c, 0.95f, 0);
                Vec3 ctr{a.x, side * a.yIn, a.zc + a.r * std::sin(th0)};
                m.tri(ctr, i0, i1, c, 0.95f, 0);
            }
        }
    }
}

// Exterior extras common to the trainee vehicles: mirrors and wipers.
void addMirrors(MeshData& m, const ids::VehicleProfile& p, bool big) {
    for (std::size_t i = 0; i < p.mirrors.size() && i < 2; ++i) {
        Vec3 mp = p.mirrors[i];
        double side = mp.y >= 0 ? 1 : -1;
        double hy = big ? 0.13 : 0.10, hz = big ? 0.2 : 0.075, hx = 0.045;
        Vec3 c{mp.x + hx + 0.015, mp.y, mp.z};
        m.box(c, {hx, hy, hz}, big ? rgb(22, 22, 22) : rgb(30, 30, 30, kPaint), 0.5f, 0);
        m.box({mp.x + 0.012, mp.y, mp.z}, {0.004, hy - 0.012, hz - 0.012}, rgb(150, 155, 160), 0.04f, 1.0f);   // glass
        double bodyY = side * (p.width / 2 - 0.05);
        Vec3 arm0{mp.x + 0.1, bodyY, mp.z - (big ? 0.25 : 0.06)}, arm1{c.x, mp.y - side * hy * 0.8, mp.z - (big ? 0.15 : 0.02)};
        m.cyl(arm0, arm1, big ? 0.015 : 0.03, big ? 0.015 : 0.025, 8, rgb(25, 25, 25), 0.5f, 0.2f, true);
        if (big) m.cyl({mp.x + 0.1, bodyY, mp.z + 0.22}, {c.x, mp.y - side * hy * 0.8, mp.z + 0.15}, 0.015, 0.015, 8, rgb(25, 25, 25), 0.5f, 0.2f, true);
    }
}

void addWipers(MeshData& m, double xBase, double zBase, double rake, double halfW, double len) {
    // two blades lying on the screen, parked along its lower edge
    for (double y0 : {halfW * 0.55, -halfW * 0.15}) {
        Vec3 a{xBase - 0.03, y0, zBase + 0.03}, b{xBase - 0.03 - 0.06 * rake, y0 - len, zBase + 0.06};
        m.cyl(a, b, 0.008, 0.008, 6, rgb(15, 15, 15), 0.6f, 0.1f, true);
    }
}

MeshData steeringMesh(double R, int spokes3) {
    // local: wheel in the y-z plane, column along -x (towards the dash)
    MeshData m;
    Color c = rgb(22, 22, 23);
    m.torus({0, 0, 0}, {1, 0, 0}, R, R * 0.085, 36, 8, c, 0.6f, 0);
    double ang[3] = {kPi / 2 * 0, kPi, -kPi / 2};
    for (int i = 0; i < spokes3; ++i) {
        double a = ang[i];
        Vec3 d{0, std::cos(a), std::sin(a)};
        m.cyl(Vec3{0.01, 0, 0} + d * 0.05, d * (R * 0.95), R * 0.07, R * 0.05, 8, c, 0.55f, 0, true);
    }
    m.cyl({0.0, 0, 0}, {0.03, 0, 0}, R * 0.3, R * 0.3, 18, c, 0.5f, 0, true);
    m.cyl({0.03, 0, 0}, {0.35, 0, 0}, 0.035, 0.04, 10, rgb(30, 30, 30), 0.6f, 0, true);   // column shroud
    return m;
}

#include "vehicle_armour.inl"

// Build everything for one profile.
void buildVisual(VehicleVisual& vis, const ids::VehicleProfile& prof, bool hi, bool interior) {
    Style st = styleFor(prof);
    vis.paint = paintFor(prof, st, vis.flake, vis.matte);
    Dims d = dimsOf(prof);
    bool tractor = st == Style::Tractor, flat = st == Style::Flatbed;
    bool truck = st == Style::Truck || tractor || flat;
    // ---- skin lattice from a freshly built (unspawned) copy of the vehicle: body coordinates
    {
        ids::Vehicle tmp(prof);
        tmp.build();
        const auto& ch = tmp.chassisNodes();
        vis.chassis = ch;
        vis.rest.clear();
        for (int i : ch) vis.rest.push_back(tmp.body().nodes[static_cast<std::size_t>(i)].pos);
        int nst = static_cast<int>(ch.size() / 4);
        vis.skin.xs.clear(); vis.skin.zt.clear();
        for (int s = 0; s < nst; ++s) { vis.skin.xs.push_back(vis.rest[static_cast<std::size_t>(s * 4)].x); vis.skin.zt.push_back(vis.rest[static_cast<std::size_t>(s * 4 + 2)].z); }
        if (nst > 0) { vis.skin.zb = vis.rest[0].z; vis.skin.halfW = std::fabs(vis.rest[0].y); }
        if (nst > 24) vis.skin.xs.clear();   // shader holds 24 stations
    }
    if (st == Style::Armoured) { buildArmouredVisual(vis, prof, hi); return; }
    auto arches = archesFor(prof, truck);
    MeshData extras, inner;
    const Vec3 eye = prof.driverEye;
    double steerR = 0.19, steerTilt = 25.0;

    auto addShell = [&](const Loft& L, const Look& lk, const std::vector<Arch>& ar, int texW) {
        ShellOut so = buildShell(L, lk, ar, hi, true, texW, hi ? 512 : 256);
        vis.skin.apply(so.mesh);
        VehicleVisual::Part p;
        p.mesh = so.mesh.upload(); p.albedo = so.albedo; p.mat = so.mat; p.textured = true; p.cull = true;
        vis.parts.push_back(p);
        addArchLiners(extras, L, ar);
    };
    int texW = hi ? (d.L > 6 ? 2048 : 1024) : 256;
    double zbase = std::max(0.30, d.zf * 0.82);
    Loft L; Look lk;
    L.x0 = d.x0; L.x1 = d.x1; lk.x0 = d.x0; lk.x1 = d.x1;
    double ix0 = d.x0, ix1 = d.x1;   // interior span
    double dashX = 0, wsBaseZ = 1.0;

    if (st == Style::Pickup || st == Style::Suv || st == Style::Sedan) {
        bool pickup = st == Style::Pickup, sedan = st == Style::Sedan;
        double hood = d.frontTop, roof = d.cabTop;
        double cx0 = pickup ? d.cabX0 : d.x0, cx1 = pickup ? d.cabX1 : d.cabX1;
        if (sedan) { hood = 0.92; roof = d.H; cx1 = d.x1 - 1.3; }
        double belt = pickup ? std::max(hood + 0.03, d.rearTop - 0.04) : hood + 0.04;
        if (sedan) belt = 0.95;
        double nose = hood - (sedan ? 0.16 : 0.12);
        double wsBase = cx1, wsTop = cx1 - (roof - belt) * (sedan ? 1.6 : (pickup ? 1.45 : 1.45));
        if (prof.mirrors.size() > 2) wsTop = std::max(wsTop, prof.mirrors[2].x + 0.06);
        double zb = sedan ? 0.28 : zbase;
        L.rF = sedan ? 0.38 : 0.32; L.rR = pickup ? 0.08 : (sedan ? 0.3 : 0.16);
        L.zb.add(d.x0, zb + 0.05).add(d.x0 + 0.5, zb).add(d.x1 - 0.5, zb).add(d.x1, zb - 0.03);
        L.wb.add(0, d.wb);
        L.rb = 0.07; L.rr = sedan ? 0.1 : 0.1; L.crown = 0.03;
        // top / belt / roof-width along x
        L.top.add(d.x1, nose).add(d.x1 - 0.06, nose + 0.05).add(d.x1 - 0.22, hood - 0.04).add(wsBase + 0.06, hood).add(wsBase, belt + 0.005)
            .add(wsTop, roof - 0.03).add(wsTop - 0.12, roof);
        L.belt.add(d.x1, nose).add(d.x1 - 0.06, nose + 0.05).add(d.x1 - 0.22, hood - 0.04).add(wsBase + 0.06, hood).add(wsBase, belt);
        L.wt.add(d.x1, d.wb - 0.08).add(wsBase + 0.05, d.wb - 0.08).add(wsBase, d.wb - 0.1).add(wsTop, d.wb - 0.15);
        double rwTop = 0, rwBase = 0;
        if (pickup) {
            double bedTop = d.rearTop;
            rwBase = cx0 + 0.01; rwTop = cx0 + 0.13;
            L.top.add(rwTop + 0.1, roof).add(rwTop, roof - 0.02).add(rwBase, std::max(belt, bedTop) + 0.01).add(cx0 - 0.005, bedTop).add(d.x0 + 0.02, bedTop).add(d.x0, bedTop - 0.02);
            L.belt.add(rwBase + 0.02, belt).add(rwBase, std::max(belt, bedTop)).add(cx0 - 0.005, bedTop).add(d.x0, bedTop - 0.02);
            L.wt.add(rwTop, d.wb - 0.15).add(cx0 - 0.005, d.wb - 0.02).add(d.x0, d.wb - 0.02);
            double floorZ = zb + 0.42;
            L.bed.add(d.x0 + 0.05, 0).add(d.x0 + 0.07, bedTop - floorZ).add(cx0 - 0.1, bedTop - floorZ).add(cx0 - 0.08, 0);
            ix0 = cx0 + 0.04;
        } else if (sedan) {
            double rwT = d.x0 + 1.55, rwB = d.x0 + 0.95, trunk = 1.0;
            rwBase = rwB; rwTop = rwT;
            L.top.add(rwT + 0.1, roof).add(rwT, roof - 0.03).add(rwB, trunk + 0.02).add(d.x0 + 0.15, trunk).add(d.x0, trunk - 0.12);
            L.belt.add(rwB + 0.02, belt).add(rwB, trunk).add(d.x0 + 0.15, trunk).add(d.x0, trunk - 0.12);
            L.wt.add(rwT, d.wb - 0.15).add(rwB, d.wb - 0.08).add(d.x0, d.wb - 0.1);
            L.bed.add(0, 0);
        } else {   // SUV: near-vertical tailgate glass
            rwBase = d.x0 + 0.1; rwTop = d.x0 + 0.3;
            L.top.add(rwTop + 0.1, roof).add(rwTop, roof - 0.02).add(rwBase, belt + 0.03).add(d.x0 + 0.03, belt).add(d.x0, belt - 0.03);
            L.belt.add(rwBase + 0.02, belt).add(rwBase, belt + 0.01).add(d.x0, belt - 0.03);
            L.wt.add(rwTop, d.wb - 0.14).add(d.x0, d.wb - 0.1);
            L.bed.add(0, 0);
            ix0 = d.x0 + 0.25;
        }
        lk.roof = roof; lk.belt = belt;
        lk.wsRamp = true; lk.wsBase = wsBase; lk.wsTop = wsTop;
        lk.rwRamp = true; lk.rwBase = rwBase; lk.rwTop = rwTop;
        double B = pickup ? 0.5 * (wsTop + cx0) + 0.12 : (sedan ? -0.2 : wsTop - 1.0);
        if (pickup) {
            lk.windows = {{cx0 + 0.13, B - 0.04, 0}, {B + 0.05, wsBase, 0}};
            lk.seams = {{wsBase + 0.05, belt, 0}, {B, belt, 0}, {cx0 + 0.03, belt, 0}};
            lk.handles = {{B - 0.12, belt - 0.07, 0}, {cx0 + 0.16, belt - 0.07, 0}};
            lk.tail = {0.84, 1.0, d.rearTop - 0.5, d.rearTop - 0.06};
            lk.rplate = {0, 0.19, zb + 0.32, zb + 0.46};
            lk.bumperR = zb + 0.22; lk.bumperRCol = rgb(165, 168, 172);
            lk.sill = 0.06;
        } else if (sedan) {
            lk.windows = {{rwBase, B - 0.04, 0}, {B + 0.05, wsBase, 0}};
            lk.seams = {{wsBase + 0.03, belt, 0}, {B, belt, 0}, {d.x0 + 1.25, belt, 0}};
            lk.handles = {{B - 0.12, belt - 0.07, 0}, {d.x0 + 1.4, belt - 0.07, 0}};
            lk.tail = {0.6, 0.98, trunkTail(zb), 0.98};
            lk.rplate = {0, 0.2, zb + 0.28, zb + 0.42};
            lk.bumperR = zb + 0.25; lk.bumperRPaint = true;
            lk.blackPillars = true;
        } else {
            double C = d.x0 + 0.95;
            lk.windows = {{rwTop + 0.08, C - 0.05, 0}, {C + 0.05, B - 0.04, 0}, {B + 0.05, wsBase, 0}};
            lk.seams = {{wsBase + 0.05, belt, 0}, {B, belt, 0}, {C, belt, 0}};
            lk.handles = {{B - 0.12, belt - 0.07, 0}, {C + 0.12, belt - 0.07, 0}};
            lk.tail = {0.78, 1.0, belt - 0.24, belt + 0.02};
            lk.rplate = {0, 0.19, zb + 0.36, zb + 0.5};
            lk.bumperR = zb + 0.25; lk.bumperRCol = rgb(38, 38, 40);
            lk.sill = 0.08;
        }
        lk.frontZone = L.rF * 0.92; lk.rearZone = L.rR + 0.02;
        lk.head = {0.5, 0.97, nose - 0.17, nose - 0.01};
        lk.ind = {0.84, 0.99, nose - 0.23, nose - 0.17};
        lk.grille = {0.0, 0.47, nose - 0.32, nose - 0.02};
        lk.plate = {0, 0.19, zb + 0.13, zb + 0.27};
        lk.fog = {0.62, 0.78, zb + 0.11, zb + 0.19};
        lk.bumperF = zb + 0.32; lk.bumperFCol = pickup ? rgb(160, 163, 167) : rgb(38, 38, 40); lk.bumperFPaint = sedan;
        lk.hoodSeam = true; lk.hoodX = wsBase + 0.05;
        if (sedan) lk.dust = 0.25;
        addShell(L, lk, arches, texW);
        ix1 = wsBase + 0.2;
        dashX = wsBase;
        wsBaseZ = belt;
        if (hi) addWipers(extras, wsBase, belt, 1.0, d.wb - 0.1, d.wb * 0.85);
    } else if (st == Style::Van || st == Style::Danfo) {
        double hood = d.frontTop < d.H - 0.3 ? d.frontTop : 1.12;
        double wsBase = d.cabX1 < d.x1 - 0.05 ? d.cabX1 : d.x1 - 0.35;
        double belt = hood + 0.04, roof = d.H, nose = hood - 0.06;
        double wsTop = wsBase - (roof - belt) * 0.72;
        if (prof.mirrors.size() > 2) wsTop = std::max(wsTop, prof.mirrors[2].x + 0.06);
        double zb = std::max(0.3, zbase - 0.05);
        L.rF = 0.24; L.rR = 0.1; L.rb = 0.07; L.rr = 0.12; L.crown = 0.03;
        L.zb.add(d.x0, zb + 0.04).add(d.x0 + 0.4, zb).add(d.x1, zb - 0.03);
        L.wb.add(0, d.wb);
        L.top.add(d.x1, nose).add(d.x1 - 0.05, nose + 0.04).add(wsBase + 0.04, hood).add(wsBase, belt + 0.005).add(wsTop, roof - 0.03).add(wsTop - 0.15, roof)
            .add(d.x0 + 0.1, roof).add(d.x0 + 0.02, roof - 0.04).add(d.x0, roof - 0.08);
        L.belt.add(d.x1, nose).add(d.x1 - 0.05, nose + 0.04).add(wsBase + 0.04, hood).add(wsBase, belt).add(d.x0, belt);
        L.wt.add(d.x1, d.wb - 0.07).add(wsBase, d.wb - 0.08).add(wsTop, d.wb - 0.1).add(d.x0, d.wb - 0.1);
        L.bed.add(0, 0);
        lk.roof = roof; lk.belt = belt;
        lk.wsRamp = true; lk.wsBase = wsBase; lk.wsTop = wsTop;
        lk.rGlass = true; lk.rg = {0, 0.84, belt + 0.06, roof - 0.14};
        double fd = std::max(eye.x - 0.25, wsTop - 0.2);   // front door rear edge
        lk.windows.push_back({fd + 0.06, wsBase, 0});
        double a = d.x0 + 0.22, b = fd - 0.08;
        int n = std::max(1, static_cast<int>(std::round((b - a) / 0.8)));
        for (int i = 0; i < n; ++i) lk.windows.push_back({a + (b - a) * i / n + (i ? 0.04 : 0), a + (b - a) * (i + 1) / n - 0.04, 0});
        lk.seams = {{wsBase + 0.04, belt, 0}, {fd, belt, 0}, {fd - 0.05, belt, -1}, {fd - 1.05, belt, -1}};
        lk.handles = {{fd - 0.12, belt - 0.08, 0}, {fd - 0.95, belt - 0.08, -1}};
        lk.frontZone = L.rF * 0.92; lk.rearZone = L.rR + 0.03;
        lk.head = {0.52, 0.97, nose - 0.2, nose - 0.04};
        lk.ind = {0.84, 0.99, nose - 0.26, nose - 0.2};
        lk.grille = {0.0, 0.48, nose - 0.36, nose - 0.04};
        lk.plate = {0, 0.19, zb + 0.13, zb + 0.27};
        lk.bumperF = zb + 0.3; lk.bumperFCol = rgb(150, 150, 150); lk.bumperFPaint = true;
        lk.tail = {0.84, 1.0, zb + 0.35, belt - 0.02};
        lk.rplate = {0, 0.19, zb + 0.32, zb + 0.46};
        lk.bumperR = zb + 0.22; lk.bumperRPaint = true;
        lk.blackPillars = true;
        if (st == Style::Danfo) { lk.stripe = true; lk.s0 = belt - 0.2; lk.s1 = belt - 0.12; lk.stripeCol = rgb(20, 20, 20); }
        addShell(L, lk, arches, texW);
        ix0 = d.x0 + 0.08; ix1 = wsBase + 0.12;
        dashX = wsBase; wsBaseZ = belt;
        if (hi) addWipers(extras, wsBase, belt, 0.7, d.wb - 0.1, d.wb * 0.85);
    } else if (st == Style::Bus) {
        double roof = d.H, belt = std::max(1.2, d.zf + 0.7);
        double zb = std::max(0.35, zbase - 0.05);
        L.rF = 0.3; L.rR = 0.18; L.rb = 0.06; L.rr = 0.2; L.crown = 0.06; L.inset = 0.02;
        L.zb.add(d.x0, zb + 0.08).add(d.x0 + 0.6, zb).add(d.x1, zb);
        L.wb.add(0, d.wb);
        L.top.add(d.x1, roof - 0.25).add(d.x1 - 0.06, roof - 0.12).add(d.x1 - 0.3, roof - 0.015).add(d.x1 - 0.5, roof).add(d.x0 + 0.25, roof).add(d.x0 + 0.04, roof - 0.06).add(d.x0, roof - 0.14);
        L.belt.add(0, belt);
        L.wt.add(0, d.wb - 0.05);
        L.bed.add(0, 0);
        lk.roof = roof; lk.belt = belt;
        lk.fGlass = true; lk.fg = {0, 0.9, belt - 0.18, roof - 0.2};
        lk.rGlass = true; lk.rg = {0, 0.82, belt + 0.1, roof - 0.16};
        double door0 = d.x1 - 1.1, door1 = d.x1 - 0.32;
        lk.windows.push_back({eye.x - 0.55, d.x1 - 0.3, 1});                     // driver's window
        lk.windows.push_back({door0 + 0.05, door1 - 0.05, -1});                  // entry door glass
        double a = d.x0 + 0.3, b = d.x1 - 1.18;
        int n = std::max(1, static_cast<int>(std::round((b - a) / 0.95)));
        for (int i = 0; i < n; ++i) lk.windows.push_back({a + (b - a) * i / n + (i ? 0.045 : 0), a + (b - a) * (i + 1) / n - 0.045, 0});
        lk.windows.push_back({b + 0.05, eye.x - 0.6, 1});
        lk.seams = {{door0, roof, -1}, {door1, roof, -1}, {eye.x - 0.6, belt, 1}, {d.x1 - 0.3, belt, 1}};
        lk.handles = {{door0 + 0.1, belt - 0.1, -1}};
        lk.frontZone = L.rF * 0.95; lk.rearZone = L.rR + 0.02;
        lk.head = {0.55, 0.96, zb + 0.28, zb + 0.44};
        lk.ind = {0.85, 0.98, zb + 0.46, zb + 0.53};
        lk.grille = {0.0, 0.46, zb + 0.22, zb + 0.5};
        lk.plate = {0, 0.19, zb + 0.06, zb + 0.2};
        lk.bumperF = zb + 0.2; lk.bumperFCol = rgb(60, 62, 65);
        lk.tail = {0.84, 1.0, zb + 0.2, zb + 0.75};
        lk.rplate = {0, 0.19, zb + 0.25, zb + 0.39};
        lk.bumperR = zb + 0.18; lk.bumperRCol = rgb(60, 62, 65);
        lk.blackPillars = true;
        lk.stripe = true; lk.s0 = belt - 0.2; lk.s1 = belt - 0.12; lk.stripeCol = rgb(40, 70, 120);
        lk.dust = 0.3;
        addShell(L, lk, arches, texW);
        ix0 = d.x0 + 0.1; ix1 = d.x1 - 0.06;
        dashX = d.x1 - 0.1; wsBaseZ = belt - 0.05;
        steerR = 0.22; steerTilt = 55;
        if (hi) {
            for (double y0 : {d.wb * 0.5, -d.wb * 0.05})
                extras.cyl({d.x1 + 0.005, y0, belt - 0.14}, {d.x1 + 0.005, y0 - d.wb * 0.75, belt - 0.12}, 0.009, 0.009, 6, rgb(15, 15, 15), 0.6f, 0.1f, true);
        }
    } else if (flat) {   // semi-trailer: flat deck on a ladder frame, landing legs, optional ISO container
        const auto& cp = prof.coupling;
        double deck0 = std::max(cp.kingpinHeight + 0.05, d.zf + 0.05), deck1 = deck0 + 0.18;
        Color frame = rgb(vis.paint.r, vis.paint.g, vis.paint.b, kPaint), blk = rgb(20, 20, 21), wood = rgb(92, 70, 48), steel = rgb(110, 112, 116);
        double xm = 0.5 * (d.x0 + d.x1), hl = 0.5 * (d.x1 - d.x0);
        extras.box({xm, 0, 0.5 * (deck0 + deck1)}, {hl, d.wb, 0.5 * (deck1 - deck0)}, frame, 0.55f, 0.3f);          // deck side rails
        extras.box({xm, 0, deck1 + 0.004}, {hl - 0.05, d.wb - 0.06, 0.006}, wood, 0.9f, 0);                         // deck boards
        double railTop = deck0, railBot = deck0 - 0.45;
        for (int sy : {-1, 1}) {
            // I-beam main rails, deeper in the middle (gooseneck-free straight frame)
            extras.box({xm - 0.4, sy * 0.5, railTop - 0.2}, {hl - 0.6, 0.06, 0.2}, blk, 0.6f, 0.2f);
            extras.box({xm - 0.4, sy * 0.5, railBot + 0.02}, {hl - 0.6, 0.1, 0.02}, blk, 0.6f, 0.2f);
            // container twist-locks and stake pockets
            for (double tx : {d.x1 - 0.3, d.x0 + 0.3}) extras.box({tx, sy * (d.wb - 0.08), deck1 + 0.03}, {0.06, 0.06, 0.03}, rgb(200, 160, 30), 0.5f, 0.4f);
            for (double tx = d.x0 + 0.5; tx < d.x1 - 0.3; tx += 1.0) extras.box({tx, sy * (d.wb + 0.005), deck0 + 0.05}, {0.05, 0.01, 0.06}, steel, 0.5f, 0.6f);
            // landing leg (outer tube, inner leg and sand shoe)
            double ly = sy * cp.legsTrack / 2;
            extras.box({cp.legsX, ly, deck0 - 0.42}, {0.075, 0.075, 0.38}, blk, 0.6f, 0.3f);
            extras.box({cp.legsX, ly, 0.45}, {0.055, 0.055, 0.38}, steel, 0.5f, 0.6f);
            extras.box({cp.legsX, ly, 0.06}, {0.16, 0.14, 0.03}, blk, 0.7f, 0.2f);
            // mud flaps and side under-run guard
            double rx = prof.axles.back().x;
            extras.box({rx - 0.75, sy * (d.wb - 0.2), 0.72}, {0.008, 0.28, 0.42}, blk, 0.8f, 0);
            extras.box({0.5 * (cp.legsX + prof.axles.front().x) - 0.1, sy * (d.wb - 0.05), deck0 - 0.42}, {0.5 * (cp.legsX - prof.axles.front().x) - 0.6, 0.02, 0.05}, rgb(200, 200, 200), 0.5f, 0.5f);
        }
        extras.cyl({cp.legsX, -cp.legsTrack / 2, deck0 - 0.5}, {cp.legsX, cp.legsTrack / 2, deck0 - 0.5}, 0.03, 0.03, 8, blk, 0.6f, 0.3f, true);   // cross shaft
        extras.box({cp.legsX, -(cp.legsTrack / 2 + 0.12), deck0 - 0.3}, {0.04, 0.05, 0.08}, blk, 0.6f, 0.3f);                                   // crank gearbox
        for (double cx = d.x0 + 0.8; cx < d.x1 - 0.5; cx += 1.4) extras.box({cx, 0, railTop - 0.1}, {0.04, 0.48, 0.08}, blk, 0.6f, 0.2f);          // cross members
        // kingpin plate (upper coupler) and the kingpin itself
        extras.box({cp.kingpinX - 0.2, 0, cp.kingpinHeight + 0.02}, {0.9, 0.95, 0.02}, steel, 0.5f, 0.6f);
        extras.cyl({cp.kingpinX, 0, cp.kingpinHeight}, {cp.kingpinX, 0, cp.kingpinHeight - 0.08}, 0.045, 0.045, 12, steel, 0.3f, 0.9f, true);
        // rear: lamp bar, under-run bar, air/electrical connectors at the front
        extras.box({d.x0 + 0.02, 0, deck0 - 0.15}, {0.03, d.wb - 0.05, 0.08}, rgb(30, 30, 32), 0.6f, 0.2f);
        for (int sy : {-1, 1}) extras.box({d.x0 - 0.005, sy * (d.wb - 0.25), deck0 - 0.15}, {0.01, 0.16, 0.05}, rgb(170, 18, 16, kBrakeLamp), 0.2f, 0);
        extras.box({d.x0 + 0.25, 0, 0.62}, {0.05, d.wb - 0.2, 0.06}, rgb(200, 160, 30), 0.5f, 0.3f);
        for (int k = 0; k < 3; ++k) extras.cyl({d.x1, -0.35 + 0.18 * k, deck0 - 0.1}, {d.x1 + 0.03, -0.35 + 0.18 * k, deck0 - 0.1}, 0.035, 0.035, 10,
                                             k == 0 ? rgb(190, 30, 30) : (k == 1 ? rgb(40, 60, 160) : rgb(30, 30, 30)), 0.5f, 0.3f, true);
        // side marker lamps
        for (double tx = d.x0 + 1.0; tx < d.x1 - 0.5; tx += 3.0) for (int sy : {-1, 1}) extras.box({tx, sy * (d.wb + 0.01), deck0 - 0.05}, {0.04, 0.01, 0.025}, rgb(230, 130, 20), 0.3f, 0);
        // ISO container (drawn while the trailer carries a payload)
        const ids::Json& rr = prof.raw["render"];
        if (!rr.isObject() || rr.get("container", true)) {
            Color cc = rgb(160, 40, 30);
            if (rr.isObject() && rr["container_colour"].isArray()) cc = rgb(static_cast<int>(rr["container_colour"][0].num()), static_cast<int>(rr["container_colour"][1].num()), static_cast<int>(rr["container_colour"][2].num()));
            MeshData cm;
            double clen = std::min(12.19, d.L - 0.05) / 2, cw = 1.22, ch = 1.295, cz = deck1 + 0.012 + ch;
            cm.box({xm, 0, cz}, {clen, cw, ch}, cc, 0.7f, 0.2f);
            int ribs = static_cast<int>(clen * 2 / 0.28);
            Color rib = rgb(cc.r * 8 / 10, cc.g * 8 / 10, cc.b * 8 / 10);
            for (int i = 1; i < ribs; ++i) for (int sy : {-1, 1}) cm.box({xm - clen + i * 2 * clen / ribs, sy * (cw + 0.01), cz}, {0.04, 0.012, ch - 0.06}, rib, 0.75f, 0.2f);
            for (double ex : {xm - clen, xm + clen}) for (int sy : {-1, 1}) cm.box({ex - (ex < xm ? -0.06 : 0.06), sy * (cw - 0.06), cz}, {0.07, 0.07, ch + 0.004}, rib, 0.6f, 0.3f);   // corner posts
            for (int sy : {-1, 1}) cm.box({xm - clen - 0.006, sy * 0.3, cz}, {0.006, 0.02, ch - 0.1}, rgb(150, 150, 150), 0.4f, 0.8f);   // door bars
            vis.skin.apply(cm);
            VehicleVisual::Part cpart; cpart.mesh = cm.upload(); cpart.cull = false; cpart.cargo = true; vis.parts.push_back(cpart);
        }
        steerR = 0;
    } else {   // Truck: forward-control cab + drop-side cargo body on a ladder frame (or a tractor with a fifth wheel)
        double cab0 = d.cabX0, roof = d.cabTop, belt = std::max(1.75, roof - 0.9);
        double zb = std::max(0.7, d.zf - 0.13);
        Loft C; Look ck;
        C.x0 = cab0; C.x1 = d.x1; C.rF = 0.16; C.rR = 0.05; C.rb = 0.05; C.rr = 0.12; C.crown = 0.04; C.inset = 0.02;
        C.zb.add(0, zb);
        C.wb.add(0, d.wb - 0.03);
        C.top.add(d.x1, roof - 0.16).add(d.x1 - 0.05, roof - 0.07).add(d.x1 - 0.25, roof).add(cab0, roof);
        C.belt.add(0, belt);
        C.wt.add(0, d.wb - 0.1);
        C.bed.add(0, 0);
        ck.x0 = cab0; ck.x1 = d.x1; ck.roof = roof; ck.belt = belt;
        ck.fGlass = true; ck.fg = {0, 0.88, belt - 0.05, roof - 0.2};
        ck.rGlass = true; ck.rg = {0, 0.4, belt + 0.12, roof - 0.3};
        ck.windows = {{cab0 + 0.5, d.x1 - 0.22, 0}};
        ck.seams = {{cab0 + 0.4, roof, 0}, {d.x1 - 0.14, roof, 0}};
        ck.handles = {{cab0 + 0.55, belt - 0.12, 0}};
        ck.frontZone = C.rF * 0.95; ck.rearZone = C.rR + 0.02;
        ck.head = {0.6, 0.95, zb + 0.12, zb + 0.3};
        ck.ind = {0.6, 0.95, zb + 0.32, zb + 0.39};
        ck.grille = {0.0, 0.5, zb + 0.42, belt - 0.12};
        ck.plate = {0, 0.19, zb + 0.02, zb + 0.13};
        ck.bumperF = 0; ck.blackPillars = false; ck.dust = 0.4;
        std::vector<Arch> cabArches;
        for (const auto& a : arches) if (a.x > cab0) cabArches.push_back(a);
        addShell(C, ck, cabArches, hi ? 1024 : 256);
        // cargo body
        Loft G; Look gk;
        double gz = d.zf + 0.28, gTop = d.rearTop, g1 = cab0 - 0.12;
        if (tractor) gz = prof.coupling.fifthWheelHeight - 0.12;
        if (!tractor) {
        G.x0 = d.x0; G.x1 = g1; G.rF = 0.03; G.rR = 0.03; G.rb = 0.02; G.rr = 0.02; G.crown = 0; G.inset = 0.0; G.tuck = 0;
        G.zb.add(0, gz); G.wb.add(0, d.wb); G.wt.add(0, d.wb); G.top.add(0, gTop); G.belt.add(0, gTop);
        G.bed.add(d.x0 + 0.04, 0).add(d.x0 + 0.06, gTop - gz - 0.1).add(g1 - 0.06, gTop - gz - 0.1).add(g1 - 0.04, 0);
        gk.x0 = d.x0; gk.x1 = g1; gk.cargo = true; gk.rearZone = 0.05; gk.frontZone = 0.05;
        gk.tail = {0.72, 0.95, gz + 0.02, gz + 0.16};
        addShell(G, gk, {}, texW);
        } else {
            // fifth wheel: mounting plate, tilting top plate with the throat towards the rear, release handle
            const auto& cp = prof.coupling;
            Color grease = rgb(28, 28, 30), steel = rgb(120, 122, 126);
            double fz = cp.fifthWheelHeight;
            extras.box({cp.fifthWheelX, 0, fz - 0.14}, {0.45, 0.5, 0.06}, rgb(30, 30, 32), 0.6f, 0.2f);
            extras.cyl({cp.fifthWheelX, 0, fz - 0.06}, {cp.fifthWheelX, 0, fz}, 0.45, 0.45, hi ? 28 : 12, grease, 0.25f, 0.5f, true);
            for (int sy : {-1, 1}) extras.box({cp.fifthWheelX - 0.38, sy * 0.13, fz - 0.025}, {0.12, 0.08, 0.03}, grease, 0.25f, 0.5f);   // ramps either side of the throat
            extras.box({cp.fifthWheelX - 0.42, 0, fz - 0.03}, {0.1, 0.05, 0.028}, rgb(10, 10, 10), 0.9f, 0);                               // throat
            extras.cyl({cp.fifthWheelX, -0.45, fz - 0.07}, {cp.fifthWheelX - 0.05, -(d.wb - 0.05), fz - 0.1}, 0.012, 0.012, 6, rgb(200, 30, 30), 0.4f, 0.3f, true);
            // catwalk behind the cab with the air and electrical lines (red emergency, blue service, black electrical)
            extras.box({cab0 - 0.35, 0, d.zf + 0.22}, {0.25, d.wb - 0.35, 0.015}, steel, 0.5f, 0.6f);
            for (int k = 0; k < 3; ++k) {
                Color lc = k == 0 ? rgb(190, 30, 30) : (k == 1 ? rgb(40, 60, 160) : rgb(30, 30, 30));
                double y = -0.3 + 0.2 * k;
                extras.cyl({cab0 - 0.12, y, roof - 0.9}, {cab0 - 0.6, y + 0.05, d.zf + 0.4}, 0.018, 0.018, 6, lc, 0.5f, 0.1f, true);
            }
            // rear mudguards over the drive axle and a frame end lamp bar
            double rx = prof.axles.back().x, R = prof.axles.back().tyre.radius;
            for (int sy : {-1, 1}) extras.box({rx, sy * (d.wb - 0.25), R * 2 + 0.08}, {R + 0.12, 0.3, 0.012}, rgb(20, 20, 21), 0.7f, 0);
            for (int sy : {-1, 1}) extras.box({d.x0 + 0.03, sy * 0.55, d.zf - 0.05}, {0.02, 0.1, 0.04}, rgb(170, 18, 16, kBrakeLamp), 0.2f, 0);
        }
        // chassis, tank, bumper, steps, mud flaps, exhaust
        Color blk = rgb(20, 20, 21);
        extras.box({(d.x0 + d.x1) / 2 - 0.1, 0.43, d.zf}, {(d.x1 - d.x0) / 2 - 0.25, 0.04, 0.14}, blk, 0.6f, 0.2f);
        extras.box({(d.x0 + d.x1) / 2 - 0.1, -0.43, d.zf}, {(d.x1 - d.x0) / 2 - 0.25, 0.04, 0.14}, blk, 0.6f, 0.2f);
        extras.box({(d.x0 + g1) / 2, 0, gz - 0.06}, {(g1 - d.x0) / 2 - 0.05, d.wb - 0.05, 0.05}, rgb(30, 30, 32), 0.6f, 0.2f);
        double tank = 0.5 * (cab0 + prof.axles.back().x);
        extras.cyl({tank - 0.5, d.wb - 0.3, d.zf - 0.25}, {tank + 0.5, d.wb - 0.3, d.zf - 0.25}, 0.26, 0.26, hi ? 24 : 10, rgb(170, 172, 176), 0.3f, 0.9f, true);
        extras.box({tank, -(d.wb - 0.3), d.zf - 0.25}, {0.3, 0.22, 0.2}, blk, 0.6f, 0.1f);
        extras.box({d.x1 - 0.08, 0, zb - 0.12}, {0.12, d.wb - 0.02, 0.16}, rgb(45, 47, 50), 0.5f, 0.3f);
        for (int s : {-1, 1}) {
            extras.box({cab0 + 0.85, s * (d.wb - 0.12), zb - 0.25}, {0.22, 0.12, 0.02}, rgb(60, 62, 65), 0.5f, 0.7f);
            double rx = prof.axles.back().x;
            extras.box({rx - 0.75, s * (d.wb - 0.25), 0.75}, {0.008, 0.28, 0.42}, blk, 0.8f, 0);
            if (!tractor) extras.box({rx, s * (d.wb - 0.25), gz - 0.12}, {0.62, 0.3, 0.012}, blk, 0.7f, 0);
        }
        if (!tractor) extras.box({d.x0 + 0.15, 0, 0.75}, {0.05, d.wb - 0.15, 0.07}, rgb(200, 160, 30), 0.5f, 0.3f);   // underrun bar
        extras.cyl({cab0 - 0.1, -(d.wb - 0.35), d.zf}, {cab0 - 0.1, -(d.wb - 0.35), roof - 0.2}, 0.05, 0.05, 10, rgb(60, 60, 62), 0.4f, 0.8f, true);
        lk = ck; L = C;
        ix0 = cab0 + 0.05; ix1 = d.x1 - 0.06;
        dashX = d.x1 - 0.12; wsBaseZ = belt + 0.03;
        steerR = 0.24; steerTilt = 52;
    }
    if (flat) {}
    else if (st != Style::Bus && !truck) addMirrors(extras, prof, false);
    else addMirrors(extras, prof, true);
    if (st == Style::Suv) {   // spare wheel on the tailgate
        double R = prof.axles.back().tyre.radius, w = prof.axles.back().tyre.width;
        MeshData sp;
        buildWheel(sp, R, w, WheelStyle{}, hi);
        // rotate: local +y (outer face) -> body -x
        for (std::size_t i = 0; i < sp.count(); ++i) {
            Vec3 p{sp.pos[i * 3], sp.pos[i * 3 + 1], sp.pos[i * 3 + 2]}, n{sp.nrm[i * 3], sp.nrm[i * 3 + 1], sp.nrm[i * 3 + 2]};
            Vec3 q{-p.y + d.x0 - w * 0.5 - 0.02, p.x, p.z + zbase + 0.62}, m{-n.y, n.x, n.z};
            sp.pos[i * 3] = static_cast<float>(q.x); sp.pos[i * 3 + 1] = static_cast<float>(q.y); sp.pos[i * 3 + 2] = static_cast<float>(q.z);
            sp.nrm[i * 3] = static_cast<float>(m.x); sp.nrm[i * 3 + 1] = static_cast<float>(m.y); sp.nrm[i * 3 + 2] = static_cast<float>(m.z);
        }
        extras.append(sp);
    }
    if (extras.count()) {
        vis.skin.apply(extras);
        VehicleVisual::Part p; p.mesh = extras.upload(); p.cull = false; vis.parts.push_back(p);
    }
    // ---- interior
    if (interior && !flat) {
        buildInnerShell(inner, L, lk, ix0, ix1);
        double yw = d.wb - 0.07;
        Color dash = rgb(40, 40, 42), dark = rgb(26, 26, 27), seat = rgb(48, 46, 44);
        double dz = wsBaseZ + 0.02;
        bool bigCab = st == Style::Bus || truck;
        double dx1 = dashX - 0.02, dx0 = std::max(eye.x + (bigCab ? 0.62 : 0.56), dashX - 0.65);
        dx0 = std::min(dx0, dx1 - 0.3);
        inner.box({0.5 * (dx0 + dx1), 0, dz - 0.2}, {0.5 * (dx1 - dx0), yw, 0.2}, dash, 0.75f, 0);   // dashboard
        inner.box({dx0 + 0.06, 0, dz - 0.03}, {0.08, yw, 0.035}, rgb(34, 34, 36), 0.6f, 0);              // padded top edge
        Vec3 wc{std::min(eye.x + (bigCab ? 0.46 : 0.4), dx0 - 0.04), eye.y, std::min(dz - 0.08, eye.z - (bigCab ? 0.45 : 0.38))};
        vis.steerPos = wc; vis.steerTilt = steerTilt * kPi / 180.0;
        // instrument binnacle and gauges ahead of the wheel
        Vec3 bin{dx0 + 0.03, eye.y, dz + 0.02};
        inner.box(bin, {0.09, 0.2, 0.06}, dark, 0.7f, 0);
        inner.box(bin + Vec3{0.02, 0, 0.065}, {0.12, 0.21, 0.012}, dark, 0.7f, 0);
        vis.dialPos[0] = bin + Vec3{-0.092, 0.08, 0.005}; vis.dialPos[1] = bin + Vec3{-0.092, -0.08, 0.005};
        inner.box({dx0 + 0.05, 0, dz - 0.25}, {0.15, 0.12, 0.25}, rgb(32, 32, 33), 0.7f, 0);              // centre stack
        inner.box({dx0 - 0.01, 0, dz - 0.12}, {0.01, 0.09, 0.05}, rgb(12, 12, 14), 0.2f, 0);                // radio panel
        // seats
        double floorZ = L.zb.at(eye.x) + 0.15;
        for (double sy : {eye.y, -eye.y}) {
            double sx = eye.x - 0.18;
            inner.box({sx, sy, floorZ + 0.28}, {0.26, 0.25, 0.07}, seat, 0.9f, 0);
            Mat3 rb = Mat3::rotY(-0.25);
            inner.box({sx - 0.27, sy, floorZ + 0.58}, {0.06, 0.25, 0.27}, rb, seat, 0.9f, 0);
            inner.box({sx - 0.34, sy, floorZ + 0.88}, {0.05, 0.13, 0.07}, rb, seat, 0.9f, 0);
        }
        if (st == Style::Van || st == Style::Bus || st == Style::Suv || st == Style::Pickup) {
            double rowStep = st == Style::Bus ? 0.78 : 0.85;
            for (double rx = eye.x - 0.95; rx > ix0 + 0.35; rx -= rowStep) {
                inner.box({rx, 0, floorZ + 0.28}, {0.22, yw - 0.12, 0.07}, seat, 0.9f, 0);
                inner.box({rx - 0.24, 0, floorZ + 0.55}, {0.05, yw - 0.12, 0.24}, Mat3::rotY(-0.2), seat, 0.9f, 0);
            }
        }
        // gear lever (manual) and interior mirror
        if (prof.gearbox.type != ids::TransmissionType::Automatic || true) {
            Vec3 g0{eye.x + 0.15, 0.02, floorZ + 0.2};
            inner.cyl(g0, g0 + Vec3{0.06, 0, 0.32}, 0.012, 0.01, 8, rgb(40, 40, 40), 0.4f, 0.5f, true);
            inner.cyl(g0 + Vec3{0.06, 0, 0.32}, g0 + Vec3{0.07, 0, 0.37}, 0.028, 0.028, 10, rgb(20, 20, 20), 0.4f, 0, true);
            inner.box(g0 + Vec3{0, 0, 0.0}, {0.09, 0.08, 0.03}, rgb(20, 20, 20), 0.9f, 0);
        }
        if (prof.mirrors.size() > 2) {
            Vec3 im = prof.mirrors[2];
            inner.box(im + Vec3{0.02, 0, 0}, {0.02, 0.13, 0.04}, rgb(30, 30, 32), 0.5f, 0);
            inner.cyl(im + Vec3{0.03, 0, 0.03}, im + Vec3{0.06, 0, 0.12}, 0.01, 0.01, 6, rgb(30, 30, 32), 0.5f, 0, true);
        }
        // flat-fronted cabs: frame around the windscreen (header, corner posts, panel below)
        if (lk.fGlass) {
            double xf = ix1 + 0.01, wbf = (L.wb.at(xf) - 0.04), top = L.top.at(xf - 0.1) - 0.05, zf0 = L.zb.at(xf) + 0.12;
            double gy = lk.fg.y1 * L.wb.at(xf) - 0.02, gz0 = lk.fg.z0 + 0.02, gz1 = lk.fg.z1 - 0.02;
            Color fr = rgb(30, 30, 32);
            inner.quad({xf, -wbf, gz1}, {xf, wbf, gz1}, {xf, wbf, top}, {xf, -wbf, top}, fr, 0.8f, 0);
            inner.quad({xf, -wbf, zf0}, {xf, wbf, zf0}, {xf, wbf, gz0}, {xf, -wbf, gz0}, fr, 0.8f, 0);
            for (int sd : {-1, 1}) inner.quad({xf, sd * gy, gz0}, {xf, sd * wbf, gz0}, {xf, sd * wbf, gz1}, {xf, sd * gy, gz1}, fr, 0.8f, 0);
        }
        // rear wall of the cab below the window line
        {
            double zb0 = L.zb.at(ix0) + 0.12, zb1 = L.belt.at(ix0 + 0.05);
            double w0 = (L.wb.at(ix0) - 0.05) * (1 - endShrink(L, ix0));
            inner.quad({ix0, -w0, zb0}, {ix0, w0, zb0}, {ix0, w0, zb1}, {ix0, -w0, zb1}, rgb(44, 44, 46), 0.8f, 0);
        }
        if (inner.count()) {
            vis.skin.apply(inner);
            VehicleVisual::Part p; p.mesh = inner.upload(); p.cull = false; p.interior = true; vis.parts.push_back(p);
        }
        MeshData sw = steeringMesh(steerR, 3);
        vis.steering = sw.upload();
        MeshData dial;
        for (int i = 0; i < 40; ++i) {
            double a0 = 2 * kPi * i / 40, a1 = 2 * kPi * (i + 1) / 40;
            dial.tri({0, 0, 0}, {0, 0.045 * std::cos(a0), 0.045 * std::sin(a0)}, {0, 0.045 * std::cos(a1), 0.045 * std::sin(a1)}, rgb(18, 22, 30, kGlow), 0.4f, 0);
        }
        for (int t = 0; t <= 10; ++t) {   // tick marks over 270 degrees
            double a = kPi * 1.25 - t * kPi * 1.5 / 10;
            Vec3 dd{0, std::cos(a), std::sin(a)};
            Vec3 tn{0, -std::sin(a), std::cos(a)};
            Vec3 p0 = dd * 0.034 + Vec3{-0.001, 0, 0}, p1 = dd * 0.043 + Vec3{-0.001, 0, 0};
            dial.quad(p0 - tn * 0.0015, p0 + tn * 0.0015, p1 + tn * 0.0015, p1 - tn * 0.0015, rgb(230, 230, 230, kGlow), 0.4f, 0);
        }
        vis.dial = dial.upload();
        MeshData nd;
        nd.quad({-0.002, -0.002, -0.004}, {-0.002, 0.002, -0.004}, {-0.002, 0.0008, 0.04}, {-0.002, -0.0008, 0.04}, rgb(255, 110, 20, kGlow), 0.4f, 0);
        vis.needle = nd.upload();
        vis.hasSteering = true;
    }
    // ---- wheels per axle
    for (const auto& ax : prof.axles) {
        VehicleVisual::WheelSet ws;
        WheelStyle wst;
        wst.truck = truck || st == Style::Bus;
        wst.steel = wst.truck || st == Style::Van;
        if (wst.truck) wst.face = truck ? rgb(200, 200, 196) : rgb(185, 187, 190);
        if (st == Style::Van) wst.face = rgb(160, 162, 165);
        MeshData wm;
        buildWheel(wm, ax.tyre.radius, ax.tyre.width, wst, hi);
        ws.mesh = wm.upload(); ws.dual = ax.tyre.dual; ws.width = ax.tyre.width;
        vis.axleWheels.push_back(ws);
    }
}

}  // namespace

VehicleArt::VehicleArt() = default;
VehicleArt::~VehicleArt() = default;
void VehicleArt::clear() { cache_.clear(); traffic_.clear(); ped_.reset(); hz_.reset(); ctl_.reset(); ctlTerrain_ = nullptr; ctlCount_ = 0; }

VehicleVisual& VehicleArt::visualFor(const ids::Vehicle& v) {
    auto it = cache_.find(v.profile().id);
    if (it != cache_.end()) return *it->second;
    auto vis = std::make_unique<VehicleVisual>();
    buildVisual(*vis, v.profile(), quality_ >= 1, true);

    auto& ref = *vis;
    cache_[v.profile().id] = std::move(vis);
    return ref;
}

static Matrix bodyMatrix(const ids::Vehicle& v) { return toMatrix(v.frame(), v.position()); }

// Tracks of a tracked vehicle: one loop per side over the idler, the road wheels (following their
// suspension), the sprocket and the top run, drawn link by link and moving with the belt.
static void drawTracks(Renderer& r, const ids::Vehicle& v, const VehicleVisual& vis) {
    const auto& T = v.profile().tracks;
    if (v.profile().axles.empty()) return;
    double gauge = v.profile().axles[0].track;
    struct P2 { double x, z; };
    for (double side : {1.0, -1.0}) {
        std::vector<P2> hubs; double R = 0.3, spin = 0;
        for (const auto& w : v.wheels()) {
            if (w.side != side) continue;
            Vec3 hb = v.frame().transposeMul(v.body().nodes[static_cast<std::size_t>(w.hub)].pos - v.position());
            hubs.push_back({hb.x, hb.z}); R = w.tyre.radius; spin = w.spinAngle;
        }
        if (hubs.empty()) continue;
        std::sort(hubs.begin(), hubs.end(), [](const P2& a, const P2& b) { return a.x > b.x; });
        bool sprocketFront = T.sprocketX > T.idlerX;
        P2 cF = sprocketFront ? P2{T.sprocketX, T.sprocketZ} : P2{T.idlerX, T.idlerZ};
        P2 cR = sprocketFront ? P2{T.idlerX, T.idlerZ} : P2{T.sprocketX, T.sprocketZ};
        double rF = sprocketFront ? T.sprocketRadius : T.sprocketRadius * 0.95, rR = sprocketFront ? T.sprocketRadius * 0.95 : T.sprocketRadius;
        const double inset = 0.05;   // link thickness: the outer face lies on the wheel radius
        rF -= inset; rR -= inset; double rw = R - inset;
        std::vector<P2> loop;
        loop.push_back({cR.x, cR.z + rR});
        for (int i = 0; i <= 10; ++i) { double a = ids::deg2rad(90.0 - 135.0 * i / 10); loop.push_back({cF.x + rF * std::cos(a), cF.z + rF * std::sin(a)}); }
        for (const auto& h : hubs) loop.push_back({h.x, h.z - rw});
        for (int i = 0; i <= 10; ++i) { double a = ids::deg2rad(225.0 - 135.0 * i / 10); loop.push_back({cR.x + rR * std::cos(a), cR.z + rR * std::sin(a)}); }
        std::vector<double> acc{0};
        for (std::size_t i = 1; i < loop.size(); ++i) acc.push_back(acc.back() + std::hypot(loop[i].x - loop[i - 1].x, loop[i].z - loop[i - 1].z));
        double total = acc.back() + std::hypot(loop.front().x - loop.back().x, loop.front().z - loop.back().z);
        loop.push_back(loop.front()); acc.push_back(total);
        P2 cen{0, 0}; for (auto& p : loop) { cen.x += p.x; cen.z += p.z; } cen.x /= loop.size(); cen.z /= loop.size();
        double pitch = vis.linkPitch;
        int n = static_cast<int>(total / pitch);
        double offset = std::fmod(spin * R, pitch); if (offset < 0) offset += pitch;
        std::size_t seg = 1;
        for (int i = 0; i < n; ++i) {
            double s = offset + i * pitch;
            while (seg + 1 < acc.size() && acc[seg] < s) ++seg;
            const P2& a = loop[seg - 1]; const P2& b = loop[seg];
            double L = std::max(1e-6, acc[seg] - acc[seg - 1]), t = (s - acc[seg - 1]) / L;
            P2 p{a.x + (b.x - a.x) * t, a.z + (b.z - a.z) * t};
            Vec3 tx{(b.x - a.x) / L, 0, (b.z - a.z) / L};
            Vec3 nz{-tx.z, 0, tx.x};
            if (nz.x * (p.x - cen.x) + nz.z * (p.z - cen.z) < 0) nz = nz * -1.0;
            Mat3 Rl; Rl.c0 = tx; Rl.c2 = nz; Rl.c1 = nz.cross(tx);
            DrawMesh(vis.trackLink, r.vertexMaterial(), toMatrix(v.frame() * Rl, v.bodyToWorld({p.x, side * gauge / 2, p.z})));
        }
        // sprocket and idler turn with the belt
        for (int k = 0; k < 2; ++k) {
            bool spr = k == 0;
            double cx = spr ? T.sprocketX : T.idlerX, cz = spr ? T.sprocketZ : T.idlerZ, rr = spr ? T.sprocketRadius : T.sprocketRadius * 0.95;
            Mat3 Rw = v.frame();
            if (side < 0) Rw = Rw * Mat3::rotZ(kPi);
            double ang = spin * R / rr;
            Rw = Rw * Mat3::rotY(side < 0 ? -ang : ang);
            DrawMesh(spr ? vis.sprocket : vis.idler, r.vertexMaterial(), toMatrix(Rw, v.bodyToWorld({cx, side * gauge / 2, cz})));
        }
    }
}

void VehicleArt::drawVehicle(Renderer& r, const ids::Vehicle& v, bool interior, double time) {
    drawBody(r, v, interior, time, v);
    if (v.trailer()) drawBody(r, *v.trailer(), false, time, v);   // semi-trailer: lamps follow the tractor
}

void VehicleArt::drawBody(Renderer& r, const ids::Vehicle& v, bool interior, double time, const ids::Vehicle& lampsFrom) {
    VehicleVisual& vis = visualFor(v);
    Matrix M = bodyMatrix(v);
    // lattice displacement (world, raylib axes) for the shader
    std::vector<Vector3> disp;
    if (!vis.skin.xs.empty() && vis.chassis.size() == v.chassisNodes().size()) {
        disp.resize(vis.chassis.size());
        for (std::size_t i = 0; i < vis.chassis.size(); ++i) {
            Vec3 now = v.body().nodes[static_cast<std::size_t>(v.chassisNodes()[i])].pos;
            Vec3 d = now - v.bodyToWorld(vis.rest[i]);
            if (d.length() > 1.5) d = d * (1.5 / d.length());
            disp[i] = V(d);
        }
    }
    const auto& in = lampsFrom.lastInputs();
    bool blink = std::fmod(time, 0.8) < 0.4;
    float indL = ((in.indicatorLeft || in.hazard) && blink) ? 1.f : 0.f, indR = ((in.indicatorRight || in.hazard) && blink) ? 1.f : 0.f;
    float brake = in.brake > 0.05 ? 1.f : 0.f;
    float rev = lampsFrom.powertrain().state().gear < 0 || lampsFrom.powertrain().state().autoMode == 'R' ? 1.f : 0.f;
    bool laden = v.payload() > 500;
    float head = in.headlights ? (in.highBeam ? 1.6f : 1.f) : 0.f;
    if (in.blackout) {   // blackout lighting: faint marker glow only, dim stop lamp, no indicators or reversing lamp
        head = 0.04f; brake *= 0.12f; indL = indR = 0.f; rev = 0.f;
    }
    r.setLamps(head, brake, indL, indR, rev);
    r.setPaint(vis.paint, vis.flake, vis.matte);
    r.setSkin(vis.skin.stations(), static_cast<float>(vis.skin.halfW), disp.data(), static_cast<int>(disp.size()));
    for (const auto& p : vis.parts) {
        if (p.interior && !interior) continue;
        if (p.cargo && !laden) continue;
        r.setMode(p.textured ? kTextured : kVertexMaterial);
        if (!p.cull || r.inShadowPass()) rlDisableBackfaceCulling();
        DrawMesh(p.mesh, p.textured ? r.material(p.albedo, p.mat) : r.vertexMaterial(), M);
        if (!p.cull) rlEnableBackfaceCulling();
    }
    r.setSkin(0, 1, nullptr, 0);
    // wheels: steer, spin and follow the hub nodes
    r.setMode(kVertexMaterial);
    rlDisableBackfaceCulling();
    for (const auto& w : v.wheels()) {
        if (w.axle < 0 || static_cast<std::size_t>(w.axle) >= vis.axleWheels.size()) continue;
        const auto& ws = vis.axleWheels[static_cast<std::size_t>(w.axle)];
        Vec3 hub = v.body().nodes[static_cast<std::size_t>(w.hub)].pos;
        Mat3 R = v.frame() * Mat3::rotZ(w.steerAngle);
        if (w.side < 0) R = R * Mat3::rotZ(kPi);
        R = R * Mat3::rotY(w.side < 0 ? -w.spinAngle : w.spinAngle);
        Vec3 axis = v.frame() * Mat3::rotZ(w.steerAngle) * Vec3{0, w.side, 0};
        if (ws.dual) {
            for (double o : {-0.55, 0.55}) DrawMesh(ws.mesh, r.vertexMaterial(), toMatrix(R, hub + axis * (o * ws.width * 1.02)));
        } else DrawMesh(ws.mesh, r.vertexMaterial(), toMatrix(R, hub));
    }
    if (vis.tracked) drawTracks(r, v, vis);
    if (vis.hasHatch) {
        // driver's hatch lid: hinged at its rear edge, swung up and back when the hatch is open
        bool open = &v == hatchOpenFor_;
        double a = open ? ids::deg2rad(105.0) : 0.0;
        Vec3 hinge = vis.hatchPos + Vec3{-0.34, 0, 0};
        Vec3 c = hinge + Vec3{0.34 * std::cos(a), 0, 0.34 * std::sin(a)};
        DrawMesh(vis.hatchLid, r.vertexMaterial(), toMatrix(v.frame() * Mat3::rotY(-a), v.bodyToWorld(c)));
    }
    // steering wheel and gauges (cab view)
    if (interior && vis.hasSteering && !r.inShadowPass()) {
        double sdeg = v.telemetry().steeringWheelDeg;
        Mat3 tilt = Mat3::rotY(vis.steerTilt);   // column runs forward and down into the dash
        Mat3 R = v.frame() * tilt * rotX(-ids::deg2rad(sdeg));
        DrawMesh(vis.steering, r.vertexMaterial(), toMatrix(R, v.bodyToWorld(vis.steerPos)));
        Mat3 Rd = v.frame() * Mat3::rotY(0.25);
        const auto& ps = v.powertrain().state();
        double speedFrac = std::clamp(std::fabs(v.telemetry().speedKph) / (v.profile().height > 2.4 ? 140.0 : 200.0), 0.0, 1.0);
        double rpmFrac = std::clamp(ps.engineRpm / std::max(1000.0, v.profile().engine.redlineRpm + 1000), 0.0, 1.0);
        for (int i = 0; i < 2; ++i) {
            Vec3 c = v.bodyToWorld(vis.dialPos[i]);
            DrawMesh(vis.dial, r.vertexMaterial(), toMatrix(Rd, c));
            double frac = i == 0 ? rpmFrac : speedFrac;
            double a = kPi * 0.75 - frac * kPi * 1.5;   // from lower left, clockwise
            DrawMesh(vis.needle, r.vertexMaterial(), toMatrix(Rd * rotX(-a + 0.0), c + (v.frame() * Mat3::rotY(0.25) * Vec3{-0.003, 0, 0})));
        }
    }
    rlEnableBackfaceCulling();
}

// ---------------------------------------------------------------- traffic
VehicleVisual& VehicleArt::trafficVisual(int kind) {
    auto it = traffic_.find(kind);
    if (it != traffic_.end()) return *it->second;
    auto vis = std::make_unique<VehicleVisual>();
    if (kind == 40 || kind == 41) {   // articulated truck: the tractor and trailer share the trainee profiles' shapes
        ids::VehicleProfile q;
        bool ok = true;
        try { q = ids::VehicleProfile::loadFile(kind == 40 ? "data/vehicles/tata_lps4018_tractor.json" : "data/vehicles/semitrailer_flatbed_12m_triaxle.json"); }
        catch (...) { ok = false; }
        if (ok) {
            q.id = kind == 40 ? "traffic_tractor" : "traffic_trailer";
            buildVisual(*vis, q, false, false);
            vis->skin.xs.clear();
            for (auto& part : vis->parts) part.cargo = false;
            for (std::size_t a = 0; a < q.axles.size(); ++a) for (int sd : {-1, 1}) vis->tWheels.push_back({Vec3{q.axles[a].x, sd * q.axles[a].track / 2, q.axles[a].tyre.radius}, q.axles[a].tyre.radius});
            vis->tWheelR = q.axles.empty() ? 0.5 : q.axles[0].tyre.radius;
            vis->tLength = q.length; vis->tWidth = q.width; vis->tHeight = q.height;
            auto& ref = *vis;
            traffic_[kind] = std::move(vis);
            return ref;
        }
        return trafficVisual(3);
    }
    ids::VehicleProfile p;
    double R = 0.31;
    if (kind == 1) { p.id = "traffic_danfo"; p.length = 4.9; p.width = 1.9; p.height = 2.1; p.frameHeight = 0.45; R = 0.32;
        p.sections = {{-2.45, 2.15, 2.1}, {2.15, 2.45, 1.12}}; }
    else if (kind == 3) { p.id = "traffic_truck"; p.length = 8.5; p.width = 2.4; p.height = 3.0; p.frameHeight = 0.95; R = 0.5;
        p.sections = {{-4.25, 2.6, 2.5}, {2.6, 4.25, 3.0}}; }
    else { p.id = "traffic_car"; p.length = 4.5; p.width = 1.8; p.height = 1.45; p.frameHeight = 0.35; R = 0.31;
        p.sections = {{-2.25, 2.25, 1.45}}; }
    double wbase = kind == 3 ? 5.0 : (kind == 1 ? 2.6 : 2.65);
    double fx = kind == 3 ? p.length / 2 - 1.3 : wbase / 2 + (kind == 1 ? 0.25 : 0.05);
    for (double x : {fx, fx - wbase}) {
        ids::AxleSpec a; a.x = x; a.track = p.width - 0.25; a.tyre.radius = R; a.tyre.width = kind == 3 ? 0.28 : 0.2; a.tyre.dual = kind == 3 && x < 0;
        p.axles.push_back(a);
    }
    p.driverEye = {fx - 1.0, 0.4, p.height * 0.8};
    vis->tLength = p.length; vis->tWidth = p.width; vis->tHeight = p.height;
    if (kind == 2) {   // tricycle taxi: built from simple solids
        MeshData m;
        Color paint = rgb(250, 250, 250, kPaint), blk = rgb(20, 20, 20), seat = rgb(40, 38, 36);
        m.box({0.55, 0, 0.7}, {0.35, 0.42, 0.3}, Mat3::rotY(-0.15), paint, 0.4f, 0);         // front cowl
        m.box({1.0, 0, 0.55}, {0.12, 0.18, 0.25}, Mat3::rotY(-0.3), paint, 0.4f, 0);
        m.box({-0.6, 0, 0.62}, {0.65, 0.6, 0.3}, paint, 0.4f, 0);                             // rear tub
        m.box({0.0, 0, 0.38}, {1.15, 0.55, 0.05}, blk, 0.7f, 0);                              // floor
        m.box({-0.25, 0, 1.72}, {1.15, 0.67, 0.04}, rgb(25, 25, 25), 0.8f, 0);                // canopy
        m.quad({0.88, -0.5, 1.68}, {0.88, 0.5, 1.68}, {0.85, 0.5, 1.02}, {0.85, -0.5, 1.02}, rgb(10, 12, 14), 0.03f, 0);   // screen
        for (double x : {0.86, -1.32}) for (double y : {-0.6, 0.6}) m.cyl({x, y, 0.95}, {x, y, 1.7}, 0.025, 0.025, 6, blk, 0.6f, 0.2f, true);
        m.box({-0.65, 0, 0.98}, {0.25, 0.58, 0.08}, seat, 0.9f, 0);
        m.box({-0.92, 0, 1.25}, {0.06, 0.58, 0.25}, seat, 0.9f, 0);
        m.cyl({0.65, -0.35, 1.08}, {0.65, 0.35, 1.08}, 0.015, 0.015, 6, blk, 0.4f, 0.5f, true);   // handlebar
        m.box({-1.26, 0, 0.62}, {0.02, 0.5, 0.12}, rgb(170, 18, 16, kBrakeLamp), 0.2f, 0);
        WheelStyle ws; ws.steel = true;
        for (auto c : {Vec3{1.08, 0, 0.25}, Vec3{-0.85, 0.6, 0.25}, Vec3{-0.85, -0.6, 0.25}}) {
            MeshData w; buildWheel(w, 0.25, 0.12, ws, false);
            for (std::size_t i = 0; i < w.count(); ++i) { w.pos[i * 3] += static_cast<float>(c.x); w.pos[i * 3 + 1] += static_cast<float>(c.y); w.pos[i * 3 + 2] += static_cast<float>(c.z); }
            m.append(w);
        }
        VehicleVisual::Part part; part.mesh = m.upload(); part.cull = false; part.skinned = false;
        vis->parts.push_back(part);
        vis->tLength = 2.7; vis->tWidth = 1.35; vis->tHeight = 1.75;
    } else {
        // generic sedan / minibus / truck shell without interior
        ids::VehicleProfile q = p;
        q.raw = ids::Json::object();
        q.raw["render"]["style"] = ids::Json(kind == 3 ? "truck" : (kind == 1 ? "danfo" : "sedan"));
        buildVisual(*vis, q, false, false);
        vis->skin.xs.clear();
        for (std::size_t a = 0; a < q.axles.size(); ++a) for (int s : {-1, 1}) vis->tWheels.push_back({Vec3{q.axles[a].x, s * q.axles[a].track / 2, q.axles[a].tyre.radius}, q.axles[a].tyre.radius});
        vis->tWheelR = R;
    }
    auto& ref = *vis;
    traffic_[kind] = std::move(vis);
    return ref;
}

void VehicleArt::drawTraffic(Renderer& r, const ids::Session& s, double time, const Vec3& eye, const Vec3& fwd, double range) {
    static const Color paint[8] = {{190, 192, 196, 255}, {24, 24, 28, 255}, {150, 22, 24, 255}, {235, 235, 230, 255},
                                   {30, 60, 125, 255}, {200, 170, 40, 255}, {50, 95, 60, 255}, {110, 112, 118, 255}};
    const auto& T = s.world.terrain;
    (void)time;
    auto visible = [&](const Vec3& p, double radius, double maxRange) {
        Vec3 d = p - eye; d.z = 0;
        double dist = d.length();
        if (dist > maxRange + radius) return false;
        if (fwd.length2() > 0.5 && d.dot(fwd) < -radius - 2.0) return false;   // behind the camera
        return true;
    };
    // one generic body, scaled to (length, width, height), at ground position pos heading yaw
    auto drawBodyAt = [&](VehicleVisual& vis, const ids::TrafficVehicle& c, const Vec3& pos, double yaw, double length, double width, double height, bool scaled) {
        double gz = T.height(pos.x, pos.y);
        Mat3 R = Mat3::rotZ(yaw);
        if (c.crashed) R = R * rotX(0.1);
        Mat3 S = R;
        double sx = scaled ? length / vis.tLength : 1.0, sy = scaled ? width / vis.tWidth : 1.0, sz = scaled ? height / vis.tHeight : 1.0;
        S.c0 = S.c0 * sx; S.c1 = S.c1 * sy; S.c2 = S.c2 * sz;
        Matrix M = toMatrix(S, {pos.x, pos.y, gz});
        for (const auto& p : vis.parts) {
            r.setMode(p.textured ? kTextured : kVertexMaterial);
            if (!p.cull || r.inShadowPass()) rlDisableBackfaceCulling();
            DrawMesh(p.mesh, p.textured ? r.material(p.albedo, p.mat) : r.vertexMaterial(), M);
            rlEnableBackfaceCulling();
        }
        if (!vis.tWheels.empty() && !vis.axleWheels.empty()) {
            r.setMode(kVertexMaterial);
            rlDisableBackfaceCulling();
            double spin = std::fmod(c.s / std::max(0.2, vis.tWheelR), 2 * kPi);
            for (std::size_t i = 0; i < vis.tWheels.size(); ++i) {
                const auto& w = vis.tWheels[i];
                std::size_t axle = std::min(vis.axleWheels.size() - 1, i / 2);
                const auto& ws = vis.axleWheels[axle];
                Vec3 lc{w.first.x * sx, w.first.y * sy, w.first.z};
                Vec3 cw = Vec3{pos.x, pos.y, gz} + R * lc;
                double side = w.first.y >= 0 ? 1 : -1;
                Mat3 W = R;
                if (side < 0) W = W * Mat3::rotZ(kPi);
                W = W * Mat3::rotY(side < 0 ? -spin : spin);
                Vec3 axis = R * Vec3{0, side, 0};
                if (ws.dual) for (double o : {-0.55, 0.55}) DrawMesh(ws.mesh, r.vertexMaterial(), toMatrix(W, cw + axis * (o * ws.width)));
                else DrawMesh(ws.mesh, r.vertexMaterial(), toMatrix(W, cw));
            }
            rlEnableBackfaceCulling();
        }
    };
    for (const auto& c : s.traffic.vehicles()) {
        if (!c.active || !visible(c.pos, c.length, range)) continue;
        Color col = c.kind == 1 ? Color{235, 200, 30, 255} : c.kind == 2 ? Color{60, 140, 70, 255} : paint[c.colour & 7];
        if (c.kind == 3) col = c.colour % 2 ? Color{175, 45, 35, 255} : Color{35, 80, 150, 255};
        float flake = (c.kind == 0 && (c.colour & 7) != 3 && (c.colour & 7) != 5) ? 0.8f : 0.f;
        r.setLamps(s.traffic.headlightsOn() ? 1.f : 0.f, c.accel < -0.5 ? 1.f : 0.f, 0, 0, 0);
        if (c.kind == 4) {   // articulated truck: tractor and trailer drawn separately
            auto b = ids::TrafficSystem::articBodies(c);
            static const Color cab[4] = {{222, 224, 226, 255}, {175, 45, 35, 255}, {35, 80, 150, 255}, {230, 190, 40, 255}};
            VehicleVisual& tv = trafficVisual(40);
            r.setPaint(cab[c.colour & 3], 0, 0);
            drawBodyAt(tv, c, b.tractor, b.tractorYaw, tv.tLength, tv.tWidth, tv.tHeight, false);
            VehicleVisual& lv = trafficVisual(41);
            r.setPaint(Color{56, 60, 68, 255}, 0, 0);
            drawBodyAt(lv, c, b.trailer, b.trailerYaw, lv.tLength, lv.tWidth, lv.tHeight, false);
            continue;
        }
        VehicleVisual& vis = trafficVisual(c.kind);
        r.setPaint(col, flake, 0);
        drawBodyAt(vis, c, c.pos, c.yaw, c.length, c.width, c.height, true);
    }
    // pedestrians
    if (!ped_) {
        ped_ = std::make_unique<PedMesh>();
        auto person = [](bool down) {
            MeshData m;
            Color skin = rgb(92, 60, 42), trousers = rgb(45, 45, 55), shirt = rgb(255, 255, 255, kPaint), shoe = rgb(20, 20, 20);
            auto P = [&](Vec3 p) { return down ? Vec3{p.z, p.y, 0.12 + p.x * 0.3} : p; };
            auto box = [&](Vec3 c, Vec3 h, Color k) { if (down) { m.box(P(c), {h.z, h.y, h.x}, k, 0.85f, 0); } else m.box(c, h, k, 0.85f, 0); };
            box({0, 0.1, 0.42}, {0.07, 0.07, 0.42}, trousers); box({0, -0.1, 0.42}, {0.07, 0.07, 0.42}, trousers);
            box({0.03, 0.1, 0.03}, {0.11, 0.06, 0.03}, shoe); box({0.03, -0.1, 0.03}, {0.11, 0.06, 0.03}, shoe);
            box({0, 0, 1.15}, {0.11, 0.21, 0.32}, shirt);
            box({0, 0.27, 1.12}, {0.055, 0.055, 0.3}, shirt); box({0, -0.27, 1.12}, {0.055, 0.055, 0.3}, shirt);
            box({0, 0.27, 0.78}, {0.045, 0.045, 0.06}, skin); box({0, -0.27, 0.78}, {0.045, 0.045, 0.06}, skin);
            box({0, 0, 1.52}, {0.05, 0.05, 0.05}, skin);
            if (down) m.box(P({0, 0, 1.66}), {0.11, 0.09, 0.1}, skin, 0.7f, 0);
            else m.cyl({0, 0, 1.56}, {0, 0, 1.76}, 0.095, 0.09, 10, skin, 0.7f, 0, true);
            return m.upload();
        };
        ped_->walk = person(false);
        ped_->down = person(true);
    }
    static const Color shirt[6] = {{180, 40, 40, 255}, {40, 90, 170, 255}, {230, 200, 60, 255}, {60, 140, 80, 255}, {240, 240, 240, 255}, {150, 70, 150, 255}};
    r.setMode(kVertexMaterial);
    rlDisableBackfaceCulling();
    for (const auto& p : s.traffic.pedestrians()) {
        if (!p.active || !visible(p.pos, 1.0, std::min(range, 160.0))) continue;
        double gz = T.height(p.pos.x, p.pos.y);
        r.setPaint(shirt[p.colour % 6], 0, 0.6f);
        bool down = p.state == ids::Pedestrian::State::Down;
        DrawMesh(down ? ped_->down : ped_->walk, r.vertexMaterial(), toMatrix(Mat3::rotZ(p.yaw), {p.pos.x, p.pos.y, gz}));
    }
    rlEnableBackfaceCulling();
    drawHazards(r, s, eye, fwd, range);
}

// Hazard figures (people, goats, cattle, checkpoint), potholes and water crossings. Original
// procedural shapes, no external art.
void VehicleArt::drawHazards(Renderer& r, const ids::Session& s, const Vec3& eye, const Vec3& fwd, double range) {
    const ids::Terrain& T = s.world.terrain;
    bool flooding = T.floodStage() > 0 && T.hasDrainage();
    if (s.hazards.empty() && T.potholes().empty() && T.water().empty() && !flooding) return;
    auto rotX = [](double a) { Mat3 m; m.c0 = {1, 0, 0}; m.c1 = {0, std::cos(a), std::sin(a)}; m.c2 = {0, -std::sin(a), std::cos(a)}; return m; };
    auto visible = [&](const Vec3& p, double rad, double rng) {
        Vec3 d = p - eye; d.z = 0;
        double dist = d.length();
        if (dist > rng + rad) return false;
        if (fwd.length() < 0.5 || dist < rad + 5) return true;
        return d.dot(fwd) > -rad - 5;
    };
    if (!hz_) {
        hz_ = std::make_unique<HazardMesh>();
        {   // goat: brown/white body on thin legs, head and horns, facing +x
            MeshData m; Color coat = rgb(150, 110, 70), dark = rgb(60, 45, 30), horn = rgb(200, 190, 160);
            m.box({0, 0, 0.52}, {0.36, 0.13, 0.13}, coat, 0.9f, 0);
            for (double x : {-0.26, 0.26}) for (double y : {-0.08, 0.08}) m.box({x, y, 0.2}, {0.025, 0.025, 0.2}, dark, 0.9f, 0);
            m.box({0.42, 0, 0.66}, {0.05, 0.05, 0.12}, coat, 0.9f, 0);
            m.box({0.52, 0, 0.74}, {0.1, 0.06, 0.06}, coat, 0.9f, 0);
            m.cyl({0.48, 0.03, 0.8}, {0.4, 0.05, 0.92}, 0.015, 0.008, 6, horn, 0.6f, 0);
            m.cyl({0.48, -0.03, 0.8}, {0.4, -0.05, 0.92}, 0.015, 0.008, 6, horn, 0.6f, 0);
            m.box({-0.38, 0, 0.6}, {0.03, 0.02, 0.06}, dark, 0.9f, 0);
            hz_->goat = m.upload();
        }
        {   // cow (white Fulani zebu with a hump and long horns)
            MeshData m; Color coat = rgb(225, 215, 200), dark = rgb(70, 55, 45), horn = rgb(215, 205, 175);
            m.box({0, 0, 1.0}, {0.8, 0.3, 0.3}, coat, 0.9f, 0);
            m.box({0.45, 0, 1.36}, {0.18, 0.16, 0.12}, coat, 0.9f, 0);                      // hump
            for (double x : {-0.6, 0.6}) for (double y : {-0.18, 0.18}) m.box({x, y, 0.36}, {0.06, 0.06, 0.36}, coat, 0.9f, 0);
            m.box({0.95, 0, 1.1}, {0.16, 0.12, 0.12}, coat, 0.9f, 0);
            m.box({1.12, 0, 1.0}, {0.12, 0.1, 0.1}, coat, 0.9f, 0);
            m.cyl({1.0, 0.08, 1.2}, {0.95, 0.38, 1.6}, 0.03, 0.015, 6, horn, 0.6f, 0);
            m.cyl({1.0, -0.08, 1.2}, {0.95, -0.38, 1.6}, 0.03, 0.015, 6, horn, 0.6f, 0);
            m.box({-0.82, 0, 0.75}, {0.02, 0.02, 0.3}, dark, 0.9f, 0);                      // tail
            hz_->cow = m.upload();
        }
        {   // drum (red and white bands, as used at checkpoints)
            MeshData m;
            for (int i = 0; i < 4; ++i) m.cyl({0, 0, i * 0.225}, {0, 0, (i + 1) * 0.225}, 0.29, 0.29, 16, i % 2 ? rgb(235, 235, 230) : rgb(200, 30, 30), 0.5f, 0, i == 3);
            hz_->drum = m.upload();
        }
        {   // barrier pole along +y from its pivot, red/white stripes, 0.06 m thick
            MeshData m;
            for (int i = 0; i < 8; ++i) m.box({0, 0.25 + i * 0.5, 0}, {0.04, 0.25, 0.04}, i % 2 ? rgb(235, 235, 230) : rgb(200, 30, 30), 0.5f, 0);
            hz_->pole = m.upload();
            MeshData p; p.box({0, 0, 0.5}, {0.08, 0.08, 0.5}, rgb(90, 90, 90), 0.6f, 0.3f);
            hz_->post = p.upload();
        }
        {   // pothole: dark broken patch (unit radius, slightly sunken look)
            MeshData m; m.cyl({0, 0, 0.0}, {0, 0, 0.012}, 1.0, 0.92, 14, rgb(28, 26, 24), 0.95f, 0);
            hz_->hole = m.upload();
        }
        {   // water: unit square, muddy surface
            MeshData m; m.quad({-0.5, -0.5, 0}, {0.5, -0.5, 0}, {0.5, 0.5, 0}, {-0.5, 0.5, 0}, rgb(78, 82, 70), 0.06f, 0);
            hz_->water = m.upload();
        }
    }
    r.setMode(kVertexMaterial);
    rlDisableBackfaceCulling();
    for (const auto& w : T.water()) {
        if (!visible(w.area.center, std::max(w.area.length, w.area.width), range)) continue;
        double level = T.height(w.area.center.x + w.area.length, w.area.center.y);   // surrounding ground
        level = std::max(level, T.height(w.area.center.x, w.area.center.y) + w.depth);
        Mat3 R = Mat3::rotZ(w.area.heading);
        Matrix M = MatrixMultiply(MatrixScale(static_cast<float>(w.area.length), static_cast<float>(w.area.width), 1.f),
                                  toMatrix(R, {w.area.center.x, w.area.center.y, level - 0.03}));
        DrawMesh(hz_->water, r.vertexMaterial(), M);
    }
    if (flooding || hz_->flood.vertexCount) {
        // Flood water: flat 4 m cells at ground + flood depth (HAND model), rebuilt as the camera
        // moves 80 m or the stage changes. Muddy brown, as river flood water in Borno and the Delta.
        const double cell = 4.0, R = std::min(range, 320.0);
        long long kx = static_cast<long long>(std::floor(eye.x / 80.0)), ky = static_cast<long long>(std::floor(eye.y / 80.0));
        double stage = flooding ? T.floodStage() : 0.0;
        if (stage != hz_->floodStage || kx != hz_->floodX || ky != hz_->floodY || R != hz_->floodRange) {
            if (hz_->flood.vertexCount) UnloadMesh(hz_->flood);
            hz_->flood = Mesh{};
            hz_->floodStage = stage; hz_->floodX = kx; hz_->floodY = ky; hz_->floodRange = R;
            if (flooding) {
                MeshData m; const Color mud = rgb(88, 82, 60);
                double cx = (kx + 0.5) * 80.0, cy = (ky + 0.5) * 80.0;
                int n = static_cast<int>(R / cell);
                for (int i = -n; i < n; ++i)
                    for (int j = -n; j < n; ++j) {
                        double x0 = cx + i * cell, y0 = cy + j * cell, xm = x0 + cell / 2, ym = y0 + cell / 2;
                        double d = T.floodDepth(xm, ym);
                        if (d < 0.02) continue;
                        double z = T.height(xm, ym) + d;
                        m.quad({x0, y0, z}, {x0 + cell, y0, z}, {x0 + cell, y0 + cell, z}, {x0, y0 + cell, z}, mud, 0.08f, 0);
                    }
                hz_->flood = m.upload();
            }
        }
        if (hz_->flood.vertexCount) DrawMesh(hz_->flood, r.vertexMaterial(), toMatrix(Mat3{}, {0, 0, 0}));
    }
    for (const auto& p : T.potholes()) {
        if (!visible(p.center, p.radius, std::min(range, 120.0))) continue;
        double gz = T.height(p.center.x, p.center.y);
        Matrix M = MatrixMultiply(MatrixScale(static_cast<float>(p.radius), static_cast<float>(p.radius), 1.f), toMatrix(Mat3{}, {p.center.x, p.center.y, gz + 0.004}));
        DrawMesh(hz_->hole, r.vertexMaterial(), M);
    }
    static const Color clothes[5] = {{40, 110, 60, 255}, {200, 120, 40, 255}, {60, 60, 150, 255}, {230, 230, 225, 255}, {150, 40, 60, 255}};
    for (const auto& h : s.hazards.hazards()) {
        for (const auto& f : h.figures) {
            if (!f.visible || !visible(f.pos, 2.0, std::min(range, 200.0))) continue;
            double gz = T.height(f.pos.x, f.pos.y);
            Mat3 R = Mat3::rotZ(f.yaw);
            switch (f.kind) {
                case ids::HazardFigure::Person:
                case ids::HazardFigure::Officer:
                    if (!ped_) break;
                    r.setPaint(f.kind == ids::HazardFigure::Officer ? Color{30, 34, 48, 255} : clothes[f.colour % 5], 0, 0.6f);
                    DrawMesh(f.down ? ped_->down : ped_->walk, r.vertexMaterial(), toMatrix(R, {f.pos.x, f.pos.y, gz}));
                    break;
                case ids::HazardFigure::Goat:
                case ids::HazardFigure::Cow: {
                    double bob = f.speed > 0 ? 0.02 * std::sin(f.s * 6.0) : 0.0;
                    Mat3 Rf = f.down ? R * rotX(kPi / 2) : R;
                    DrawMesh(f.kind == ids::HazardFigure::Goat ? hz_->goat : hz_->cow, r.vertexMaterial(),
                             toMatrix(Rf, {f.pos.x, f.pos.y, gz + bob + (f.down ? 0.25 : 0.0)}));
                    break;
                }
                case ids::HazardFigure::Drum:
                    DrawMesh(hz_->drum, r.vertexMaterial(), toMatrix(R, {f.pos.x, f.pos.y, gz}));
                    break;
                case ids::HazardFigure::Pole: {
                    // pivot at the nearside post; raises about the road axis as the officer waves the vehicle through
                    double half = h.spec.laneWidth * 0.5 + 0.5;
                    Vec3 left{-std::sin(f.yaw), std::cos(f.yaw), 0};
                    Vec3 pivot = f.pos + left * (h.spec.side * half);
                    double gp = T.height(pivot.x, pivot.y);
                    DrawMesh(hz_->post, r.vertexMaterial(), toMatrix(R, {pivot.x, pivot.y, gp}));
                    Mat3 Rp = Mat3::rotZ(f.yaw + (h.spec.side > 0 ? kPi : 0.0)) * rotX(f.lift * 1.35);
                    DrawMesh(hz_->pole, r.vertexMaterial(), MatrixMultiply(MatrixScale(1.f, static_cast<float>((2 * half) / 4.0), 1.f), toMatrix(Rp, {pivot.x, pivot.y, gp + 1.0})));
                    break;
                }
                default: break;
            }
        }
    }
    rlEnableBackfaceCulling();
}

// ---------------------------------------------------------------- traffic signals and signs

namespace {
constexpr unsigned char kSignalLamp = 215;

// Sign face artwork (FRSC / Vienna Convention shapes and colours), drawn into a texture at start-up.
Texture2D signTexture(ids::ControlKind k, int value) {
    const int N = 256;
    Image img = GenImageColor(N, N, Color{235, 235, 235, 255});
    Color red{200, 16, 30, 255}, white{246, 246, 244, 255}, black{20, 20, 20, 255}, blue{0, 82, 155, 255};
    auto centred = [&](const char* txt, int size, int cy, Color c) {
        int w = MeasureText(txt, size);
        ImageDrawText(&img, txt, (N - w) / 2, cy - size / 2, size, c);
    };
    auto polygon = [&](const std::vector<Vector2>& pts, Color c) {
        Vector2 ctr{0, 0};
        for (auto& p : pts) { ctr.x += p.x; ctr.y += p.y; }
        ctr.x /= pts.size(); ctr.y /= pts.size();
        for (std::size_t i = 0; i < pts.size(); ++i) {
            const Vector2& a = pts[i]; const Vector2& b = pts[(i + 1) % pts.size()];
            ImageDrawTriangle(&img, ctr, b, a, c);
            ImageDrawTriangle(&img, ctr, a, b, c);
        }
    };
    auto ngon = [&](int n, double r, double rot) {
        std::vector<Vector2> v;
        for (int i = 0; i < n; ++i) { double a = rot + 2 * kPi * i / n; v.push_back({static_cast<float>(N / 2 + r * std::cos(a)), static_cast<float>(N / 2 + r * std::sin(a))}); }
        return v;
    };
    switch (k) {
        case ids::ControlKind::Stop:
            polygon(ngon(8, 128 * 1.08, kPi / 8), white);
            polygon(ngon(8, 118 * 1.08, kPi / 8), red);
            centred("STOP", 80, 128, white);
            break;
        case ids::ControlKind::GiveWay: {
            ImageClearBackground(&img, red);
            std::vector<Vector2> in = {{48, 38}, {208, 38}, {128, 205}};
            polygon(in, white);
            centred("GIVE", 30, 80, black);
            centred("WAY", 30, 114, black);
            break;
        }
        case ids::ControlKind::NoEntry:
            ImageClearBackground(&img, red);
            ImageDrawRectangle(&img, 40, 106, 176, 44, white);
            break;
        case ids::ControlKind::SpeedLimit: {
            ImageClearBackground(&img, red);
            ImageDrawCircle(&img, N / 2, N / 2, 100, white);
            char b[8]; std::snprintf(b, sizeof b, "%d", value);
            centred(b, value >= 100 ? 90 : 120, 132, black);
            break;
        }
        case ids::ControlKind::PedCrossing: {
            ImageClearBackground(&img, blue);
            polygon({{128, 28}, {226, 210}, {30, 210}}, white);
            // pedestrian pictogram
            ImageDrawCircle(&img, 128, 92, 13, black);
            ImageDrawRectangle(&img, 119, 106, 18, 48, black);
            ImageDrawTriangle(&img, Vector2{119, 150}, Vector2{100, 192}, Vector2{112, 194}, black);
            ImageDrawTriangle(&img, Vector2{112, 194}, Vector2{100, 192}, Vector2{119, 150}, black);
            ImageDrawTriangle(&img, Vector2{137, 150}, Vector2{156, 192}, Vector2{144, 194}, black);
            ImageDrawTriangle(&img, Vector2{144, 194}, Vector2{156, 192}, Vector2{137, 150}, black);
            ImageDrawRectangle(&img, 96, 188, 64, 8, black);
            break;
        }
        default: break;
    }
    Texture2D t = LoadTextureFromImage(img);
    GenTextureMipmaps(&t);
    SetTextureFilter(t, TEXTURE_FILTER_TRILINEAR);
    UnloadImage(img);
    return t;
}

// Outline of a sign plate in its own plane (y right as seen by the driver, z up), half size h.
std::vector<std::pair<double, double>> signOutline(ids::ControlKind k, double h) {
    std::vector<std::pair<double, double>> o;
    auto ngon = [&](int n, double r, double rot) { for (int i = 0; i < n; ++i) { double a = rot + 2 * kPi * i / n; o.push_back({r * std::cos(a), r * std::sin(a)}); } };
    switch (k) {
        case ids::ControlKind::Stop: ngon(8, h * 1.08, kPi / 8); break;
        case ids::ControlKind::GiveWay: o = {{-h * 0.62, h * 0.70}, {h * 0.62, h * 0.70}, {0, -h * 0.66}}; break;
        case ids::ControlKind::PedCrossing: o = {{-h, -h}, {h, -h}, {h, h}, {-h, h}}; break;
        default: ngon(36, h, 0); break;
    }
    return o;
}
}  // namespace

struct VehicleArt::ControlsMeshes {
    Mesh fixed{};                      // poles, plates' backs, signal housings, road markings (world space)
    bool hasFixed = false;
    std::map<std::pair<int, int>, Texture2D> tex;    // (kind, value) -> face texture
    std::map<int, Mesh> faces;                      // kind -> textured face (local: faces +x, centred at the origin)
    Mesh lampOn[3]{}, lampOff[3]{};                 // red, amber, green lenses (local to the head)
    Texture2D matTex{};
    ~ControlsMeshes() {
        if (hasFixed) UnloadMesh(fixed);
        for (auto& t : tex) UnloadTexture(t.second);
        for (auto& f : faces) UnloadMesh(f.second);
        for (int i = 0; i < 3; ++i) { if (lampOn[i].vertexCount) UnloadMesh(lampOn[i]); if (lampOff[i].vertexCount) UnloadMesh(lampOff[i]); }
        if (matTex.id) UnloadTexture(matTex);
    }
};

void VehicleArt::drawControls(Renderer& r, const ids::Terrain& T, double signalTime, double time, const Vec3& eye, const Vec3& fwd, double range) {
    const ids::TrafficControls& tc = T.controls();
    if (tc.empty()) return;
    const double kPlateH = 0.375, kSignZ = 2.05, kHeadZ = 2.95;
    if (!ctl_ || ctlTerrain_ != &T || ctlCount_ != tc.controls().size()) {
        ctl_ = std::make_unique<ControlsMeshes>();
        ctlTerrain_ = &T; ctlCount_ = tc.controls().size();
        MeshData m;
        Color pole = rgb(150, 152, 155), white = rgb(236, 236, 232), dark = rgb(24, 24, 24), back = rgb(120, 122, 126);
        auto ground = [&](double x, double y) { return T.height(x, y) + 0.025; };
        auto flatQuad = [&](Vec3 a, Vec3 b, Vec3 c, Vec3 d) {   // road marking, counter-clockwise from above
            a.z = ground(a.x, a.y); b.z = ground(b.x, b.y); c.z = ground(c.x, c.y); d.z = ground(d.x, d.y);
            Vec3 n = (b - a).cross(c - a);
            if (n.z < 0) std::swap(b, d);
            m.quad(a, b, c, d, white, 0.55f, 0);
        };
        auto bar = [&](Vec3 a, Vec3 b, double w, double back) {   // marking strip from a to b, w wide, set back along -dir
            Vec3 ab = b - a; ab.z = 0;
            double L = ab.length(); if (L < 1e-3) return;
            Vec3 t = ab / L, n{-t.y, t.x, 0};
            (void)n;
            Vec3 off = Vec3{0, 0, 0};
            (void)off;
            Vec3 d = back > 0 ? Vec3{t.y, -t.x, 0} : Vec3{-t.y, t.x, 0};
            double bb = std::fabs(back);
            flatQuad(a + d * bb, b + d * bb, b + d * (bb + w), a + d * (bb + w));
        };
        for (const auto& c : tc.controls()) {
            Vec3 hd{std::cos(c.heading), std::sin(c.heading), 0};
            // markings
            for (const auto& ln : c.lines) {
                // direction "back" (against travel) relative to the line a->b
                Vec3 ab = ln.b - ln.a; ab.z = 0;
                double side = (Vec3{ab.y, -ab.x, 0}).dot(hd) < 0 ? 1 : -1;   // +1: (t.y,-t.x) points against travel
                if (c.kind == ids::ControlKind::Signal || c.kind == ids::ControlKind::Stop) bar(ln.a, ln.b, 0.3, side * 0.0);
                else if (c.kind == ids::ControlKind::GiveWay) {
                    Vec3 t = ab / std::max(1e-6, ab.length());
                    for (double u = 0.1; u + 0.6 <= ab.length(); u += 0.9)
                        for (double o : {0.0, 0.5}) bar(ln.a + t * u, ln.a + t * (u + 0.6), 0.2, side * (o + 1e-3));
                }
            }
            if (c.kind == ids::ControlKind::PedCrossing && !c.lines.empty()) {
                // zebra: stripes along the traffic direction across every lane
                Vec3 ab = c.lines[0].b - c.lines[0].a; ab.z = 0;
                Vec3 t = ab / std::max(1e-6, ab.length());
                Vec3 o = (c.lines[0].a + c.lines[0].b) * 0.5;
                double lo = 1e9, hi = -1e9;
                for (const auto& ln : c.lines) for (const Vec3& p : {ln.a, ln.b}) { double u = (p - o).dot(t); lo = std::min(lo, u); hi = std::max(hi, u); }
                Vec3 along{-t.y, t.x, 0};
                for (double u = lo + 0.3; u + 0.6 <= hi; u += 1.2) {
                    Vec3 p0 = o + t * u, p1 = o + t * (u + 0.6);
                    flatQuad(p0 - along * 2.0, p1 - along * 2.0, p1 + along * 2.0, p0 + along * 2.0);
                }
            }
            if (c.kind == ids::ControlKind::PedCrossing) {
                // posts on both kerbs with signs facing each way (pole only here; faces drawn per frame)
            }
            double gz = T.height(c.pos.x, c.pos.y);
            Vec3 base{c.pos.x, c.pos.y, gz};
            if (c.kind == ids::ControlKind::Signal) {
                m.cyl(base, base + Vec3{0, 0, kHeadZ + 0.6}, 0.07, 0.06, 12, pole, 0.45f, 0.7f);
                Mat3 R = Mat3::rotZ(c.heading + kPi);   // local +x faces the approaching traffic
                Vec3 hc = base + R * Vec3{0.0, 0, kHeadZ};
                m.box(hc, {0.13, 0.19, 0.52}, R, dark, 0.6f, 0);                                  // housing
                m.box(hc + R * Vec3{-0.12, 0, 0}, {0.01, 0.34, 0.68}, R, dark, 0.8f, 0);         // backplate
                m.box(hc + R * Vec3{-0.12, 0, 0}, {0.008, 0.355, 0.695}, R, white, 0.5f, 0);    // reflective border
                for (int i = 0; i < 3; ++i) {
                    Vec3 lc = hc + R * Vec3{0.2, 0, 0.32 - 0.32 * i + 0.11};
                    m.box(lc, {0.08, 0.15, 0.012}, R, dark, 0.6f, 0);                               // visor
                }
            } else {
                double topZ = kSignZ + kPlateH;
                std::vector<double> sides = {c.heading + kPi};
                if (c.kind == ids::ControlKind::PedCrossing) sides.push_back(c.heading);
                m.cyl(base, base + Vec3{0, 0, topZ + (c.kind == ids::ControlKind::PedCrossing ? 0.1 : 0.0)}, 0.035, 0.035, 10, pole, 0.45f, 0.7f);
                if (c.kind != ids::ControlKind::PedCrossing) {
                    // plain metal back of the plate
                    Mat3 R = Mat3::rotZ(c.heading + kPi);
                    auto o = signOutline(c.kind, kPlateH);
                    Vec3 ctr = base + R * Vec3{0.04, 0, kSignZ};
                    for (std::size_t i = 0; i < o.size(); ++i) {
                        auto a = o[i], b = o[(i + 1) % o.size()];
                        Vec3 pa = base + R * Vec3{0.04, a.first, kSignZ + a.second}, pb = base + R * Vec3{0.04, b.first, kSignZ + b.second};
                        Vec3 n = (pa - ctr).cross(pb - ctr);
                        Vec3 want = R * Vec3{-1, 0, 0};
                        if (n.dot(want) > 0) m.tri(ctr, pa, pb, back, 0.4f, 0.8f); else m.tri(ctr, pb, pa, back, 0.4f, 0.8f);
                    }
                }
            }
        }
        if (m.count()) { ctl_->fixed = m.upload(); ctl_->hasFixed = true; }
        // lamp lenses (local head frame: +x towards traffic)
        Color on[3] = {rgb(255, 18, 8, kSignalLamp), rgb(255, 150, 10, kSignalLamp), rgb(30, 255, 140, kSignalLamp)};
        Color off[3] = {rgb(60, 12, 10), rgb(60, 40, 8), rgb(10, 50, 30)};
        for (int i = 0; i < 3; ++i) {
            Vec3 lc{0.132, 0, 0.32 - 0.32 * i};
            MeshData a, b;
            a.cyl(lc, lc + Vec3{0.012, 0, 0}, 0.105, 0.1, 20, on[i], 0.2f, 0);
            b.cyl(lc, lc + Vec3{0.012, 0, 0}, 0.105, 0.1, 20, off[i], 0.15f, 0);
            ctl_->lampOn[i] = a.upload(); ctl_->lampOff[i] = b.upload();
        }
        Image mi = GenImageColor(1, 1, Color{150, 0, 0, 0});   // roughness 0.6, not metal, no paint, no lamp
        ctl_->matTex = LoadTextureFromImage(mi); UnloadImage(mi);
    }
    // ---- per frame
    r.setMode(kVertexMaterial);
    rlDisableBackfaceCulling();   // thin plates and boxes are seen from both sides
    if (ctl_->hasFixed) DrawMesh(ctl_->fixed, r.vertexMaterial(), toMatrix(Mat3{}, {0, 0, 0}));
    rlEnableBackfaceCulling();
    auto visible = [&](const Vec3& p) {
        Vec3 d = p - eye; d.z = 0;
        if (d.length() > range) return false;
        return !(fwd.length2() > 0.5 && d.dot(fwd) < -5.0);
    };
    for (std::size_t ci = 0; ci < tc.controls().size(); ++ci) {
        const auto& c = tc.controls()[ci];
        if (!visible(c.pos)) continue;
        double gz = T.height(c.pos.x, c.pos.y);
        if (c.kind == ids::ControlKind::Signal) {
            ids::Aspect a = tc.aspect(static_cast<int>(ci), signalTime);
            bool lit[3] = {a == ids::Aspect::Red, a == ids::Aspect::Amber || (a == ids::Aspect::FlashingAmber && std::fmod(time, 1.0) < 0.5), a == ids::Aspect::Green};
            Mat3 R = Mat3::rotZ(c.heading + kPi);
            Matrix M = toMatrix(R, Vec3{c.pos.x, c.pos.y, gz} + R * Vec3{0.0, 0, kHeadZ + 0.11});
            r.setMode(kVertexMaterial);
            for (int i = 0; i < 3; ++i) DrawMesh(lit[i] ? ctl_->lampOn[i] : ctl_->lampOff[i], r.vertexMaterial(), M);
            continue;
        }
        int value = c.kind == ids::ControlKind::SpeedLimit ? static_cast<int>(std::lround(c.value)) : 0;
        auto key = std::make_pair(static_cast<int>(c.kind), value);
        auto it = ctl_->tex.find(key);
        if (it == ctl_->tex.end()) it = ctl_->tex.emplace(key, signTexture(c.kind, value)).first;
        auto fit = ctl_->faces.find(static_cast<int>(c.kind));
        if (fit == ctl_->faces.end()) {
            MeshData f;
            auto o = signOutline(c.kind, kPlateH);
            Color k = rgb(255, 255, 255);
            auto V2 = [&](double y, double z) { return Vec3{0, y, z}; };
            auto uv = [&](double y, double z, float& u, float& v) { u = static_cast<float>(0.5 + y / (2 * kPlateH)); v = static_cast<float>(0.5 - z / (2 * kPlateH)); };
            for (std::size_t i = 0; i < o.size(); ++i) {
                auto a = o[i], b = o[(i + 1) % o.size()];
                Vec3 p0 = V2(0, 0), p1 = V2(a.first, a.second), p2 = V2(b.first, b.second);
                if ((p1 - p0).cross(p2 - p0).x < 0) std::swap(p1, p2);
                float u, v;
                Vec3 n{1, 0, 0};
                uv(p0.y, p0.z, u, v); f.vert(p0, n, u, v, k);
                uv(p1.y, p1.z, u, v); f.vert(p1, n, u, v, k);
                uv(p2.y, p2.z, u, v); f.vert(p2, n, u, v, k);
            }
            fit = ctl_->faces.emplace(static_cast<int>(c.kind), f.upload()).first;
        }
        r.setMode(kTextured);
        r.setPaint(WHITE, 0, 0);
        r.setLamps(0, 0, 0, 0, 0);
        std::vector<double> yaws = {c.heading + kPi};
        if (c.kind == ids::ControlKind::PedCrossing) yaws.push_back(c.heading);
        for (double yaw : yaws) {
            Mat3 R = Mat3::rotZ(yaw);
            DrawMesh(fit->second, r.material(it->second, ctl_->matTex), toMatrix(R, Vec3{c.pos.x, c.pos.y, gz + kSignZ} + R * Vec3{0.045, 0, 0}));   // in front of the post
        }
    }
    r.setMode(kVertexMaterial);
}

}  // namespace ids_render
