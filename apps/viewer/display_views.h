// IDS viewer - cameras for the driver's displays: off-axis views for one or three monitors,
// head-tracked eye views for a VR headset, and mirrors / a small panel placed in the 3D cab.
#pragma once
#include "raylib.h"
#include "ids/display.h"
#include "ids/vehicle.h"

namespace ids_view {

// The driver's head in world coordinates: eye position and the straight-ahead axes.
struct Head {
    ids::Vec3 eye, fwd, up, right;
    // eye-frame (x right, y up, z back) direction -> world
    ids::Vec3 toWorld(const ids::Vec3& v) const { return right * v.x + up * v.y - fwd * v.z; }
};

// Like BeginMode3D, but with an asymmetric frustum given at distance 1 (l, r, b, t).
// End with raylib's EndMode3D().
void beginOffAxis3D(const Camera3D& cam, double l, double r, double b, double t);

// Camera for one monitor of the rig. fovy is set to a nominal 60 degrees so the renderer keeps
// full detail (it uses narrow fovy to recognise mirror views).
Camera3D screenCamera(const Head& h, const ids::DisplayRig::Screen& s);

// Camera for one VR eye: pos/quat in the seat space (x right, y up, -z forward, metres),
// seated at the vehicle's eye point 'eyeBody'.
Camera3D eyeCamera(const ids::Vehicle& v, const ids::Vec3& eyeBody, const float pos[3], const float quat[4]);
// Head direction in vehicle body axes (for mirror-check detection), from a seat-space orientation.
ids::Vec3 headForwardBody(const float quat[4]);

// Mirror images (render textures from the mirror cameras) drawn at the mirrors' places on the
// vehicle, facing the driver's eye. Call inside a 3D view.
void drawMirrorsInWorld(const ids::Vehicle& v, const RenderTexture2D* tex, int count, Vector3 eye);
// A small panel (render texture) floating in front of and below the driver's eye; always on top.
void drawPanelInWorld(const ids::Vehicle& v, const ids::Vec3& eyeBody, Texture2D tex);

// Make the window one borderless window over all monitors (triple screen). Returns a note for the log.
const char* spanWindowOverMonitors();

}  // namespace ids_view
