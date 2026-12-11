// IDS viewer - night-vision device view: a generic image intensifier (goggles, or the driver's night
// periscope with the hatch closed).
//
// The look is built from public descriptions of generation II/III image intensifiers only: a
// monochrome phosphor image (green by default, "white phosphor" as an option), about 40 degrees
// circular field of view for goggles, automatic brightness control (the gain falls as the scene gets
// brighter), scintillation noise that grows at high gain, limited resolution, halos around bright
// lights and saturation in daylight. No real device's figures are claimed.
//
// The light amplification itself happens in the lit pass (WeatherFx::setNightVisionGain raises the
// exposure), so the 8-bit frame keeps detail; this pass only turns the frame into the phosphor
// image. All of it is decoration: what the simulation assumes the driver can see through the device
// is ConditionsAssessor::nightVisionRange (core).
#pragma once
#include "raylib.h"

namespace ids_render {

class NightVisionFx {
public:
    enum class Mode { Goggles, Periscope };
    void init();
    void shutdown();
    void setWhitePhosphor(bool on) { white_ = on; }
    bool whitePhosphor() const { return white_; }

    // Gain for the lit pass from the scene light (automatic brightness control), and how far the
    // device is overloaded (0 night .. 1 daylight: the picture whites out).
    static float gainFor(float ambient, float daylight);
    static float overloadFor(float daylight);
    // Goggles show about 40 degrees: draw the 3D view with this vertical field of view.
    static constexpr float kGoggleFovy = 44.f;

    // Draw the 3D view into target(), then composite() it to the screen.
    RenderTexture2D& target(int w, int h);
    void composite(Mode mode, float gain, float overload, double time, int w, int h);

private:
    Shader sh_{};
    RenderTexture2D rt_{};
    bool ready_ = false, white_ = false;
    int locRes_ = -1, locTime_ = -1, locNoise_ = -1, locOver_ = -1, locMask_ = -1, locRadius_ = -1, locPhos_ = -1;
};

}  // namespace ids_render
