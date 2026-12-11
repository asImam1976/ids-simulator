// IDS Engine - water crossings (fords) for wheeled and tracked vehicles. See docs/OFFROAD.md.
//
// A ford is a basin in the ground (Terrain::water()). While a vehicle stands in it:
//  * buoyancy: the hull below the water line displaces water, rho g V, with V = length x width x
//    immersion x displacement factor (a car fills with water, a sealed armoured hull much less).
//    It takes load off the tyres, so traction falls as the water gets deeper;
//  * drag: water resistance 0.5 rho Cd A v|v| on the immersed frontal (and side) area, which is why
//    fords are crossed at walking pace;
//  * bow wave: at speed the water piles up in front, rising v^2 / 4g at the front of the vehicle;
//  * air intake: water over the intake height (still water + bow wave) stops the engine and it will
//    not restart (hydrolock, cleared by the instructor's "repair");
//  * wet brakes: brakes that were under water work at half effect until dried by light braking.
// All figures are generic PLACEHOLDERS for training, not data of any particular vehicle.
#include "ids/vehicle.h"
#include <algorithm>
#include <cmath>

namespace ids {

static constexpr double kRhoWater = 1000.0, kG = 9.81, kWaterCd = 1.0;

void Vehicle::waterForces(const Terrain& t) {
    if (t.water().empty()) { water_.inWater = false; water_.depth = water_.immersion = water_.buoyancy = water_.drag = 0; water_.intakeFlooded = false; return; }
    double wade = 0;
    for (auto& w : wheels_) {
        const Node& hub = body_.nodes[static_cast<std::size_t>(w.hub)];
        wade = std::max(wade, t.waterDepth(hub.pos.x, hub.pos.y));
    }
    double centreDepth = t.waterDepth(pos_.x, pos_.y);
    wade = std::max(wade, centreDepth);
    water_.depth = wade;
    water_.inWater = wade > 0.02;
    if (!water_.inWater) { water_.immersion = water_.buoyancy = water_.drag = 0; water_.intakeFlooded = false; return; }

    double level = t.height(pos_.x, pos_.y) + centreDepth;   // water surface
    double hullBottom = pos_.z + prof_.frameHeight;
    double immersion = clamp(level - hullBottom, 0.0, std::max(0.1, prof_.height - prof_.frameHeight));
    water_.immersion = immersion;

    Vec3 v = body_.averageVelocity();
    double vx = v.dot(frame_.c0), vy = v.dot(frame_.c1);
    double wetH = std::min(wade, prof_.height);              // wheels and hull in the water
    double fx = -0.5 * kRhoWater * kWaterCd * prof_.width * wetH * vx * std::fabs(vx);
    double fy = -0.5 * kRhoWater * kWaterCd * prof_.length * wetH * vy * std::fabs(vy);
    double buoy = kRhoWater * kG * prof_.length * prof_.width * immersion * prof_.displacementFactor;
    double weight = (prof_.curbMass + payload_) * kG;
    buoy = std::min(buoy, 0.98 * weight);                    // no swimming: amphibious operation is not simulated
    water_.buoyancy = buoy;
    water_.drag = std::sqrt(fx * fx + fy * fy);
    Vec3 f = frame_.c0 * fx + frame_.c1 * fy + Vec3{0, 0, buoy};
    double m = 0; for (int c : chassis_) m += body_.nodes[static_cast<std::size_t>(c)].mass;
    if (m <= 0) return;
    for (int c : chassis_) body_.nodes[static_cast<std::size_t>(c)].force += f * (body_.nodes[static_cast<std::size_t>(c)].mass / m);

    double bow = vx > 0 ? vx * vx / (4 * kG) : 0;
    water_.intakeFlooded = wade + bow > prof_.intakeHeight;
    // brakes under water
    for (auto& w : wheels_) {
        const Node& hub = body_.nodes[static_cast<std::size_t>(w.hub)];
        if (t.waterDepth(hub.pos.x, hub.pos.y) > w.tyre.radius * 0.6) { water_.brakeWet = 1.0; break; }
    }
}

void Vehicle::waterControl(double dt) {
    auto& ps = pt_.state();
    if (water_.intakeFlooded && ps.running) water_.hydrolocked = true;
    if (water_.hydrolocked && ps.running) pt_.forceStall();
    if (water_.brakeWet > 0 && !water_.inWater) {
        // light braking on the move dries the linings (heat); they also dry slowly on their own
        double speed = std::fabs(body_.averageVelocity().dot(frame_.c0));
        double dry = 0.004 + 0.06 * clamp(ps.brakePressure, 0.0, 1.0) * std::min(speed, 10.0);
        water_.brakeWet = std::max(0.0, water_.brakeWet - dry * dt);
    }
}

}  // namespace ids
