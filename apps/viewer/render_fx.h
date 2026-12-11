// IDS viewer - physically based look: one lit shader (GGX sun + sky/ground image-based light,
// clear-coat paint, sun shadow map, haze, ACES tone mapping), a sky dome and a ground plane.
// Everything is original code; no third-party shaders or textures.
#pragma once
#include "raylib.h"
#include "raymath.h"

namespace ids_render {

enum ShadeMode { kVertexMaterial = 0, kTextured = 1, kGround = 2, kSky = 3, kFlat = 4 };

struct Quality {
    int level = 2;              // 0 low (no shadows), 1 medium, 2 high
    int shadowSize() const { return level >= 2 ? 2048 : 1024; }
    bool shadows() const { return level >= 1; }
};

// A local light for the lit shader: headlights (spots with a dipped-beam cut-off), street lamps.
struct LocalLight {
    Vector3 pos{};          // raylib space
    Vector3 dir{0, -1, 0};  // spot axis
    Vector3 color{};        // intensity (linear, same scale as the sun)
    float range = 30;       // light ends here [m]
    float cosCone = -2;     // spot: cos of the outer half angle; -2 = point light
    bool dipped = false;    // dipped beam: no light above the lamp's cut-off plane
};
constexpr int kMaxLights = 12;

struct Environment {
    Vector3 sunDir = Vector3Normalize({-0.45f, 0.78f, 0.38f});   // towards the sun (raylib space, y up)
    Vector3 sunColor = {8.3f, 8.0f, 7.5f};                       // irradiance-scaled
    Vector3 zenith = {0.10f, 0.26f, 0.72f};
    Vector3 horizon = {0.52f, 0.64f, 0.80f};
    Vector3 groundAmb = {0.20f, 0.19f, 0.15f};
    float fog = 0.0009f;
    float exposure = 0.8f;
    float wet = 0.0f;
    Vector3 fogColor = {0.52f, 0.64f, 0.80f};                    // colour of fog, haze and rain murk
    float skyFog = 0.0f;                                         // how much the fog hides the sky (0..1)
    Vector3 fogGlow = {0, 0, 0};                                 // own headlights scattered in fog/rain near the camera
    LocalLight lights[kMaxLights];
    int numLights = 0;
};

class Renderer {
public:
    void init(const Quality& q);
    void shutdown();
    Shader& lit() { return lit_; }
    const Quality& quality() const { return q_; }
    Environment env;

    // Call once per view before drawing with the lit shader.
    void beginView(const Camera3D& cam, bool detail = true);   // detail = false: cheaper shading (mirrors)
    // Sun shadow map around 'focus' (raylib space). Draw casters with drawCasters().
    template <class F> void renderShadows(Vector3 focus, F&& drawCasters) {
        if (!q_.shadows() || !shadowReady_) return;
        beginShadowPass(focus);
        drawCasters();
        endShadowPass();
    }

    // Per-draw state (each setter flushes pending immediate-mode geometry first).
    void setMode(ShadeMode m);
    void setPaint(Color c, float flake = 0.f, float matte = 0.f);
    void setLamps(float head, float brake, float indL, float indR, float reverse);
    void setSkin(int stations, float halfWidth, const Vector3* disp, int count);   // count = 0 disables
    void bindShadow();     // after a shadow pass / before drawing a view
    bool inShadowPass() const { return inShadow_; }
    // Material used when drawing meshes (lit shader, or the depth shader inside a shadow pass).
    Material& material(Texture2D albedo, Texture2D matTex);
    Material& vertexMaterial();

    void drawSky(const Camera3D& cam);
    void drawGroundPlane(Vector3 centre);

private:
    void beginShadowPass(Vector3 focus);
    void endShadowPass();
    Quality q_;
    Shader lit_{}, depth_{};
    Material mat_{}, depthMat_{};
    Texture2D white_{};
    unsigned int shadowFbo_ = 0, shadowTex_ = 0;
    bool shadowReady_ = false, inShadow_ = false, shadowValid_ = false;
    Matrix lightVP_ = MatrixIdentity();
    Mesh sky_{}, ground_{};
    int locMode_ = -1, locCam_ = -1, locSunDir_ = -1, locSunCol_ = -1, locZen_ = -1, locHor_ = -1, locGround_ = -1;
    int locFog_ = -1, locExp_ = -1, locWet_ = -1, locLightVP_ = -1, locShadowOn_ = -1, locShadowMap_ = -1, locTexel_ = -1;
    int locPaint_ = -1, locFlake_ = -1, locLamps_ = -1, locReverse_ = -1, locSkin_ = -1, locStations_ = -1, locHalfW_ = -1, locDisp_ = -1;
    int locTime_ = -1, locMatte_ = -1, locDetail_ = -1;
    int locFogCol_ = -1, locSkyFog_ = -1, locFogGlow_ = -1, locNumL_ = -1, locLPos_ = -1, locLDir_ = -1, locLCol_ = -1;
    int dlocSkin_ = -1;
    int mode_ = -1;
};

// World (X east, Y north, Z up) -> raylib (x, y up, z towards viewer).
inline Vector3 toRl(double x, double y, double z) { return {static_cast<float>(x), static_cast<float>(z), static_cast<float>(-y)}; }

}  // namespace ids_render
