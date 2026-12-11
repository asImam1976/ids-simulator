// IDS viewer - night-vision device view. See nightvision_fx.h. Original code, no third-party shaders.
#include "nightvision_fx.h"
#include <algorithm>
#include <cmath>

namespace ids_render {

static const char* kNvFs = R"(#version 330
in vec2 fragTexCoord;
in vec4 fragColor;
uniform sampler2D texture0;
uniform vec2 uRes;
uniform float uTime, uNoise, uOverload, uMask, uRadius;
uniform vec3 uPhos;
out vec4 finalColor;
float lum(vec3 c) { return dot(c, vec3(0.30, 0.59, 0.11)); }
float hash(vec2 p) { p = fract(p * vec2(443.897, 441.423)); p += dot(p, p.yx + 19.19); return fract((p.x + p.y) * p.x); }
void main() {
    vec2 uv = fragTexCoord, px = 1.0 / uRes;
    // limited tube resolution: a slight blur
    float l = 0.4 * lum(texture(texture0, uv).rgb);
    l += 0.15 * (lum(texture(texture0, uv + vec2(px.x * 1.5, 0.0)).rgb) + lum(texture(texture0, uv - vec2(px.x * 1.5, 0.0)).rgb)
               + lum(texture(texture0, uv + vec2(0.0, px.y * 1.5)).rgb) + lum(texture(texture0, uv - vec2(0.0, px.y * 1.5)).rgb));
    // halos: bright sources spread into a disc around them
    float halo = 0.0;
    for (int i = 0; i < 12; ++i) {
        float a = 6.2831853 * float(i) / 12.0;
        for (int r = 1; r <= 3; ++r) {
            vec2 o = vec2(cos(a), sin(a)) * px * float(r) * uRes.y * 0.009;
            halo += max(lum(texture(texture0, uv + o).rgb) - 0.8, 0.0) / float(r);
        }
    }
    l += halo * 0.35;
    l = mix(l, 0.95, uOverload * 0.9);
    // scintillation: sparkling noise, stronger at high gain, new every frame
    float n = hash(floor(uv * uRes / 1.5) + fract(uTime * 37.0) * vec2(113.0, 71.0));
    l += (n - 0.5) * uNoise * 0.4;
    l = clamp(l, 0.0, 1.0);
    vec2 d = (uv - 0.5) * vec2(uRes.x / uRes.y, 1.0);
    float r = length(d);
    float vig = 1.0 - smoothstep(0.0, uRadius * 1.15, r) * 0.5;
    vec3 col = uPhos * (0.03 + l * vig);
    if (uMask > 0.5) col *= smoothstep(uRadius, uRadius - 0.012, r);   // the eyepiece: a round picture
    finalColor = vec4(col, 1.0);
}
)";

void NightVisionFx::init() {
    sh_ = LoadShaderFromMemory(nullptr, kNvFs);
    locRes_ = GetShaderLocation(sh_, "uRes"); locTime_ = GetShaderLocation(sh_, "uTime");
    locNoise_ = GetShaderLocation(sh_, "uNoise"); locOver_ = GetShaderLocation(sh_, "uOverload");
    locMask_ = GetShaderLocation(sh_, "uMask"); locRadius_ = GetShaderLocation(sh_, "uRadius");
    locPhos_ = GetShaderLocation(sh_, "uPhos");
    ready_ = IsShaderValid(sh_);
}

void NightVisionFx::shutdown() {
    if (rt_.id) UnloadRenderTexture(rt_);
    rt_ = {};
    if (ready_) UnloadShader(sh_);
    ready_ = false;
}

float NightVisionFx::gainFor(float ambient, float daylight) {
    // Automatic brightness control: bring the scene to a working level. Starlight (ambient about
    // 0.012) gets the most gain; a moonlit or lit scene less; in daylight the device saturates.
    float g = 0.16f / std::max(ambient, 0.004f);
    g = std::clamp(g, 1.5f, 14.f);
    return g * (1.f - 0.85f * std::clamp((daylight - 0.2f) / 0.4f, 0.f, 1.f));
}

float NightVisionFx::overloadFor(float daylight) { return std::clamp((daylight - 0.25f) / 0.35f, 0.f, 1.f); }

RenderTexture2D& NightVisionFx::target(int w, int h) {
    if (!rt_.id || rt_.texture.width != w || rt_.texture.height != h) {
        if (rt_.id) UnloadRenderTexture(rt_);
        rt_ = LoadRenderTexture(w, h);
    }
    return rt_;
}

void NightVisionFx::composite(Mode mode, float gain, float overload, double time, int w, int h) {
    float res[2] = {static_cast<float>(w), static_cast<float>(h)};
    float t = static_cast<float>(std::fmod(time, 1000.0));
    float noise = std::clamp(0.12f + (gain - 1.5f) / 25.f, 0.12f, 0.6f);
    float mask = mode == Mode::Goggles ? 1.f : 0.f;
    float radius = mode == Mode::Goggles ? 0.5f * 40.f / kGoggleFovy : 0.75f;
    float phos[3] = {0.42f, 1.0f, 0.36f};                   // green phosphor
    if (white_) { phos[0] = 0.86f; phos[1] = 0.93f; phos[2] = 1.0f; }   // "white phosphor" tubes
    if (ready_) {
        SetShaderValue(sh_, locRes_, res, SHADER_UNIFORM_VEC2);
        SetShaderValue(sh_, locTime_, &t, SHADER_UNIFORM_FLOAT);
        SetShaderValue(sh_, locNoise_, &noise, SHADER_UNIFORM_FLOAT);
        SetShaderValue(sh_, locOver_, &overload, SHADER_UNIFORM_FLOAT);
        SetShaderValue(sh_, locMask_, &mask, SHADER_UNIFORM_FLOAT);
        SetShaderValue(sh_, locRadius_, &radius, SHADER_UNIFORM_FLOAT);
        SetShaderValue(sh_, locPhos_, phos, SHADER_UNIFORM_VEC3);
        BeginShaderMode(sh_);
    }
    Rectangle src{0, 0, static_cast<float>(rt_.texture.width), -static_cast<float>(rt_.texture.height)};
    DrawTexturePro(rt_.texture, src, {0, 0, static_cast<float>(w), static_cast<float>(h)}, {0, 0}, 0, WHITE);
    if (ready_) EndShaderMode();
}

}  // namespace ids_render
