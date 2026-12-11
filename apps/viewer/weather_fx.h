// IDS viewer - weather and light: sky and sun for the time of day, fog/haze/rain murk, headlights
// and street lamps as local lights, lamp glare, falling rain, tyre spray, and (driver view) rain
// on the windscreen with working wipers.
//
// Everything visual here is decoration driven by the simulation's Environment (core/environment.h)
// and each vehicle's light and wiper inputs; none of it feeds back into the simulation, so random
// particles never affect replays. The amount of work follows the --quality level.
#pragma once
#include <vector>
#include "ids/session.h"
#include "raylib.h"
#include "render_fx.h"

namespace ids_render {

class WeatherFx {
public:
    void init(int quality);
    // Street lamps from the map (and lamps every 35 m along roads tagged lit=yes without lamp data).
    void buildLamps(const ids::Terrain& t);
    // Once per frame: advance particles and wipers.
    void update(const ids::Session& s, int own, const Camera3D& cam, double frameDt, bool driverView);
    // Sky, sun, fog and the local lights near this camera (call before each view is drawn).
    void setupView(Renderer& fx, const ids::Session& s, int own, const Camera3D& cam, bool detail);
    // Street lamp poles (inside the lit shader pass, flat mode).
    void drawLamps(Renderer& fx, const ids::Terrain& t, const Camera3D& cam, bool on);
    // Glare, rain streaks and spray (after the lit pass, default shader, inside BeginMode3D).
    void drawOverlays3D(const ids::Session& s, int own, const Camera3D& cam, bool detail, bool driverView);
    // Rain drops on the windscreen and the wiper blades (2D, driver view only).
    void drawWindscreen(const ids::Session& s, int own, int W, int H);
    std::size_t lampCount() const { return lamps_.size(); }
    // Night-vision device in use for the next views: the lit pass is amplified by this gain (1 = off).
    void setNightVisionGain(float g) { nvgGain_ = g; }
    // Scene light of the last setupView (sky and moon), before any amplification.
    float ambient() const { return ambient_; }
    float daylight() const { return daylight_; }

private:
    struct Drop { Vector3 p; };
    struct Spray { Vector3 p, v; float age, life, size; };
    struct ScreenDrop { float x, y, r, a; };
    struct Lamp { ids::Vec3 pos; double height; };
    void emitSpray(const ids::Vec3& at, const ids::Vec3& vel, double speed, double wet, float rate, double dt);
    int quality_ = 2;
    std::vector<Lamp> lamps_;
    std::vector<Drop> rain_;
    std::vector<Spray> spray_;
    std::vector<ScreenDrop> screen_;
    Vector3 lastCam_{};
    bool haveCam_ = false;
    float wiperAngle_ = 0, wiperPrev_ = 0, wiperPhase_ = 0;
    double sprayCarry_ = 0, screenCarry_ = 0;
    unsigned rng_ = 12345;
    float rnd() { rng_ = rng_ * 1664525u + 1013904223u; return static_cast<float>((rng_ >> 8) & 0xFFFFFF) / 16777216.0f; }
    // light state of this frame
    float ambient_ = 1, daylight_ = 1, nvgGain_ = 1;
    Vector3 lampColor_{1.0f, 0.82f, 0.6f};
};

}  // namespace ids_render
