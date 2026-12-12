// IDS Engine - tracked running gear. See tracks.h for the model.
#include <algorithm>
#include <cmath>
#include "ids/tracks.h"
#include "ids/vehicle.h"

namespace ids {

TrackSpec TrackSpec::fromJson(const Json& j) {
    TrackSpec t;
    if (!j.isObject()) return t;
    t.enabled = j.getBool("enabled", true);
    t.width = j.get("width", t.width);
    t.contactLength = j.get("contact_length", t.contactLength);
    t.sprocketRadius = j.get("sprocket_radius", t.sprocketRadius);
    t.sprocketX = j.get("sprocket_x", t.sprocketX);
    t.idlerX = j.get("idler_x", t.idlerX);
    t.sprocketZ = j.get("sprocket_z", t.sprocketZ);
    t.idlerZ = j.get("idler_z", t.idlerZ);
    t.returnZ = j.get("return_z", t.returnZ);
    t.sideInertia = j.get("side_inertia", t.sideInertia);
    t.brakeTorqueSide = j.get("brake_torque_side", t.brakeTorqueSide);
    t.internalRolling = j.get("internal_rolling", t.internalRolling);
    t.lateralFactor = j.get("lateral_factor", t.lateralFactor);
    const Json& s = j["steering"];
    t.maxSteerTorque = s.get("max_steer_torque", t.maxSteerTorque);
    t.steerWheelbase = s.get("equivalent_wheelbase", t.steerWheelbase);
    t.pivotRatio = s.get("pivot_ratio", t.pivotRatio);
    t.pivotInNeutral = s.getBool("pivot_in_neutral", t.pivotInNeutral);
    t.pivotMaxKph = s.get("pivot_max_kph", t.pivotMaxKph);
    return t;
}

SoilParams surfaceSoil(Surface s, bool wet) {
    // Representative values for steel tracks with rubber pads (sealed surfaces) and for common
    // soils (Wong, "Theory of Ground Vehicles", typical ranges). PROVISIONAL.
    SoilParams p;
    switch (s) {
        case Surface::Asphalt:  p = {0, 38.7, 0.008, 0.010, 0.010}; break;
        case Surface::Concrete: p = {0, 38.7, 0.008, 0.010, 0.010}; break;
        case Surface::Gravel:   p = {1000, 33, 0.025, 0.030, 0.020}; break;
        case Surface::Dirt:     p = {3000, 30, 0.025, 0.030, 0.025}; break;
        case Surface::Grass:    p = {5000, 27, 0.030, 0.035, 0.030}; break;
        case Surface::Mud:      p = {7000, 10, 0.040, 0.045, 0.050}; break;
        case Surface::Sand:     p = {1000, 30, 0.025, 0.030, 0.060}; break;   // dry sand (Wong); wet sand firmer, see below
        default:                p = {0, 35, 0.010, 0.012, 0.012}; break;
    }
    if (wet) {
        double k = surfaceProps(s).muWetScale;
        p.phiDeg = rad2deg(std::atan(std::tan(deg2rad(p.phiDeg)) * k));
        p.cohesion *= (s == Surface::Sand) ? 1.7 : 0.8;   // damp sand gains apparent cohesion
    }
    return p;
}

// ---------------------------------------------------------------- control (100 Hz)

void Vehicle::controlUpdateTracked(double /*dt*/, double delta) {
    const TrackSpec& T = prof_.tracks;
    const auto& ps = pt_.state();
    for (auto& w : wheels_) w.steerAngle = 0;
    double lock = std::max(1.0, prof_.steering.lockToLockDeg / 2);
    double steerNorm = clamp(steerWheelDeg_ / lock, -1.0, 1.0);
    bool neutral = prof_.gearbox.type == TransmissionType::Automatic ? ps.autoMode == 'N' : ps.gear == 0;
    double gauge = prof_.axles.empty() ? 2.5 : prof_.axles[0].track;
    double Rs = T.sprocketRadius;
    // Left steer (positive) yaws the vehicle left: the right track runs faster (omegaL - omegaR < 0).
    if (neutral && T.pivotInNeutral && ps.running) {
        track_.targetDeltaOmega = -steerNorm * std::max(0.0, ps.engineOmega) / std::max(1.0, T.pivotRatio);
        track_.pivoting = std::fabs(steerNorm) > 0.05;
    } else {
        double kappa = std::tan(delta) / std::max(0.5, T.steerWheelbase);   // commanded path curvature [1/m]
        double vMean = 0.5 * (track_.omega[0] + track_.omega[1]) * Rs;
        track_.targetDeltaOmega = -kappa * gauge * vMean / Rs;
        track_.pivoting = false;
    }
}

// ---------------------------------------------------------------- physics (2 kHz)

void Vehicle::physicsStepTracked(double dt, const Terrain& t) {
    const TrackSpec& T = prof_.tracks;
    updateFrame();
    body_.clearForces();
    body_.accumulateGravity();
    body_.accumulateBeamForces();
    body_.collideTerrain(t, dt);

    Vec3 v = body_.averageVelocity();
    double sp = v.length();
    if (sp > 0.5) {
        Vec3 drag = v * (-0.5 * 1.2 * prof_.cd * prof_.frontalArea * sp);
        double m = 0; for (int c : chassis_) m += body_.nodes[static_cast<std::size_t>(c)].mass;
        for (int c : chassis_) body_.nodes[static_cast<std::size_t>(c)].force += drag * (body_.nodes[static_cast<std::size_t>(c)].mass / m);
    }
    waterForces(t);

    const double Rs = T.sprocketRadius;
    int perSide[2] = {0, 0};
    for (auto& w : wheels_) ++perSide[w.side > 0 ? 0 : 1];
    double totalMass = prof_.curbMass + payload_;
    track_.thrust[0] = track_.thrust[1] = 0;
    track_.load[0] = track_.load[1] = 0;

    for (auto& w : wheels_) {
        int si = w.side > 0 ? 0 : 1;
        Node& hub = body_.nodes[static_cast<std::size_t>(w.hub)];
        double R = w.tyre.radius;
        Vec3 n = t.normal(hub.pos.x, hub.pos.y);
        double gh = t.height(hub.pos.x, hub.pos.y);
        double dist = (hub.pos.z - gh) * n.z;
        double pen = R - dist;
        Vec3 fw = frame_.c0;
        Vec3 f = (fw - n * fw.dot(n)).normalized();
        Vec3 l = n.cross(f);
        double vx = hub.vel.dot(f), vy = hub.vel.dot(l);
        double fz = 0;
        if (pen > 0) fz = std::max(0.0, w.tyre.verticalStiffness * pen - w.tyre.verticalDamping * hub.vel.dot(n));
        w.surface = t.surface(hub.pos.x, hub.pos.y);
        SoilParams soil = surfaceSoil(w.surface, t.isWet(hub.pos.x, hub.pos.y));

        double vt = track_.omega[si] * Rs;          // belt speed relative to the hull
        double slip = vt - vx;
        double V = std::max(std::fabs(vt), std::fabs(vx));
        double a = V / std::max(0.2, 0.5 * T.contactLength);   // rate at which pads leave the contact
        double fx = 0, fy = 0;
        if (fz > 0) {
            double area = T.width * T.contactLength / std::max(1, perSide[si]);
            double fmax = soil.cohesion * area + fz * std::tan(deg2rad(soil.phiDeg));
            double fmaxY = fmax * T.lateralFactor;
            w.shearX = (w.shearX + slip * dt) / (1 + a * dt);
            w.shearY = (w.shearY - vy * dt) / (1 + a * dt);
            w.shearX = clamp(w.shearX, -6 * soil.shearK, 6 * soil.shearK);
            w.shearY = clamp(w.shearY, -6 * soil.shearKy, 6 * soil.shearKy);
            fx = fmax * (1 - std::exp(-std::fabs(w.shearX) / soil.shearK)) * sign(w.shearX);
            fy = fmaxY * (1 - std::exp(-std::fabs(w.shearY) / soil.shearKy)) * sign(w.shearY);
            // Low-speed damping of the shear spring (holds the vehicle still on a slope without ringing).
            double ls = clamp(1.0 - V / 1.0, 0.0, 1.0);
            double mEff = totalMass / std::max<std::size_t>(1, wheels_.size());
            double cd = 2 * 0.7 * std::sqrt(fmax / soil.shearK * mEff);
            fx += cd * slip * ls;
            fy -= cd * vy * ls;
            // Combined slip: shear strength is shared between thrust and side force.
            double e = std::sqrt(std::pow(fx / std::max(1.0, fmax), 2) + std::pow(fy / std::max(1.0, fmaxY), 2));
            if (e > 1) { fx /= e; fy /= e; }
        } else {
            w.shearX = w.shearY = 0;
        }
        double rollCoef = soil.extraRolling + T.internalRolling;
        double roll = -rollCoef * fz * std::tanh(vx / 0.3);
        Vec3 ft = f * (fx + roll) + l * fy;
        hub.force += ft + n * fz;
        w.contactPoint = hub.pos - n * dist;
        if (fz > 0) applyCouple((n * (-dist)).cross(ft));
        w.ts.fx = fx; w.ts.fy = fy; w.ts.fz = fz; w.ts.mz = 0; w.ts.contact = fz > 0;
        w.ts.kappa = slip / std::max(0.5, V); w.ts.alpha = std::atan2(vy, std::max(0.5, std::fabs(vx)));
        w.ts.mu = std::tan(deg2rad(soil.phiDeg));
        track_.thrust[si] += fx; track_.load[si] += fz;
        const Beam& sb = body_.beams[static_cast<std::size_t>(w.springBeam)];
        Vec3 d = body_.nodes[static_cast<std::size_t>(sb.b)].pos - hub.pos;
        w.compression = sb.originalRest - d.length();
    }

    // Engine and gearbox drive both sprockets through the main differential.
    const auto& ps = pt_.state();
    double wMean = 0.5 * (track_.omega[0] + track_.omega[1]);
    double load = -(track_.thrust[0] + track_.thrust[1]) * Rs;
    double driveTotal = pt_.physicsStep(dt, wMean, load, 2 * T.sideInertia);

    // Geared steering unit: drives the sprocket speed difference towards the commanded value,
    // limited by its torque capacity; the power it puts into the tracks comes from the engine.
    double dOmega = track_.omega[0] - track_.omega[1];
    double tMax = ps.running ? T.maxSteerTorque : 0.0;
    double kp = T.maxSteerTorque / 0.6;
    double ts = clamp(kp * (track_.targetDeltaOmega - dOmega), -tMax, tMax);
    track_.steerTorque = ts;
    double steerPower = ts * dOmega;   // into the tracks (negative = regenerated)
    pt_.setAuxLoad(std::max(0.0, steerPower) / std::max(30.0, ps.engineOmega));

    bool parkLock = prof_.gearbox.type == TransmissionType::Automatic && ps.autoMode == 'P';
    double hbIn = std::max(in_.handbrake * clamp(faults_.handbrakeFactor, 0.0, 1.0), ps.springBrakesApplied ? 1.0 : 0.0);
    for (int si = 0; si < 2; ++si) {
        double tb = ps.brakePressure * T.brakeTorqueSide * water_.brakeFactor() + hbIn * prof_.brakes.handbrakeTorque + (parkLock ? T.brakeTorqueSide : 0.0);
        double tNet = 0.5 * driveTotal + (si == 0 ? ts : -ts) - track_.thrust[si] * Rs;
        double& om = track_.omega[si];
        if (std::fabs(om) < 0.3 && std::fabs(tNet) <= tb) {
            om = 0;
        } else {
            double dir = std::fabs(om) > 1e-6 ? sign(om) : sign(tNet);
            double nw = om + (tNet - dir * tb) / T.sideInertia * dt;
            if (om != 0 && sign(nw) != sign(om) && tb > 0) nw = 0;
            om = nw;
        }
        track_.travel[si] += om * Rs * dt;
    }
    // Road wheels roll with their track (rendering and telemetry).
    for (auto& w : wheels_) {
        int si = w.side > 0 ? 0 : 1;
        w.omega = track_.omega[si] * Rs / std::max(0.05, w.tyre.radius);
        w.driveTorque = 0.5 * driveTotal; w.brakeTorque = ps.brakePressure * T.brakeTorqueSide;
        w.spinAngle = std::fmod(track_.travel[si] / std::max(0.05, w.tyre.radius), 2 * kPi);
    }

    for (auto& ef : extForces_) body_.nodes[static_cast<std::size_t>(ef.first)].force += ef.second;
    extForces_.clear();
    body_.integrate(dt);
}

}  // namespace ids
