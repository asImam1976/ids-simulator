// IDS viewer - weather and light effects. See weather_fx.h.
#include "weather_fx.h"
#include <algorithm>
#include <cmath>
#include "raymath.h"
#include "rlgl.h"

namespace ids_render {

using ids::Vec3;

static float sm(float e0, float e1, float x) { float t = std::clamp((x - e0) / (e1 - e0), 0.f, 1.f); return t * t * (3 - 2 * t); }
static Vector3 mix3(Vector3 a, Vector3 b, float t) { return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t}; }
static Vector3 mul3(Vector3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
static Vec3 camWorld(const Camera3D& c) { return {c.position.x, -c.position.z, c.position.y}; }

void WeatherFx::init(int quality) {
    quality_ = quality;
    rain_.resize(quality >= 2 ? 2600 : quality == 1 ? 1500 : 600);
    for (auto& d : rain_) d.p = {(rnd() - 0.5f) * 36.f, rnd() * 18.f - 4.f, (rnd() - 0.5f) * 36.f};
    spray_.reserve(600);
}

void WeatherFx::buildLamps(const ids::Terrain& t) {
    lamps_.clear();
    for (const auto& l : t.streetLights()) lamps_.push_back({{l.pos.x, l.pos.y, t.height(l.pos.x, l.pos.y)}, l.height});
    if (!t.streetLights().empty()) return;
    // A road tagged lit=yes without lamp positions: draw lamps every 35 m along its right edge.
    for (const auto& r : t.roads()) {
        if (!r.lit) continue;
        double carry = 17.5;
        for (std::size_t i = 1; i < r.points.size(); ++i) {
            Vec3 a = r.points[i - 1], b = r.points[i];
            Vec3 d = b - a; d.z = 0;
            double len = d.length();
            if (len < 1e-3) continue;
            Vec3 dir = d / len, right{dir.y, -dir.x, 0};
            for (double s = carry; s < len; s += 35.0) {
                Vec3 p = a + dir * s + right * (r.widths[i] * 0.5 + 1.2);
                lamps_.push_back({{p.x, p.y, t.height(p.x, p.y)}, 8.0});
                carry = s + 35.0 - len;
            }
            if (carry >= len) carry -= len;
        }
    }
}

void WeatherFx::emitSpray(const Vec3& at, const Vec3& vel, double speed, double wet, float rate, double dt) {
    std::size_t cap = quality_ >= 2 ? 600 : quality_ == 1 ? 320 : 120;
    double n = rate * speed * wet * dt;
    sprayCarry_ += n;
    while (sprayCarry_ >= 1.0) {
        sprayCarry_ -= 1.0;
        if (spray_.size() >= cap) return;
        Spray s;
        s.p = toRl(at.x + (rnd() - 0.5) * 0.3, at.y + (rnd() - 0.5) * 0.3, at.z + 0.15);
        Vector3 v = toRl(vel.x * 0.35, vel.y * 0.35, 0);
        v.x += (rnd() - 0.5f) * 2.0f; v.z += (rnd() - 0.5f) * 2.0f; v.y = 0.6f + rnd() * 1.6f;
        s.v = v; s.age = 0; s.life = 0.6f + rnd() * 0.7f; s.size = 0.25f + rnd() * 0.25f;
        spray_.push_back(s);
    }
}

void WeatherFx::update(const ids::Session& s, int own, const Camera3D& cam, double dt, bool driverView) {
    const ids::Environment& e = s.env;
    float fdt = static_cast<float>(dt);
    // camera motion (rain streaks lean with it; the drop box travels with the camera)
    Vector3 camVel{0, 0, 0};
    if (haveCam_ && dt > 0) camVel = Vector3Scale(Vector3Subtract(cam.position, lastCam_), 1.f / fdt);
    if (Vector3Length(camVel) > 80) camVel = {0, 0, 0};
    lastCam_ = cam.position; haveCam_ = true;
    // rain: the drop field is stored relative to the camera; drops fall and drift back as it moves
    if (e.rain > 0) {
        float fall = 8.5f;
        for (auto& d : rain_) {
            d.p.y -= fall * fdt;
            d.p.x -= camVel.x * fdt; d.p.z -= camVel.z * fdt; d.p.y -= camVel.y * fdt;
            if (d.p.y < -4.f) { d.p.y += 18.f; d.p.x = (rnd() - 0.5f) * 36.f; d.p.z = (rnd() - 0.5f) * 36.f; }
            if (d.p.x < -18.f) d.p.x += 36.f; else if (d.p.x > 18.f) d.p.x -= 36.f;
            if (d.p.z < -18.f) d.p.z += 36.f; else if (d.p.z > 18.f) d.p.z -= 36.f;
        }
    }
    // spray from tyres on a wet road
    for (auto& p : spray_) {
        p.age += fdt;
        p.v.y -= 2.5f * fdt;
        p.v = Vector3Scale(p.v, std::pow(0.35f, fdt));
        p.p = Vector3Add(p.p, Vector3Scale(p.v, fdt));
        p.size += 1.4f * fdt;
    }
    spray_.erase(std::remove_if(spray_.begin(), spray_.end(), [](const Spray& p) { return p.age >= p.life; }), spray_.end());
    double wet = s.world.terrain.wetness();
    if (wet > 0.25 && dt > 0) {
        Vec3 eye = camWorld(cam);
        for (std::size_t i = 0; i < s.world.vehicles.size(); ++i) {
            if (quality_ == 0 && static_cast<int>(i) != own) continue;
            const ids::Vehicle& v = *s.world.vehicles[i];
            double spd = v.telemetry().speed;
            if (spd < 7 || (v.position() - eye).length() > 80) continue;
            for (const auto& w : v.wheels()) emitSpray(w.contactPoint, v.telemetry().velocity, spd, wet, quality_ >= 2 ? 1.4f : 0.8f, dt / std::max<std::size_t>(1, v.wheels().size() / 2));
        }
        if (quality_ >= 1)
            for (const auto& c : s.traffic.vehicles()) {
                if (!c.active || c.speed < 7) continue;
                if ((c.pos - eye).length() > 60) continue;
                double cs = std::cos(c.yaw), sn = std::sin(c.yaw);
                for (double side : {-1.0, 1.0}) {
                    Vec3 at{c.pos.x - cs * c.length * 0.32 - sn * side * c.width * 0.4, c.pos.y - sn * c.length * 0.32 + cs * side * c.width * 0.4, s.world.terrain.height(c.pos.x, c.pos.y)};
                    emitSpray(at, {cs * c.speed, sn * c.speed, 0}, c.speed, wet, 1.6f, dt);
                }
            }
    }
    // wipers (driver's own vehicle)
    const ids::Vehicle& me = *s.world.vehicles[static_cast<std::size_t>(own)];
    int mode = me.lastInputs().wipers;
    wiperPrev_ = wiperAngle_;
    if (mode > 0 || wiperAngle_ > 0.5f) {
        float period = mode == 3 ? 0.75f : 1.25f;
        float cycle = mode == 1 ? 5.0f : period;          // intermittent: one sweep, then a pause
        wiperPhase_ += fdt;
        if (wiperPhase_ > cycle) wiperPhase_ -= cycle;
        if (mode == 0 && wiperPhase_ > period) wiperPhase_ = 0;
        float ph = wiperPhase_ < period ? wiperPhase_ / period : 0.f;
        wiperAngle_ = 115.f * 0.5f * (1 - std::cos(ph * 2 * PI));
    } else { wiperAngle_ = 0; wiperPhase_ = 0; }
    // drops on the windscreen
    if (driverView) {
        float speed = static_cast<float>(me.telemetry().speed);
        screenCarry_ += (e.rain * (60.0 + speed * 4.0) + (wet > 0.4 ? 6.0 : 0.0) * (spray_.size() > 20 ? 1 : 0)) * dt;
        std::size_t cap = quality_ >= 1 ? 260 : 120;
        while (screenCarry_ >= 1.0) {
            screenCarry_ -= 1.0;
            if (screen_.size() >= cap) screen_.erase(screen_.begin());
            screen_.push_back({rnd(), rnd() * 0.62f, 0.0012f + rnd() * 0.0032f, 0.f});
        }
        for (auto& d : screen_) { d.a += fdt; d.y += fdt * speed * 0.0016f * (0.5f + d.r * 80.f); }   // the airflow pushes drops up
        screen_.erase(std::remove_if(screen_.begin(), screen_.end(), [](const ScreenDrop& d) { return d.y < -0.02f || d.y > 0.75f || d.a > 40.f; }), screen_.end());
    } else screen_.clear();
}

void WeatherFx::setupView(Renderer& fx, const ids::Session& s, int own, const Camera3D& cam, bool detail) {
    const ids::Environment& e = s.env;
    Environment& R = fx.env;
    double se, sn, su; e.sunDirection(se, sn, su);
    float el = static_cast<float>(e.sunElevationDeg());
    float day = static_cast<float>(e.daylight());
    float vis = static_cast<float>(e.visibilityM());
    float rain = static_cast<float>(e.rain);
    daylight_ = day;
    // sun: keep the shadow direction above the horizon; the light itself fades out at sunset
    Vector3 sd = toRl(se, sn, std::max(su, 0.08));
    R.sunDir = Vector3Normalize(sd);
    float overcast = std::clamp(rain * 2.f, 0.f, 1.f) * 0.85f;
    float murk = std::exp(-500.f / std::max(vis, 20.f)) / std::exp(-0.025f);    // 1 when clear
    Vector3 warm = mix3({1.0f, 0.52f, 0.25f}, {1.0f, 0.96f, 0.9f}, sm(0.f, 25.f, el));
    float sunK = sm(-1.f, 9.f, el) * (1 - overcast) * std::clamp(murk, 0.f, 1.f);
    R.sunColor = mul3(Vector3{8.3f * warm.x, 8.0f * warm.y, 7.5f * warm.z}, sunK);
    // sky light: day blue, overcast grey, warm twilight band, dark night
    float moon = static_cast<float>(e.moonlight) * (1 - sm(0.f, 0.3f, day));   // moonlight matters only at night
    float amb = 0.012f + 0.988f * day + 0.03f * moon;
    ambient_ = amb * (1 - 0.45f * overcast);
    Vector3 zen = mix3({0.10f, 0.26f, 0.72f}, {0.42f, 0.45f, 0.5f}, overcast);
    Vector3 hor = mix3({0.52f, 0.64f, 0.80f}, {0.55f, 0.57f, 0.6f}, overcast);
    float twi = sm(-7.f, -1.f, el) * (1 - sm(2.f, 9.f, el)) * (1 - overcast);
    hor = Vector3Add(mul3(hor, ambient_), mul3({0.55f, 0.27f, 0.12f}, twi * 0.6f));
    zen = Vector3Add(mul3(zen, ambient_), mul3({0.05f, 0.04f, 0.10f}, twi * 0.5f));
    if (day < 0.05f) { zen = Vector3Add(zen, {0.001f, 0.002f, 0.006f}); hor = Vector3Add(hor, {0.008f, 0.008f, 0.011f}); }   // night sky and town glow
    if (moon > 0) { zen = Vector3Add(zen, mul3({0.005f, 0.007f, 0.012f}, moon * (1 - overcast))); hor = Vector3Add(hor, mul3({0.006f, 0.008f, 0.011f}, moon * (1 - overcast))); }
    R.zenith = zen; R.horizon = hor;
    R.groundAmb = mul3({0.20f, 0.19f, 0.15f}, ambient_);
    // fog, harmattan dust and rain murk
    float wf = e.fogM > 0 ? 1.f / static_cast<float>(e.fogM) : 0.f, wh = e.hazeM > 0 ? 1.f / static_cast<float>(e.hazeM) : 0.f;
    float wr = rain > 0 ? 1.f / (6000.f * std::exp(-3.3f * rain)) : 0.f;
    float wsum = wf + wh + wr;
    Vector3 wcol = hor;
    if (wsum > 0) {
        Vector3 c = Vector3Add(Vector3Add(mul3({0.66f, 0.69f, 0.72f}, wf), mul3({0.80f, 0.62f, 0.40f}, wh)), mul3({0.44f, 0.47f, 0.52f}, wr));
        c = mul3(c, ambient_ / wsum);
        wcol = mix3(hor, c, std::clamp(wsum * 1500.f, 0.f, 1.f));
    }
    R.fogColor = wcol;
    R.fog = std::max(0.0009f, 3.6f / std::max(vis, 20.f));
    R.skyFog = std::clamp((1.f - std::exp(-2400.f / std::max(vis, 20.f)) - 0.11f) / 0.89f, 0.f, 1.f);
    R.exposure = (0.8f + 1.5f * (1.f - std::sqrt(day))) * (1.f + 0.25f * overcast) * nvgGain_;
    R.wet = static_cast<float>(s.world.terrain.wetness());

    // ---- local lights: own headlights first, then the nearest other lamps
    R.numLights = 0;
    R.fogGlow = {0, 0, 0};
    bool lightsMatter = day < 0.6f || vis < 600.f;
    if (!lightsMatter) return;
    auto add = [&](const LocalLight& L) { if (R.numLights < kMaxLights) R.lights[R.numLights++] = L; };
    const Vector3 head{1.0f, 0.95f, 0.86f};
    auto beams = [&](const ids::Vehicle& v, bool full) {
        const auto& in = v.lastInputs();
        const auto& p = v.profile();
        if (in.blackout) {   // hooded blackout drive lamp: one dim, wide, short pool of light low on the left front
            Vec3 c = v.bodyToWorld({p.length / 2 - 0.05, p.width / 2 - 0.25, std::min(0.9, 0.3 * p.height + 0.1)});
            Vec3 f = v.frame() * Vec3{1, 0, -0.12};
            LocalLight L; L.pos = toRl(c.x, c.y, c.z); L.dir = Vector3Normalize(toRl(f.x, f.y, f.z));
            L.color = mul3({1.0f, 0.93f, 0.8f}, full ? 22.f : 14.f); L.range = 28; L.cosCone = std::cos(50.f * DEG2RAD); L.dipped = true;
            add(L);
            return;
        }
        if (!in.headlights) return;
        double z = std::min(1.15, 0.38 * p.height + 0.12), y = p.width / 2 - 0.32, x = p.length / 2 - 0.05;
        Vec3 fwdLow = v.frame() * Vec3{1, 0, -0.04}, fwdHigh = v.frame() * Vec3{1, 0, -0.006};
        if (full) {
            for (double side : {-1.0, 1.0}) {
                LocalLight L; L.pos = toRl(v.bodyToWorld({x, side * y, z}).x, v.bodyToWorld({x, side * y, z}).y, v.bodyToWorld({x, side * y, z}).z);
                L.dir = Vector3Normalize(toRl(fwdLow.x, fwdLow.y, fwdLow.z)); L.color = mul3(head, 420.f); L.range = 75; L.cosCone = std::cos(38.f * DEG2RAD); L.dipped = true;
                add(L);
            }
            if (in.highBeam) {
                Vec3 c = v.bodyToWorld({x, 0, z});
                LocalLight L; L.pos = toRl(c.x, c.y, c.z); L.dir = Vector3Normalize(toRl(fwdHigh.x, fwdHigh.y, fwdHigh.z));
                L.color = mul3(head, 2600.f); L.range = 170; L.cosCone = std::cos(13.f * DEG2RAD); add(L);
            }
            if (in.fogLights) {
                Vec3 c = v.bodyToWorld({x, 0, 0.42});
                LocalLight L; L.pos = toRl(c.x, c.y, c.z); L.dir = Vector3Normalize(toRl(fwdLow.x, fwdLow.y, fwdLow.z - 0.03));
                L.color = mul3(head, 160.f); L.range = 30; L.cosCone = std::cos(50.f * DEG2RAD); L.dipped = true; add(L);
            }
        } else {
            Vec3 c = v.bodyToWorld({x, 0, z});
            LocalLight L; L.pos = toRl(c.x, c.y, c.z); L.dir = Vector3Normalize(toRl(in.highBeam ? fwdHigh.x : fwdLow.x, in.highBeam ? fwdHigh.y : fwdLow.y, in.highBeam ? fwdHigh.z : fwdLow.z));
            L.color = mul3(head, in.highBeam ? 2000.f : 700.f); L.range = in.highBeam ? 140 : 65; L.cosCone = std::cos((in.highBeam ? 14.f : 30.f) * DEG2RAD); L.dipped = !in.highBeam;
            add(L);
        }
    };
    const ids::Vehicle& me = *s.world.vehicles[static_cast<std::size_t>(own)];
    beams(me, true);
    if (me.lastInputs().headlights) {
        float k = (1 - day) * std::clamp(1.f - vis / 2500.f, 0.f, 1.f) * (me.lastInputs().highBeam ? 1.8f : 1.f);
        R.fogGlow = mul3(head, 0.06f * k);
    }
    // candidates: other trainees' and AI headlights, street lamps (by distance to the camera)
    struct Cand { double d; int kind; int idx; };
    std::vector<Cand> cands;
    Vec3 eye = camWorld(cam);
    for (std::size_t i = 0; i < s.world.vehicles.size(); ++i) {
        if (static_cast<int>(i) == own || !(s.world.vehicles[i]->lastInputs().headlights || s.world.vehicles[i]->lastInputs().blackout)) continue;
        double d = (s.world.vehicles[i]->position() - eye).length();
        if (d < 150) cands.push_back({d, 0, static_cast<int>(i)});
    }
    if (s.traffic.headlightsOn())
        for (std::size_t i = 0; i < s.traffic.vehicles().size(); ++i) {
            const auto& c = s.traffic.vehicles()[i];
            if (!c.active) continue;
            double d = (c.pos - eye).length();
            if (d < 120) cands.push_back({d, 1, static_cast<int>(i)});
        }
    bool lampsOn = e.streetLightsOn();
    if (lampsOn)
        for (std::size_t i = 0; i < lamps_.size(); ++i) {
            double d = (lamps_[i].pos - eye).length();
            if (d < 140) cands.push_back({d * 0.8, 2, static_cast<int>(i)});   // lamps light a wider area: prefer them a little
        }
    std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.d < b.d; });
    int budget = quality_ >= 2 ? kMaxLights : quality_ == 1 ? 8 : 4;
    if (!detail) budget = std::min(budget, 4);
    for (const auto& c : cands) {
        if (R.numLights >= budget) break;
        if (c.kind == 0) beams(*s.world.vehicles[static_cast<std::size_t>(c.idx)], false);
        else if (c.kind == 1) {
            const auto& tv = s.traffic.vehicles()[static_cast<std::size_t>(c.idx)];
            double cs = std::cos(tv.yaw), snn = std::sin(tv.yaw), gz = s.world.terrain.height(tv.pos.x, tv.pos.y);
            LocalLight L; L.pos = toRl(tv.pos.x + cs * tv.length * 0.5, tv.pos.y + snn * tv.length * 0.5, gz + std::min(1.1, tv.height * 0.45));
            L.dir = Vector3Normalize(toRl(cs, snn, -0.04)); L.color = mul3(head, tv.kind == 2 ? 250.f : 650.f); L.range = 60; L.cosCone = std::cos(30.f * DEG2RAD); L.dipped = true;
            add(L);
        } else {
            const Lamp& lp = lamps_[static_cast<std::size_t>(c.idx)];
            LocalLight L; L.pos = toRl(lp.pos.x, lp.pos.y, lp.pos.z + lp.height); L.dir = {0, -1, 0};
            L.color = mul3(lampColor_, 190.f); L.range = 34; L.cosCone = std::cos(68.f * DEG2RAD);
            add(L);
        }
    }
}

void WeatherFx::drawLamps(Renderer& fx, const ids::Terrain& t, const Camera3D& cam, bool on) {
    (void)t;
    if (lamps_.empty()) return;
    fx.setMode(kFlat);
    Vec3 eye = camWorld(cam);
    const unsigned char headA = on ? 216 : 255;
    for (const auto& l : lamps_) {
        double d = (l.pos - eye).length();
        if (d > 260) continue;
        Vector3 base = toRl(l.pos.x, l.pos.y, l.pos.z), top = toRl(l.pos.x, l.pos.y, l.pos.z + l.height + 0.3);
        DrawCylinderEx(base, top, 0.09f, 0.06f, d < 60 ? 8 : 5, {110, 112, 116, 255});
        Vector3 head = toRl(l.pos.x, l.pos.y, l.pos.z + l.height);
        Color hc = on ? Color{255, 225, 170, headA} : Color{60, 62, 66, 255};
        DrawCube(head, 0.55f, 0.14f, 0.3f, hc);
    }
}

void WeatherFx::drawOverlays3D(const ids::Session& s, int own, const Camera3D& cam, bool detail, bool driverView) {
    const ids::Environment& e = s.env;
    Vector3 right = Vector3Normalize(Vector3CrossProduct(Vector3Subtract(cam.target, cam.position), cam.up));
    Vector3 up = Vector3Normalize(Vector3CrossProduct(right, Vector3Subtract(cam.target, cam.position)));
    rlDrawRenderBatchActive();
    rlDisableDepthMask();
    // ---- glare around lamps at night (additive soft discs, hidden behind solid objects)
    if (daylight_ < 0.5f) {
        float k = std::min(1.f, (0.5f - daylight_) * 2.f * nvgGain_);
        const float bloom = nvgGain_ > 1.f ? 2.2f : 1.f;   // an image intensifier blooms every lamp into a halo
        BeginBlendMode(BLEND_ADDITIVE);
        rlDisableBackfaceCulling();   // the discs face the camera whichever way round they were wound
        Vec3 eye = camWorld(cam);
        auto glare = [&](Vector3 p, float size, Color c) {
            size *= bloom;
            const int seg = 12;
            rlBegin(RL_TRIANGLES);
            for (int i = 0; i < seg; ++i) {
                float a0 = 2 * PI * i / seg, a1 = 2 * PI * (i + 1) / seg;
                Vector3 p0 = Vector3Add(p, Vector3Add(Vector3Scale(right, std::cos(a0) * size), Vector3Scale(up, std::sin(a0) * size)));
                Vector3 p1 = Vector3Add(p, Vector3Add(Vector3Scale(right, std::cos(a1) * size), Vector3Scale(up, std::sin(a1) * size)));
                rlColor4ub(c.r, c.g, c.b, c.a); rlVertex3f(p.x, p.y, p.z);
                rlColor4ub(0, 0, 0, 0); rlVertex3f(p1.x, p1.y, p1.z);
                rlColor4ub(0, 0, 0, 0); rlVertex3f(p0.x, p0.y, p0.z);
            }
            rlEnd();
        };
        float murk = std::clamp(1.f - static_cast<float>(e.visibilityM()) / 3000.f, 0.f, 1.f);
        if (e.streetLightsOn())
            for (const auto& l : lamps_) {
                double d = (l.pos - eye).length();
                if (d > 250) continue;
                glare(toRl(l.pos.x, l.pos.y, l.pos.z + l.height - 0.12), static_cast<float>(0.9 + d * 0.01) * (1 + 1.5f * murk),
                      {static_cast<unsigned char>(150 * k), static_cast<unsigned char>(120 * k), static_cast<unsigned char>(80 * k), 255});
            }
        auto headGlare = [&](Vec3 p, Vec3 fwd, bool high) {
            Vec3 toEye = eye - p; double d = toEye.length();
            if (d > 300 || d < 1) return;
            double facing = std::max(0.0, fwd.dot(toEye / d));
            float g = static_cast<float>(0.25 + 0.75 * std::pow(facing, 6.0)) * (high ? 1.8f : 1.f) * k;
            unsigned char a = static_cast<unsigned char>(std::min(255.f, 210.f * g));
            glare(toRl(p.x, p.y, p.z), static_cast<float>(0.35 + d * 0.006) * (1 + 2.f * murk) * (high ? 1.6f : 1.f), {a, a, static_cast<unsigned char>(a * 0.9f), 255});
        };
        for (std::size_t i = 0; i < s.world.vehicles.size(); ++i) {
            if (static_cast<int>(i) == own && driverView) continue;
            const ids::Vehicle& v = *s.world.vehicles[i];
            const auto& p = v.profile();
            if (v.lastInputs().blackout) {   // blackout markers: tiny dim points, front pair and rear pair (red)
                double mz = std::min(1.0, 0.33 * p.height + 0.1), my = p.width / 2 - 0.12;
                for (double side : {-1.0, 1.0}) {
                    Vec3 f = v.bodyToWorld({p.length / 2 + 0.25, side * my, mz}), r = v.bodyToWorld({-p.length / 2 - 0.25, side * my, mz});   // just outside the body so the hull does not hide them
                    double df = (f - eye).length(), dr = (r - eye).length();
                    unsigned char a = static_cast<unsigned char>(120 * k);
                    if (df < 400) glare(toRl(f.x, f.y, f.z), static_cast<float>(0.07 + df * 0.0016), {a, static_cast<unsigned char>(a * 0.85f), static_cast<unsigned char>(a * 0.6f), 255});
                    if (dr < 400) glare(toRl(r.x, r.y, r.z), static_cast<float>(0.07 + dr * 0.0016), {static_cast<unsigned char>(a * 1.4f), 0, 0, 255});
                }
                continue;
            }
            if (!v.lastInputs().headlights) continue;
            double z = std::min(1.15, 0.38 * p.height + 0.12), y = p.width / 2 - 0.32, x = p.length / 2 + 0.02;
            for (double side : {-1.0, 1.0}) headGlare(v.bodyToWorld({x, side * y, z}), v.frame().c0, v.lastInputs().highBeam);
        }
        if (s.traffic.headlightsOn())
            for (const auto& c : s.traffic.vehicles()) {
                if (!c.active || (c.pos - eye).length() > 300) continue;
                double cs = std::cos(c.yaw), sn = std::sin(c.yaw), gz = s.world.terrain.height(c.pos.x, c.pos.y), z = gz + std::min(1.1, c.height * 0.45);
                int n = c.kind == 2 ? 1 : 2;
                for (int j = 0; j < n; ++j) {
                    double side = n == 1 ? 0 : (j ? 1 : -1) * (c.width / 2 - 0.3);
                    headGlare({c.pos.x + cs * c.length * 0.5 - sn * side, c.pos.y + sn * c.length * 0.5 + cs * side, z}, {cs, sn, 0}, false);
                }
                // tail lamps
                for (int j = 0; j < n; ++j) {
                    double side = n == 1 ? 0 : (j ? 1 : -1) * (c.width / 2 - 0.25);
                    Vec3 tp{c.pos.x - cs * c.length * 0.5 - sn * side, c.pos.y - sn * c.length * 0.5 + cs * side, z};
                    double d = (tp - eye).length();
                    unsigned char a = static_cast<unsigned char>(std::min(255.f, (c.accel < -0.5 ? 200.f : 90.f) * k));
                    glare(toRl(tp.x, tp.y, tp.z), static_cast<float>(0.2 + d * 0.004), {a, static_cast<unsigned char>(a / 10), static_cast<unsigned char>(a / 14), 255});
                }
            }
        rlDrawRenderBatchActive();
        rlEnableBackfaceCulling();
        EndBlendMode();
    }
    // ---- falling rain: streaks around the camera, lit by the sky and the headlights
    if (e.rain > 0.01) {
        BeginBlendMode(BLEND_ALPHA);
        const ids::Vehicle& me = *s.world.vehicles[static_cast<std::size_t>(own)];
        int n = static_cast<int>(rain_.size() * std::min(1.0, e.rain * 1.4));
        if (!detail) n /= 3;
        float lum = std::clamp(0.25f + 0.75f * ambient_, 0.06f, 1.f);
        bool lightsOn = me.lastInputs().headlights;
        Vec3 hp = me.bodyToWorld({me.profile().length / 2, 0, 1.0});
        Vector3 hpr = toRl(hp.x, hp.y, hp.z), hdir = Vector3Normalize(toRl(me.frame().c0.x, me.frame().c0.y, 0));
        const auto& P = me.profile();
        rlBegin(RL_LINES);
        for (int i = 0; i < n; ++i) {
            Vector3 p = Vector3Add(cam.position, rain_[static_cast<std::size_t>(i)].p);
            if (driverView) {   // no rain inside the cab
                Vec3 w{p.x, -p.z, p.y};
                Vec3 b = me.frame().transposeMul(w - me.position());
                if (std::fabs(b.x) < P.length * 0.55 && std::fabs(b.y) < P.width * 0.55 && b.z < P.height + 0.1) continue;
            }
            float bright = lum;
            if (lightsOn && daylight_ < 0.5f) {
                Vector3 d = Vector3Subtract(p, hpr);
                float dist = Vector3Length(d);
                if (dist < 40 && dist > 0.5f && Vector3DotProduct(d, hdir) / dist > 0.82f) bright = std::max(bright, 1.f - dist / 40.f);
            }
            unsigned char c = static_cast<unsigned char>(std::clamp(170.f * bright + 20.f, 0.f, 255.f));
            Vector3 q = Vector3Add(p, {0.03f, 0.55f, 0.02f});
            rlColor4ub(c, c, static_cast<unsigned char>(std::min(255, c + 10)), 110); rlVertex3f(p.x, p.y, p.z);
            rlColor4ub(c, c, static_cast<unsigned char>(std::min(255, c + 10)), 0); rlVertex3f(q.x, q.y, q.z);
        }
        rlEnd();
        rlDrawRenderBatchActive();
        EndBlendMode();
    }
    // ---- tyre spray: soft grey puffs facing the camera
    if (!spray_.empty()) {
        BeginBlendMode(BLEND_ALPHA);
        float lum = std::clamp(0.3f + 0.7f * ambient_, 0.08f, 1.f);
        unsigned char g = static_cast<unsigned char>(205 * lum);
        rlBegin(RL_TRIANGLES);
        const int seg = quality_ >= 2 ? 10 : 7;
        for (const auto& p : spray_) {
            float t = p.age / p.life;
            unsigned char a = static_cast<unsigned char>(55.f * (1 - t) * std::min(1.f, t * 6.f));
            for (int i = 0; i < seg; ++i) {   // soft puff: opaque-ish centre fading to a clear rim
                float a0 = 2 * PI * i / seg, a1 = 2 * PI * (i + 1) / seg;
                Vector3 p0 = Vector3Add(p.p, Vector3Add(Vector3Scale(right, std::cos(a0) * p.size), Vector3Scale(up, std::sin(a0) * p.size)));
                Vector3 p1 = Vector3Add(p.p, Vector3Add(Vector3Scale(right, std::cos(a1) * p.size), Vector3Scale(up, std::sin(a1) * p.size)));
                rlColor4ub(g, g, g, a); rlVertex3f(p.p.x, p.p.y, p.p.z);
                rlColor4ub(g, g, g, 0); rlVertex3f(p1.x, p1.y, p1.z);
                rlColor4ub(g, g, g, 0); rlVertex3f(p0.x, p0.y, p0.z);
            }
        }
        rlEnd();
        rlDrawRenderBatchActive();
        EndBlendMode();
    }
    rlEnableDepthMask();
}

void WeatherFx::drawWindscreen(const ids::Session& s, int own, int W, int H) {
    const ids::Vehicle& me = *s.world.vehicles[static_cast<std::size_t>(own)];
    float lum = std::clamp(0.2f + 0.8f * ambient_, 0.08f, 1.f);
    // the wiper clears the drops it passes over (two blades, pivots at the bottom of the screen)
    const float py = H * 0.74f, len = W * 0.40f;
    const float px[2] = {W * 0.27f, W * 0.68f};
    float a0 = std::min(wiperPrev_, wiperAngle_), a1 = std::max(wiperPrev_, wiperAngle_);
    if (a1 - a0 > 0.01f)
        screen_.erase(std::remove_if(screen_.begin(), screen_.end(), [&](const ScreenDrop& d) {
            for (float p : px) {
                float dx = d.x * W - p, dy = py - d.y * H;
                float r = std::sqrt(dx * dx + dy * dy);
                if (r > len * 1.02f) continue;
                float ang = std::atan2(dy, dx) * RAD2DEG;    // blade angle: 0 = parked pointing right, 115 = swept up and left
                if (ang >= a0 - 2 && ang <= a1 + 2) return true;
            }
            return false;
        }), screen_.end());
    // a film of water when the wipers are off in rain
    float film = std::clamp(static_cast<float>(screen_.size()) / 260.f, 0.f, 1.f) * 0.22f;
    if (film > 0.01f) DrawRectangle(0, 0, W, static_cast<int>(H * 0.74f), Fade(Color{static_cast<unsigned char>(150 * lum), static_cast<unsigned char>(155 * lum), static_cast<unsigned char>(165 * lum), 255}, film));
    for (const auto& d : screen_) {
        float r = d.r * W;
        Vector2 c{d.x * W, d.y * H};
        DrawCircleV(c, r, Fade(Color{static_cast<unsigned char>(200 * lum), static_cast<unsigned char>(205 * lum), static_cast<unsigned char>(215 * lum), 255}, 0.16f));
        DrawCircleV({c.x - r * 0.3f, c.y - r * 0.3f}, r * 0.3f, Fade(WHITE, 0.18f * lum));
    }
    if (wiperAngle_ > 6.f || me.lastInputs().wipers > 0) {
        for (float p : px) {
            if (wiperAngle_ < 6.f) continue;   // parked below the bonnet line
            float a = wiperAngle_ * DEG2RAD;
            Vector2 tip{p + std::cos(a) * len, py - std::sin(a) * len};
            DrawLineEx({p, py}, tip, 7.f, Color{18, 18, 20, 255});
            DrawLineEx({p, py}, {p + (tip.x - p) * 0.15f, py + (tip.y - py) * 0.15f}, 11.f, Color{25, 25, 28, 255});
        }
    }
}

}  // namespace ids_render
