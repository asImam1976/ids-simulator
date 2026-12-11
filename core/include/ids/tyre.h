// IDS Engine - tyre model.
// Magic-Formula style force curves with combined slip (normalised slip similarity),
// load-sensitive friction, transient (relaxation length) slip states so the tyre
// behaves correctly at very low speed and standstill (hill holds, creeping, parking),
// and self-aligning moment via pneumatic trail for force feedback.
#pragma once
#include "ids/math.h"

namespace ids {

struct TyreParams {
    double radius = 0.36;            // loaded radius [m]
    double width = 0.265;
    double verticalStiffness = 250e3;  // N/m
    double verticalDamping = 1500;     // N s/m
    double mu = 1.0;                   // peak friction coefficient on dry asphalt
    double loadSensitivity = 0.08;     // mu drop per unit of Fz/Fz0 above 1
    double nominalLoad = 5000;         // Fz0 [N]
    double peakSlipRatio = 0.10;       // kappa at peak Fx
    double peakSlipAngle = deg2rad(7); // alpha at peak Fy
    double C = 1.6, E = 0.3;           // Magic Formula shape on normalised slip (peak at 1)
    double relaxLong = 0.20;           // relaxation lengths [m]
    double relaxLat = 0.45;
    double pneumaticTrail = 0.04;      // at zero slip [m]
    bool dual = false;               // twin tyres (doubles capacity)
    double pressureKpa = 0;          // inflation pressure (aquaplaning speed); 0 = typical for the tyre type
};

// Grip left on standing water [0..1]. Full dynamic aquaplaning sets in near Horne's speed
// V = 6.36 * sqrt(p [kPa]) km/h (about 100 km/h for a car tyre, 165 km/h for a truck tyre) when the
// water is deep; a thinner film only lowers the grip, progressively from about 55 % of that speed.
inline double aquaplaneGrip(const TyreParams& p, double speedMs, double filmMm) {
    if (filmMm <= 0.05 || speedMs <= 0) return 1.0;
    double kpa = p.pressureKpa > 0 ? p.pressureKpa : (p.dual ? 690.0 : 250.0);
    double vhp = 6.36 * std::sqrt(kpa) / 3.6;
    double depth = clamp(filmMm / 3.0, 0.0, 1.0);
    double r = clamp((speedMs / vhp - 0.55) / 0.5, 0.0, 1.0);
    r = r * r * (3 - 2 * r);
    return 1.0 - 0.9 * depth * r;
}

struct TyreState {
    double u = 0, v = 0;     // transient deflection states
    double kappa = 0, alpha = 0;
    double fx = 0, fy = 0, fz = 0, mz = 0;
    double mu = 0;           // effective surface mu used
    bool contact = false;
};

// B such that sin(C*atan(B - E*(B - atan B))) peaks at normalised slip 1.
inline double mfPeakB(double C, double E) {
    double T = std::tan(kPi / (2.0 * C));
    double lo = 0, hi = 50;
    for (int i = 0; i < 40; ++i) {
        double m = 0.5 * (lo + hi);
        double g = m - E * (m - std::atan(m)) - T;
        (g > 0 ? hi : lo) = m;
    }
    return 0.5 * (lo + hi);
}

// Advance slip states and compute forces.
//  vx, vy: contact patch velocity in wheel frame (forward, left)
//  omegaR: wheel circumferential speed
//  fz: vertical load, surfaceMu: surface friction scale, dt: step
inline void tyreUpdate(const TyreParams& p, TyreState& s, double vx, double vy, double omegaR, double fz, double surfaceMu, double dt) {
    s.fz = fz;
    if (fz <= 0) { s.fx = s.fy = s.mz = 0; s.u *= 0.9; s.v *= 0.9; s.contact = false; return; }
    s.contact = true;
    double absVx = std::fabs(vx);
    // Transient slip (first-order relaxation). Integrated with an exact exponential for stability.
    auto relax = [dt](double state, double input, double absV, double sigma) {
        double a = absV / sigma;
        if (a < 1e-6) return state + input * dt;
        double e = std::exp(-a * dt);
        return state * e + (input / a) * (1 - e);
    };
    double slipVel = omegaR - vx;
    s.u = relax(s.u, slipVel, absVx, p.relaxLong);
    s.v = relax(s.v, -vy, absVx, p.relaxLat);
    s.u = clamp(s.u, -p.relaxLong, p.relaxLong);
    s.v = clamp(s.v, -p.relaxLat * 1.2, p.relaxLat * 1.2);
    s.kappa = s.u / p.relaxLong;
    s.alpha = std::atan(s.v / p.relaxLat);

    double load = fz / (p.nominalLoad * (p.dual ? 2.0 : 1.0));
    double mu = p.mu * surfaceMu * std::max(0.5, 1.0 - p.loadSensitivity * (load - 1.0));
    s.mu = mu;
    double D = mu * fz;

    double nk = s.kappa / p.peakSlipRatio, na = s.alpha / p.peakSlipAngle;
    double rho = std::sqrt(nk * nk + na * na);
    if (rho > 1e-9) {
        double Bn = mfPeakB(p.C, p.E);  // shape factor that puts the peak at rho = 1
        double z = Bn * rho;
        double F = D * std::sin(p.C * std::atan(z - p.E * (z - std::atan(z))));
        s.fx = F * nk / rho;
        s.fy = F * na / rho;
    } else { s.fx = s.fy = 0; }

    // Low speed damping avoids oscillation of the relaxation spring at standstill.
    double lowSpeed = clamp(1.0 - absVx / 3.0, 0.0, 1.0);
    if (lowSpeed > 0) {
        // Bounded so it damps standstill oscillation without inventing traction at launch.
        double lim = D * 1.05;
        s.fx += lowSpeed * clamp(1.5 * fz * slipVel, -0.3 * D, 0.3 * D);
        s.fy += lowSpeed * clamp(1.0 * fz * (-vy), -0.3 * D, 0.3 * D);
        s.fx = clamp(s.fx, -lim, lim);
        s.fy = clamp(s.fy, -lim, lim);
    }
    // Self-aligning moment: pneumatic trail collapses as slip angle approaches the peak.
    double trail = p.pneumaticTrail * std::max(0.0, 1.0 - std::fabs(s.alpha) / (1.6 * p.peakSlipAngle));
    s.mz = -trail * s.fy;
}

}  // namespace ids
