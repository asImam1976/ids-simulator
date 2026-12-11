// IDS Engine - tracked running gear (skid steering, track-terrain contact).
//
// A tracked vehicle reuses the soft-body chassis and the road-wheel suspension of Vehicle: every
// "axle" in the profile is a road-wheel station and each road wheel carries one segment of the
// track's ground contact. What changes is the contact and drive model:
//
//  * Track-terrain shear: each contact segment develops thrust from the shear displacement of the
//    soil under its pads (Bekker / Janosi-Hanamoto: tau = (c + p tan(phi)) (1 - exp(-j / K))),
//    with a lateral counterpart that resists side-slip. Soil parameters come from the surface
//    under the segment (surfaceSoil()). Turning resistance is not a fitted constant: it emerges
//    from the front and rear segments sliding sideways in opposite directions during a turn.
//  * Drive: one sprocket per side drives all segments on that side at the belt speed. Engine and
//    gearbox drive both sprockets through the main differential; a geared (double-differential)
//    steering unit imposes a sprocket speed difference proportional to the commanded path
//    curvature, and with the gearbox in neutral it counter-rotates the tracks (pivot turn) at a
//    rate set by engine speed. Steering power is drawn from the engine.
//
// All figures are generic and PROVISIONAL (public, approximate values for the vehicle class);
// they are not the data of any specific in-service vehicle.
#pragma once
#include <string>
#include "ids/json.h"
#include "ids/terrain.h"

namespace ids {

struct TrackSpec {
    bool enabled = false;
    double width = 0.38;              // track (pad) width [m]
    double contactLength = 3.4;       // ground contact length of one track [m]
    double sprocketRadius = 0.29;     // drive sprocket pitch radius [m]
    double sprocketX = 2.3;           // sprocket position (front drive if > 0) [m], rendering
    double idlerX = -2.3;             // idler position [m], rendering
    double sprocketZ = 0.75, idlerZ = 0.65, returnZ = 0.95;  // heights for the drawn track run [m]
    double sideInertia = 45;          // sprocket + track + road wheels, reflected to sprocket [kg m^2]
    double brakeTorqueSide = 28000;   // service brake per side at full pedal [N m]
    double internalRolling = 0.025;   // track-system internal resistance coefficient (pins, rollers)
    double lateralFactor = 0.85;      // lateral shear capacity relative to longitudinal (grousers)
    // geared steering
    double maxSteerTorque = 16000;    // per-side differential torque the steering unit can apply [N m]
    double steerWheelbase = 2.6;      // equivalent wheelbase for curvature command (tan(delta)/L) [m]
    double pivotRatio = 55;           // engine speed / sprocket counter-rotation speed in neutral
    bool pivotInNeutral = true;
    double pivotMaxKph = 2.0;         // assessment: a "pivot turn" is a turn below this speed

    static TrackSpec fromJson(const Json& j);
};

// Terrain parameters for track shear (per surface). Wetness scales the friction angle.
struct SoilParams {
    double cohesion;      // c [Pa]
    double phiDeg;        // internal friction angle (pad friction on sealed surfaces) [deg]
    double shearK;        // longitudinal shear deformation modulus K [m]
    double shearKy;       // lateral shear deformation modulus [m]
    double extraRolling;  // compaction / bulldozing resistance coefficient on soft ground
};
SoilParams surfaceSoil(Surface s, bool wet);

struct TrackState {
    double omega[2] = {0, 0};         // sprocket speed [rad/s], 0 = left, 1 = right
    double travel[2] = {0, 0};        // belt travel [m] (rendering)
    double steerTorque = 0;           // applied differential torque (+ = left track forward) [N m]
    double targetDeltaOmega = 0;      // commanded omega_left - omega_right [rad/s]
    double thrust[2] = {0, 0};        // total longitudinal ground force per side [N]
    double load[2] = {0, 0};          // total vertical load per side [N]
    bool pivoting = false;            // neutral-steer pivot commanded this tick
};

}  // namespace ids
