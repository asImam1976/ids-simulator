// IDS viewer - lit shader, sky, haze, shadow map. See render_fx.h.
#include "render_fx.h"
#include <cmath>
#include "rlgl.h"

namespace ids_render {

static const char* kLitVs = R"(#version 330
in vec3 vertexPosition;
in vec2 vertexTexCoord;
in vec2 vertexTexCoord2;
in vec3 vertexNormal;
in vec4 vertexColor;
uniform mat4 mvp;
uniform mat4 matModel;
uniform mat4 matNormal;
uniform mat4 matView;
uniform mat4 matProjection;
uniform int uMode;
uniform int uSkin;
uniform int uStations;
uniform float uHalfW;
uniform vec3 uDisp[96];
out vec3 fragPos;
out vec2 fragUV;
out vec3 fragNormal;
out vec4 fragColor;
void main() {
    fragUV = vertexTexCoord;
    fragColor = vertexColor;
    if (uMode == 4) {                       // immediate-mode geometry: already in world space
        fragPos = vertexPosition;
        fragNormal = vec3(0.0, 1.0, 0.0);
        gl_Position = mvp * vec4(vertexPosition, 1.0);
        return;
    }
    vec4 wp = matModel * vec4(vertexPosition, 1.0);
    if (uSkin == 0) {
        fragPos = wp.xyz;
        fragNormal = normalize(vec3(matNormal * vec4(vertexNormal, 0.0)));
        gl_Position = mvp * vec4(vertexPosition, 1.0);
        return;
    }
    {                       // soft-body deformation: trilinear in the chassis lattice
        float s = clamp(vertexTexCoord2.x, 0.0, float(uStations - 1));
        int i = min(int(floor(s)), uStations - 2);
        float tx = s - float(i);
        float tz = vertexTexCoord2.y;
        float ty = clamp(0.5 + vertexPosition.y / (2.0 * uHalfW), 0.0, 1.0);
        int a = i * 4, b = a + 4;
        vec3 da = mix(mix(uDisp[a + 1], uDisp[a], ty), mix(uDisp[a + 3], uDisp[a + 2], ty), tz);
        vec3 db = mix(mix(uDisp[b + 1], uDisp[b], ty), mix(uDisp[b + 3], uDisp[b + 2], ty), tz);
        wp.xyz += mix(da, db, tx);
    }
    fragPos = wp.xyz;
    fragNormal = normalize(vec3(matNormal * vec4(vertexNormal, 0.0)));
    gl_Position = matProjection * matView * wp;
}
)";

static const char* kLitFs = R"(#version 330
in vec3 fragPos;
in vec2 fragUV;
in vec3 fragNormal;
in vec4 fragColor;
uniform sampler2D texture0;
uniform sampler2D texture1;
uniform sampler2D uShadowMap;
uniform vec4 colDiffuse;
uniform int uMode;
uniform vec3 uCamPos;
uniform vec3 uSunDir;
uniform vec3 uSunColor;
uniform vec3 uZenith;
uniform vec3 uHorizon;
uniform vec3 uGroundAmb;
uniform float uFog;
uniform float uExposure;
uniform float uWet;
uniform mat4 uLightVP;
uniform int uShadowOn;
uniform float uTexel;
uniform vec3 uPaint;
uniform float uFlake;
uniform float uMatte;
uniform vec4 uLamps;
uniform float uReverse;
uniform int uDetail;
uniform vec3 uFogColor;
uniform float uSkyFog;
uniform vec3 uFogGlow;
uniform int uNumLights;
uniform vec4 uLPos[12];     // xyz position, w range
uniform vec4 uLDir[12];     // xyz spot axis, w cos(outer half angle) (-2 = point light)
uniform vec4 uLCol[12];     // rgb intensity, w 1 = dipped beam cut-off
out vec4 finalColor;
const float PI = 3.14159265;

vec3 toLin(vec3 c) { return pow(c, vec3(2.2)); }
float hash(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
float vnoise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash(i), hash(i + vec2(1, 0)), f.x), mix(hash(i + vec2(0, 1)), hash(i + vec2(1, 1)), f.x), f.y);
}
float fbm(vec2 p) { return 0.5 * vnoise(p) + 0.3 * vnoise(p * 2.13 + 7.1) + 0.2 * vnoise(p * 4.37 + 3.3); }

vec3 skyColor(vec3 d) {
    float h = clamp(d.y, 0.0, 1.0);
    vec3 c = mix(uHorizon, uZenith, pow(h, 0.5));
    float sd = max(dot(d, uSunDir), 0.0);
    float sunK = clamp(length(uSunColor) / 13.8, 0.0, 1.0);   // no sun glow after sunset (the direction stays clamped above the horizon)
    c += vec3(1.0, 0.9, 0.75) * (pow(sd, 6.0) * 0.25 + pow(sd, 90.0) * 0.6) * sunK;
    return c;
}
// Radiance seen in a reflection: sky above the horizon, ground and the haze band below it.
vec3 envColor(vec3 r, float rough) {
    vec3 c;
    if (r.y >= 0.0) c = skyColor(r);
    else c = mix(uHorizon * 0.55, uGroundAmb, clamp(-r.y * 5.0, 0.0, 1.0));
    vec3 diffuse = mix(uGroundAmb, mix(uHorizon, uZenith, 0.5), clamp(0.5 + 0.5 * r.y, 0.0, 1.0));
    return mix(c, diffuse, clamp(rough * 1.3, 0.0, 1.0));
}
vec3 ambient(vec3 n) {
    vec3 skyA = mix(uHorizon, uZenith, 0.55);
    return mix(uGroundAmb * 1.2, skyA, clamp(0.5 + 0.5 * n.y, 0.0, 1.0));
}
float shadowAt(vec3 p, vec3 n) {
    if (uShadowOn == 0) return 1.0;
    float ndl = dot(n, uSunDir);
    vec4 lp = uLightVP * vec4(p + n * 0.05 + uSunDir * 0.02, 1.0);
    vec3 c = lp.xyz / lp.w * 0.5 + 0.5;
    if (c.x <= 0.0 || c.x >= 1.0 || c.y <= 0.0 || c.y >= 1.0 || c.z >= 1.0) return 1.0;
    float bias = 0.00012 + 0.0004 * (1.0 - clamp(ndl, 0.0, 1.0));
    if (uDetail == 0) return (c.z - bias > texture(uShadowMap, c.xy).r) ? 0.0 : 1.0;
    float sum = 0.0;
    for (int x = -1; x <= 1; x++)
        for (int y = -1; y <= 1; y++)
            sum += (c.z - bias > texture(uShadowMap, c.xy + vec2(x, y) * uTexel * 1.3).r) ? 0.0 : 1.0;
    return sum / 9.0;
}
// Headlights and street lamps: inverse-square spots/points with a smooth range window.
vec3 localLights(vec3 p, vec3 n, vec3 v, vec3 albedo, float rough, float metal) {
    vec3 sum = vec3(0.0);
    float shin = mix(4.0, 400.0, pow(1.0 - clamp(rough, 0.0, 1.0), 2.0));
    vec3 f0 = mix(vec3(0.04), albedo, metal);
    for (int i = 0; i < 12; i++) {
        if (i >= uNumLights) break;
        vec3 d = uLPos[i].xyz - p;
        float dist = length(d);
        float range = uLPos[i].w;
        if (dist > range) continue;
        vec3 l = d / max(dist, 1e-3);
        float win = clamp(1.0 - pow(dist / range, 4.0), 0.0, 1.0);
        float att = win * win / (dist * dist + 1.0);
        if (uLDir[i].w > -1.5) {
            float cd = dot(-l, uLDir[i].xyz);
            att *= smoothstep(uLDir[i].w, mix(uLDir[i].w, 1.0, 0.45), cd);
        }
        if (uLCol[i].w > 0.5) {   // dipped beam: dark above a plane falling 1 % from the lamp
            float above = (p.y - uLPos[i].y) + dist * 0.012;
            att *= 1.0 - smoothstep(-0.05, 0.35, above);
        }
        if (att <= 0.0) continue;
        float ndl = max(dot(n, l), 0.0);
        vec3 h = normalize(l + v);
        float spec = pow(max(dot(n, h), 0.0), shin) * (shin + 8.0) / 25.0;
        sum += uLCol[i].rgb * att * ndl * (albedo * (1.0 - metal) / PI + f0 * spec * 0.25);
    }
    return sum;
}
vec3 aces(vec3 x) { return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0); }

vec3 shade(vec3 albedo, float rough, float metal, float coat, vec3 n, vec3 v, float sh, float ao) {
    rough = clamp(rough, 0.03, 1.0);
    vec3 l = uSunDir;
    vec3 h = normalize(l + v);
    float ndl = max(dot(n, l), 0.0), ndv = max(dot(n, v), 0.001), ndh = max(dot(n, h), 0.0), vdh = max(dot(v, h), 0.0);
    vec3 f0 = mix(vec3(0.04), albedo, metal);
    float a = rough * rough, a2 = a * a;
    float dd = ndh * ndh * (a2 - 1.0) + 1.0;
    float D = a2 / (PI * dd * dd);
    float k = (rough + 1.0) * (rough + 1.0) / 8.0;
    float G = (ndl / (ndl * (1.0 - k) + k)) * (ndv / (ndv * (1.0 - k) + k));
    vec3 F = f0 + (1.0 - f0) * pow(1.0 - vdh, 5.0);
    vec3 spec = D * G * F / (4.0 * ndl * ndv + 0.001);
    vec3 kd = (1.0 - F) * (1.0 - metal);
    vec3 col = (kd * albedo / PI + spec) * uSunColor * ndl * sh;
    vec3 r = reflect(-v, n);
    vec3 fe = f0 + (max(vec3(1.0 - rough), f0) - f0) * pow(1.0 - ndv, 5.0);
    col += kd * albedo * ambient(n) * ao;
    col += envColor(r, rough) * fe * ao;
    if (coat > 0.0) {   // clear coat over paint: sharp sky reflection and a tight sun highlight
        float fc = (0.04 + 0.96 * pow(1.0 - ndv, 5.0)) * coat;
        float ac = 0.05 * 0.05;
        float dc = ndh * ndh * (ac * ac - 1.0) + 1.0;
        float Dc = ac * ac / (PI * dc * dc);
        col = col * (1.0 - fc) + envColor(r, 0.04) * fc * ao + Dc * 0.04 * coat * uSunColor * ndl * sh / (4.0 * ndv + 0.001) * 0.25;
    }
    return col;
}

void main() {
    vec3 v = normalize(uCamPos - fragPos);
    float dist = length(uCamPos - fragPos);
    vec3 col;
    if (uMode == 3) {   // sky dome
        vec3 d = normalize(fragPos - uCamPos);
        col = skyColor(d);
        float sd = dot(d, uSunDir);
        col += vec3(30.0, 27.0, 22.0) * smoothstep(0.9994, 0.9997, sd) * (1.0 - uSkyFog) * clamp(length(uSunColor) / 2.0, 0.0, 1.0);
        if (d.y < 0.0) col = mix(uHorizon, uHorizon * 0.8, clamp(-d.y * 4.0, 0.0, 1.0));
        col = mix(col, uFogColor, uSkyFog * (1.0 - 0.35 * clamp(d.y, 0.0, 1.0)));
        finalColor = vec4(pow(aces(col * uExposure), vec3(1.0 / 2.2)), 1.0);
        return;
    }
    vec3 n = normalize(fragNormal);
    if (uMode == 4) {   // flat-shaded immediate geometry
        n = normalize(cross(dFdx(fragPos), dFdy(fragPos)));
        if (dot(n, v) < 0.0) n = -n;
    } else if (!gl_FrontFacing) n = -n;
    vec3 albedo; float rough = 0.6, metal = 0.0, coat = 0.0; vec3 emit = vec3(0.0); float ao = 1.0;
    if (uMode == 1) {   // textured vehicle body: albedo + (roughness, metallic, paint mask, lamp id)
        vec4 t = texture(texture0, fragUV);
        vec4 m = texture(texture1, fragUV);
        albedo = mix(toLin(t.rgb), toLin(uPaint), m.b);
        rough = mix(m.r, 0.38 - 0.18 * uFlake + 0.3 * uMatte, m.b);
        metal = mix(m.g, uFlake * 0.6, m.b);
        coat = m.b * (1.0 - 0.75 * uMatte);
        int id = int(m.a * 8.0 + 0.5);
        if (id == 1) emit = vec3(1.0, 0.97, 0.9) * 6.0 * uLamps.x;
        else if (id == 2) emit = vec3(1.0, 0.05, 0.02) * (0.6 * uLamps.x + 5.0 * uLamps.y);
        else if (id == 3) emit = vec3(1.0, 0.45, 0.02) * 6.0 * uLamps.z;
        else if (id == 4) emit = vec3(1.0, 0.45, 0.02) * 6.0 * uLamps.w;
        else if (id == 5) emit = vec3(1.0, 1.0, 1.0) * 5.0 * uReverse;
    } else if (uMode == 2) {   // terrain / roads: vertex colour with procedural detail
        albedo = toLin(fragColor.rgb * colDiffuse.rgb);
        vec2 p = fragPos.xz;
        float macro = 0.5, fine = 0.5, grain = 0.5;
        if (uDetail == 1) { macro = fbm(p * 0.08); fine = vnoise(p * 3.1); grain = hash(floor(p * 40.0)); }
        float sat = max(albedo.r, max(albedo.g, albedo.b)) - min(albedo.r, min(albedo.g, albedo.b));
        float grassy = clamp((albedo.g - albedo.r) * 12.0, 0.0, 1.0);
        albedo *= 0.78 + 0.36 * macro + 0.12 * (fine - 0.5) + 0.06 * (grain - 0.5);
        if (uDetail == 1) albedo = mix(albedo, albedo * vec3(1.15, 0.95, 0.7), grassy * smoothstep(0.45, 0.75, vnoise(p * 0.03 + 11.0)));
        rough = mix(0.92, 0.8, grain);
        float puddle = uWet * (1.0 - grassy) * (0.55 + 0.45 * smoothstep(0.35, 0.65, macro));
        rough = mix(rough, 0.08, puddle);
        albedo *= (1.0 - 0.25 * puddle) * (1.0 - 0.28 * uWet * (1.0 - grassy));   // wet surfaces look darker
        if (sat < 0.02 && albedo.r > 0.3) rough = 0.6;   // painted markings
    } else {   // vertex material: colour = albedo (alpha < 0.6 means body paint), uv = roughness, metallic
        albedo = toLin(fragColor.rgb * colDiffuse.rgb);
        rough = fragUV.x; metal = fragUV.y;
        float code = fragColor.a * 255.0;
        if (uMode == 0 && code < 120.0) { albedo = toLin(uPaint); rough = 0.38 - 0.18 * uFlake + 0.3 * uMatte; metal = uFlake * 0.6; coat = 1.0 - 0.75 * uMatte; }
        else if (uMode == 0 && code < 162.0) emit = vec3(1.0, 0.05, 0.02) * 5.0 * uLamps.y;    // brake lamp
        else if (uMode == 0 && code < 175.0) emit = vec3(1.0, 0.45, 0.02) * 6.0 * uLamps.z;    // indicator left
        else if (uMode == 0 && code < 188.0) emit = vec3(1.0, 0.45, 0.02) * 6.0 * uLamps.w;    // indicator right
        else if (uMode == 0 && code < 210.0) emit = albedo * 1.5;                              // instrument faces
        else if (uMode == 0 && code < 225.0) emit = albedo * 9.0;                              // traffic-signal lamps
        if (uMode == 4) { rough = 0.7; metal = 0.0; }
        if (code >= 210.0 && code < 225.0) emit = albedo * 9.0;                                // street lamp heads (lit)
    }
    float sh = shadowAt(fragPos, n);
    if (uDetail == 0 && uMode == 2)   // cheap ground for mirrors and low quality: diffuse sun + sky only
        col = albedo * (uSunColor / PI * max(dot(n, uSunDir), 0.0) * sh + ambient(n));
    else col = shade(albedo, rough, metal, coat, n, v, sh, ao) + emit;
    if (uNumLights > 0) col += localLights(fragPos, n, v, albedo, rough, metal);
    // haze, fog, rain murk (the colour comes from the weather; own headlights glow in it at night)
    float f = 1.0 - exp(-dist * uFog);
    vec3 fogCol = mix(uFogColor, skyColor(normalize(vec3(-v.x, max(-v.y, 0.02), -v.z))), 0.35 * (1.0 - uSkyFog));
    fogCol += uFogGlow * exp(-dist * 0.04);
    col = mix(col, fogCol, f);
    finalColor = vec4(pow(aces(col * uExposure), vec3(1.0 / 2.2)), 1.0);
}
)";

static const char* kDepthVs = R"(#version 330
in vec3 vertexPosition;
uniform mat4 mvp;
void main() { gl_Position = mvp * vec4(vertexPosition, 1.0); }
)";
static const char* kDepthFs = R"(#version 330
out vec4 finalColor;
void main() { finalColor = vec4(1.0); }
)";

void Renderer::init(const Quality& q) {
    q_ = q;
    lit_ = LoadShaderFromMemory(kLitVs, kLitFs);
    lit_.locs[SHADER_LOC_MATRIX_MODEL] = GetShaderLocation(lit_, "matModel");
    lit_.locs[SHADER_LOC_MATRIX_NORMAL] = GetShaderLocation(lit_, "matNormal");
    lit_.locs[SHADER_LOC_MATRIX_VIEW] = GetShaderLocation(lit_, "matView");
    lit_.locs[SHADER_LOC_MATRIX_PROJECTION] = GetShaderLocation(lit_, "matProjection");
    lit_.locs[SHADER_LOC_VERTEX_TEXCOORD02] = GetShaderLocationAttrib(lit_, "vertexTexCoord2");
    auto L = [&](const char* n) { return GetShaderLocation(lit_, n); };
    locMode_ = L("uMode"); locCam_ = L("uCamPos"); locSunDir_ = L("uSunDir"); locSunCol_ = L("uSunColor");
    locZen_ = L("uZenith"); locHor_ = L("uHorizon"); locGround_ = L("uGroundAmb"); locFog_ = L("uFog"); locExp_ = L("uExposure");
    locWet_ = L("uWet"); locLightVP_ = L("uLightVP"); locShadowOn_ = L("uShadowOn"); locShadowMap_ = L("uShadowMap"); locTexel_ = L("uTexel");
    locPaint_ = L("uPaint"); locFlake_ = L("uFlake"); locMatte_ = L("uMatte"); locLamps_ = L("uLamps"); locReverse_ = L("uReverse");
    locDetail_ = L("uDetail");
    locFogCol_ = L("uFogColor"); locSkyFog_ = L("uSkyFog"); locFogGlow_ = L("uFogGlow"); locNumL_ = L("uNumLights");
    locLPos_ = L("uLPos"); locLDir_ = L("uLDir"); locLCol_ = L("uLCol");
    locSkin_ = L("uSkin"); locStations_ = L("uStations"); locHalfW_ = L("uHalfW"); locDisp_ = L("uDisp");
    depth_ = LoadShaderFromMemory(kDepthVs, kDepthFs);

    Image w = GenImageColor(2, 2, WHITE);
    white_ = LoadTextureFromImage(w);
    UnloadImage(w);
    mat_ = LoadMaterialDefault();
    mat_.shader = lit_;
    depthMat_ = LoadMaterialDefault();
    depthMat_.shader = depth_;

    sky_ = GenMeshCube(800, 800, 800);
    {   // ground plane beyond the terrain mesh (own mesh so it carries vertex colours)
        ground_ = Mesh{};
        const int n = 16; const float size = 4000.f, step = size / n;
        ground_.vertexCount = n * n * 6; ground_.triangleCount = n * n * 2;
        ground_.vertices = static_cast<float*>(MemAlloc(sizeof(float) * 3 * ground_.vertexCount));
        ground_.normals = static_cast<float*>(MemAlloc(sizeof(float) * 3 * ground_.vertexCount));
        ground_.texcoords = static_cast<float*>(MemAlloc(sizeof(float) * 2 * ground_.vertexCount));
        ground_.colors = static_cast<unsigned char*>(MemAlloc(4 * ground_.vertexCount));
        int k = 0;
        auto put = [&](float x, float z) {
            ground_.vertices[k * 3] = x; ground_.vertices[k * 3 + 1] = 0; ground_.vertices[k * 3 + 2] = z;
            ground_.normals[k * 3] = 0; ground_.normals[k * 3 + 1] = 1; ground_.normals[k * 3 + 2] = 0;
            ground_.texcoords[k * 2] = 0; ground_.texcoords[k * 2 + 1] = 0;
            unsigned char c[4] = {80, 118, 55, 255};
            for (int j = 0; j < 4; ++j) ground_.colors[k * 4 + j] = c[j];
            ++k;
        };
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < n; ++j) {
                float x0 = -size / 2 + i * step, z0 = -size / 2 + j * step, x1 = x0 + step, z1 = z0 + step;
                put(x0, z0); put(x0, z1); put(x1, z1);
                put(x0, z0); put(x1, z1); put(x1, z0);
            }
        UploadMesh(&ground_, false);
    }
    int sm = 7;
    SetShaderValue(lit_, locShadowMap_, &sm, SHADER_UNIFORM_INT);
    if (q_.shadows()) {
        int s = q_.shadowSize();
        shadowFbo_ = rlLoadFramebuffer();
        if (shadowFbo_ > 0) {
            rlEnableFramebuffer(shadowFbo_);
            shadowTex_ = rlLoadTextureDepth(s, s, false);
            rlFramebufferAttach(shadowFbo_, shadowTex_, RL_ATTACHMENT_DEPTH, RL_ATTACHMENT_TEXTURE2D, 0);
            shadowReady_ = rlFramebufferComplete(shadowFbo_);
            rlDisableFramebuffer();
        }
        if (!shadowReady_) TraceLog(LOG_WARNING, "IDS: shadow map unavailable, drawing without shadows");
    }
    float texel = 1.0f / static_cast<float>(q_.shadowSize());
    SetShaderValue(lit_, locTexel_, &texel, SHADER_UNIFORM_FLOAT);
    int off = 0;
    SetShaderValue(lit_, locSkin_, &off, SHADER_UNIFORM_INT);
    SetShaderValue(lit_, locShadowOn_, &off, SHADER_UNIFORM_INT);
    setLamps(0, 0, 0, 0, 0);
    setPaint(WHITE);
}

void Renderer::shutdown() {
    UnloadMesh(sky_); UnloadMesh(ground_);
    if (shadowTex_) rlUnloadTexture(shadowTex_);
    if (shadowFbo_) rlUnloadFramebuffer(shadowFbo_);
    UnloadTexture(white_);
    UnloadShader(depth_);
    UnloadShader(lit_);
}

void Renderer::beginView(const Camera3D& cam, bool detail) {
    rlDrawRenderBatchActive();
    int d = (detail && q_.level >= 1) ? 1 : 0;
    SetShaderValue(lit_, locDetail_, &d, SHADER_UNIFORM_INT);
    SetShaderValue(lit_, locCam_, &cam.position, SHADER_UNIFORM_VEC3);
    SetShaderValue(lit_, locSunDir_, &env.sunDir, SHADER_UNIFORM_VEC3);
    SetShaderValue(lit_, locSunCol_, &env.sunColor, SHADER_UNIFORM_VEC3);
    SetShaderValue(lit_, locZen_, &env.zenith, SHADER_UNIFORM_VEC3);
    SetShaderValue(lit_, locHor_, &env.horizon, SHADER_UNIFORM_VEC3);
    SetShaderValue(lit_, locGround_, &env.groundAmb, SHADER_UNIFORM_VEC3);
    SetShaderValue(lit_, locFog_, &env.fog, SHADER_UNIFORM_FLOAT);
    SetShaderValue(lit_, locExp_, &env.exposure, SHADER_UNIFORM_FLOAT);
    SetShaderValue(lit_, locWet_, &env.wet, SHADER_UNIFORM_FLOAT);
    SetShaderValue(lit_, locFogCol_, &env.fogColor, SHADER_UNIFORM_VEC3);
    SetShaderValue(lit_, locSkyFog_, &env.skyFog, SHADER_UNIFORM_FLOAT);
    SetShaderValue(lit_, locFogGlow_, &env.fogGlow, SHADER_UNIFORM_VEC3);
    {   // local lights (mirrors get only the nearest few)
        int n = env.numLights < 0 ? 0 : (env.numLights > kMaxLights ? kMaxLights : env.numLights);
        if (!detail && n > 4) n = 4;
        if (q_.level == 0 && n > 4) n = 4;
        float pos[kMaxLights * 4], dir[kMaxLights * 4], col[kMaxLights * 4];
        for (int i = 0; i < n; ++i) {
            const LocalLight& L = env.lights[i];
            pos[i * 4] = L.pos.x; pos[i * 4 + 1] = L.pos.y; pos[i * 4 + 2] = L.pos.z; pos[i * 4 + 3] = L.range;
            dir[i * 4] = L.dir.x; dir[i * 4 + 1] = L.dir.y; dir[i * 4 + 2] = L.dir.z; dir[i * 4 + 3] = L.cosCone;
            col[i * 4] = L.color.x; col[i * 4 + 1] = L.color.y; col[i * 4 + 2] = L.color.z; col[i * 4 + 3] = L.dipped ? 1.f : 0.f;
        }
        SetShaderValue(lit_, locNumL_, &n, SHADER_UNIFORM_INT);
        if (n > 0) {
            SetShaderValueV(lit_, locLPos_, pos, SHADER_UNIFORM_VEC4, n);
            SetShaderValueV(lit_, locLDir_, dir, SHADER_UNIFORM_VEC4, n);
            SetShaderValueV(lit_, locLCol_, col, SHADER_UNIFORM_VEC4, n);
        }
    }
    bindShadow();
    mode_ = -1;
}

void Renderer::bindShadow() {
    int on = (shadowReady_ && shadowValid_) ? 1 : 0;
    SetShaderValue(lit_, locShadowOn_, &on, SHADER_UNIFORM_INT);
    if (on) {
        SetShaderValueMatrix(lit_, locLightVP_, lightVP_);
        rlActiveTextureSlot(7);
        rlEnableTexture(shadowTex_);
        rlActiveTextureSlot(0);
    }
}

void Renderer::beginShadowPass(Vector3 focus) {
    const float half = 26.0f;
    const int size = q_.shadowSize();
    rlDrawRenderBatchActive();
    rlActiveTextureSlot(7); rlDisableTexture(); rlActiveTextureSlot(0);
    Vector3 up = std::fabs(env.sunDir.y) > 0.98f ? Vector3{0, 0, 1} : Vector3{0, 1, 0};
    // Snap the focus to whole shadow texels in light space so shadows do not shimmer while driving.
    Matrix v0 = MatrixLookAt(Vector3Scale(env.sunDir, 200.0f), {0, 0, 0}, up);
    Vector3 fl = Vector3Transform(focus, v0);
    float texel = 2 * half / size;
    fl.x = std::floor(fl.x / texel) * texel; fl.y = std::floor(fl.y / texel) * texel;
    focus = Vector3Transform(fl, MatrixInvert(v0));
    Matrix view = MatrixLookAt(Vector3Add(focus, Vector3Scale(env.sunDir, 200.0f)), focus, up);
    Matrix proj = MatrixOrtho(-half, half, -half, half, 1.0, 420.0);
    RenderTexture2D rt{};
    rt.id = shadowFbo_; rt.texture.width = size; rt.texture.height = size;
    BeginTextureMode(rt);
    rlClearColor(255, 255, 255, 255);
    rlClearScreenBuffers();
    rlMatrixMode(RL_PROJECTION); rlPushMatrix(); rlLoadIdentity();
    rlMultMatrixf(MatrixToFloat(proj));
    rlMatrixMode(RL_MODELVIEW); rlLoadIdentity();
    rlMultMatrixf(MatrixToFloat(view));
    rlEnableDepthTest();
    rlDisableBackfaceCulling();
    lightVP_ = MatrixMultiply(view, proj);
    inShadow_ = true;
    BeginShaderMode(depth_);
}

void Renderer::endShadowPass() {
    EndShaderMode();
    rlDrawRenderBatchActive();
    rlEnableBackfaceCulling();
    rlMatrixMode(RL_PROJECTION); rlPopMatrix();
    rlMatrixMode(RL_MODELVIEW); rlLoadIdentity();
    EndTextureMode();
    inShadow_ = false;
    shadowValid_ = true;
}

void Renderer::setMode(ShadeMode m) {
    if (inShadow_ || mode_ == m) return;
    rlDrawRenderBatchActive();
    int v = m;
    SetShaderValue(lit_, locMode_, &v, SHADER_UNIFORM_INT);
    mode_ = m;
}

void Renderer::setPaint(Color c, float flake, float matte) {
    if (inShadow_) return;
    rlDrawRenderBatchActive();
    Vector3 p{c.r / 255.f, c.g / 255.f, c.b / 255.f};
    SetShaderValue(lit_, locPaint_, &p, SHADER_UNIFORM_VEC3);
    SetShaderValue(lit_, locFlake_, &flake, SHADER_UNIFORM_FLOAT);
    SetShaderValue(lit_, locMatte_, &matte, SHADER_UNIFORM_FLOAT);
}

void Renderer::setLamps(float head, float brake, float indL, float indR, float reverse) {
    if (inShadow_) return;
    rlDrawRenderBatchActive();
    float l[4] = {head, brake, indL, indR};
    SetShaderValue(lit_, locLamps_, l, SHADER_UNIFORM_VEC4);
    SetShaderValue(lit_, locReverse_, &reverse, SHADER_UNIFORM_FLOAT);
}

void Renderer::setSkin(int stations, float halfWidth, const Vector3* disp, int count) {
    if (inShadow_) return;
    rlDrawRenderBatchActive();
    int on = count > 0 && stations >= 2 ? 1 : 0;
    SetShaderValue(lit_, locSkin_, &on, SHADER_UNIFORM_INT);
    if (!on) return;
    SetShaderValue(lit_, locStations_, &stations, SHADER_UNIFORM_INT);
    SetShaderValue(lit_, locHalfW_, &halfWidth, SHADER_UNIFORM_FLOAT);
    SetShaderValueV(lit_, locDisp_, disp, SHADER_UNIFORM_VEC3, count > 96 ? 96 : count);
}

Material& Renderer::material(Texture2D albedo, Texture2D matTex) {
    if (inShadow_) return depthMat_;
    mat_.maps[MATERIAL_MAP_ALBEDO].texture = albedo.id ? albedo : white_;
    mat_.maps[MATERIAL_MAP_ALBEDO].color = WHITE;
    mat_.maps[MATERIAL_MAP_METALNESS].texture = matTex.id ? matTex : white_;
    return mat_;
}

Material& Renderer::vertexMaterial() { return material(white_, white_); }

void Renderer::drawSky(const Camera3D& cam) {
    setMode(kSky);
    rlDisableDepthMask();
    rlDisableBackfaceCulling();
    DrawMesh(sky_, material(white_, white_), MatrixTranslate(cam.position.x, cam.position.y, cam.position.z));
    rlEnableBackfaceCulling();
    rlEnableDepthMask();
}

void Renderer::drawGroundPlane(Vector3 c) {
    setMode(kGround);
    DrawMesh(ground_, material(white_, white_), MatrixTranslate(std::round(c.x / 100) * 100, -0.03f, std::round(c.z / 100) * 100));
}

}  // namespace ids_render
