// IDS Engine - basic 3D math types.
// Coordinate convention (world): X east, Y north, Z up. Right-handed. SI units.
// Vehicle body frame: x forward, y left, z up.
#pragma once
#include <cmath>
#include <algorithm>

namespace ids {

constexpr double kPi = 3.14159265358979323846;
constexpr double kGravity = 9.80665;

struct Vec3 {
    double x = 0, y = 0, z = 0;
    constexpr Vec3() = default;
    constexpr Vec3(double x_, double y_, double z_) : x(x_), y(y_), z(z_) {}
    Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator-() const { return {-x, -y, -z}; }
    Vec3 operator*(double s) const { return {x * s, y * s, z * s}; }
    Vec3 operator/(double s) const { return {x / s, y / s, z / s}; }
    Vec3& operator+=(const Vec3& o) { x += o.x; y += o.y; z += o.z; return *this; }
    Vec3& operator-=(const Vec3& o) { x -= o.x; y -= o.y; z -= o.z; return *this; }
    Vec3& operator*=(double s) { x *= s; y *= s; z *= s; return *this; }
    double dot(const Vec3& o) const { return x * o.x + y * o.y + z * o.z; }
    Vec3 cross(const Vec3& o) const { return {y * o.z - z * o.y, z * o.x - x * o.z, x * o.y - y * o.x}; }
    double length() const { return std::sqrt(x * x + y * y + z * z); }
    double length2() const { return x * x + y * y + z * z; }
    Vec3 normalized() const { double l = length(); return l > 1e-12 ? (*this) / l : Vec3{0, 0, 0}; }
};
inline Vec3 operator*(double s, const Vec3& v) { return v * s; }

// 3x3 rotation matrix, columns are the body axes expressed in world coordinates.
struct Mat3 {
    Vec3 c0{1, 0, 0}, c1{0, 1, 0}, c2{0, 0, 1};
    Vec3 operator*(const Vec3& v) const { return c0 * v.x + c1 * v.y + c2 * v.z; }  // body -> world
    Vec3 transposeMul(const Vec3& v) const { return {c0.dot(v), c1.dot(v), c2.dot(v)}; }  // world -> body
    static Mat3 rotZ(double a) {
        Mat3 m; double c = std::cos(a), s = std::sin(a);
        m.c0 = {c, s, 0}; m.c1 = {-s, c, 0}; m.c2 = {0, 0, 1}; return m;
    }
    static Mat3 rotY(double a) {
        Mat3 m; double c = std::cos(a), s = std::sin(a);
        m.c0 = {c, 0, -s}; m.c1 = {0, 1, 0}; m.c2 = {s, 0, c}; return m;
    }
    Mat3 operator*(const Mat3& o) const { Mat3 r; r.c0 = (*this) * o.c0; r.c1 = (*this) * o.c1; r.c2 = (*this) * o.c2; return r; }
};

inline double clamp(double v, double lo, double hi) { return std::max(lo, std::min(hi, v)); }
inline double sign(double v) { return v > 0 ? 1.0 : (v < 0 ? -1.0 : 0.0); }
inline double lerp(double a, double b, double t) { return a + (b - a) * t; }
inline double deg2rad(double d) { return d * kPi / 180.0; }
inline double rad2deg(double r) { return r * 180.0 / kPi; }
inline double wrapAngle(double a) { while (a > kPi) a -= 2 * kPi; while (a < -kPi) a += 2 * kPi; return a; }

// Piecewise-linear lookup table y(x); x must be ascending.
struct Curve {
    std::size_t n = 0;
    double xs[64]{}, ys[64]{};
    void add(double x, double y) { if (n < 64) { xs[n] = x; ys[n] = y; ++n; } }
    double eval(double x) const {
        if (n == 0) return 0;
        if (x <= xs[0]) return ys[0];
        if (x >= xs[n - 1]) return ys[n - 1];
        for (std::size_t i = 1; i < n; ++i)
            if (x <= xs[i]) { double t = (x - xs[i - 1]) / (xs[i] - xs[i - 1]); return lerp(ys[i - 1], ys[i], t); }
        return ys[n - 1];
    }
    double maxY() const { double m = -1e300; for (std::size_t i = 0; i < n; ++i) m = std::max(m, ys[i]); return m; }
};

}  // namespace ids
