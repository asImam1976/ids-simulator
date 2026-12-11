// IDS viewer - optional VR headset output through OpenXR (SteamVR, Meta Quest Link/Air Link,
// Windows Mixed Reality, Pimax, Varjo, Monado ...). Built only with IDS_WITH_OPENXR; without it
// every call reports that VR is not in this build.
//
// This file has no raylib or OpenXR types so it can be included anywhere; the implementation keeps
// windows.h / OpenXR headers away from raylib (their names collide).
#pragma once
#include <memory>
#include <string>

namespace ids_vr {

// One eye for this frame, in the seated space (metres; x right, y up, -z forward, origin at the
// seat position set by recenter()).
struct EyeView {
    float pos[3] = {0, 0, 0};
    float quat[4] = {0, 0, 0, 1};                 // x, y, z, w
    float angleLeft = -0.8f, angleRight = 0.8f;    // radians, left/down negative
    float angleUp = 0.8f, angleDown = -0.8f;
};

struct Frame {
    bool shouldRender = false;   // false: the runtime wants no pixels this frame (headset off, menu ...)
    bool tracked = false;        // head position and orientation valid
    EyeView eyes[2];
};

class Session {
public:
    Session();
    ~Session();
    static bool compiledIn();
    // Start OpenXR on the current OpenGL context (call after the window is open).
    bool init(int supersamplePercent, std::string* err);
    void shutdown();
    // Handle runtime events. Returns false once the runtime asks the program to close.
    bool poll();
    bool running() const;                 // the headset session is running (frames are wanted)
    // Wait for the headset's next frame. If it returns true, call endFrame() this loop.
    bool beginFrame(Frame& f);
    unsigned int acquire(int eye);        // OpenGL texture to draw this eye into (width() x height())
    void release(int eye);
    void endFrame(bool rendered);
    void recenter();                      // the driver's current head pose becomes the seat position
    int width() const;
    int height() const;
    bool srgbSwapchain() const;           // swapchain stores sRGB (write already-encoded colours, no GL_FRAMEBUFFER_SRGB)
    std::string description() const;      // runtime and headset names, for the log
private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};

}  // namespace ids_vr
