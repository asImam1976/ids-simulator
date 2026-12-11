#include "ids/softbody.h"
#include "ids/terrain.h"

namespace ids {

int SoftBody::addNode(const Vec3& p, double mass, const std::string& tag) {
    Node n; n.pos = p; n.mass = mass; n.invMass = mass > 0 ? 1.0 / mass : 0; n.tag = tag;
    nodes.push_back(n);
    return static_cast<int>(nodes.size()) - 1;
}

int SoftBody::addBeam(int a, int b, double stiffness, double damping, BeamType type) {
    Beam bm; bm.a = a; bm.b = b; bm.stiffness = stiffness; bm.damping = damping; bm.type = type;
    bm.restLength = bm.originalRest = (nodes[a].pos - nodes[b].pos).length();
    if (type != BeamType::Structure) bm.deformable = false;
    beams.push_back(bm);
    return static_cast<int>(beams.size()) - 1;
}

int SoftBody::findNode(const std::string& tag) const {
    for (std::size_t i = 0; i < nodes.size(); ++i) if (nodes[i].tag == tag) return static_cast<int>(i);
    return -1;
}

void SoftBody::clearForces() { for (auto& n : nodes) n.force = {}; }

void SoftBody::accumulateGravity() { for (auto& n : nodes) n.force.z -= n.mass * kGravity; }

void SoftBody::accumulateBeamForces() {
    for (auto& b : beams) {
        if (b.broken) continue;
        Node& na = nodes[b.a];
        Node& nb = nodes[b.b];
        Vec3 d = nb.pos - na.pos;
        double len = d.length();
        if (len < 1e-9) continue;
        Vec3 dir = d / len;
        double stretch = len - b.restLength;
        double relVel = (nb.vel - na.vel).dot(dir);
        double f = b.stiffness * stretch + b.damping * relVel;  // tension positive
        if (b.type == BeamType::Suspension) {
            if (len < b.minLength) f += b.stopStiffness * (len - b.minLength) + b.damping * relVel;
            if (len > b.maxLength) f += b.stopStiffness * (len - b.maxLength) + b.damping * relVel;
        }
        b.lastForce = f;
        na.force += dir * f;
        nb.force -= dir * f;

        if (b.deformable) {
            double strain = stretch / b.originalRest;
            if (std::fabs(strain) > b.breakStrain) {
                b.broken = true; ++stats.brokenBeams;
            } else if (std::fabs(strain) > b.yieldStrain) {
                // Plastic flow: move rest length toward current length so that strain stays at yield.
                double target = len - sign(stretch) * b.yieldStrain * b.originalRest;
                stats.plasticDeformation += std::fabs(target - b.restLength);
                b.restLength = target;
            }
        }
    }
}

void SoftBody::collideTerrain(const Terrain& t, double /*dt*/) {
    for (auto& n : nodes) {
        if (!n.groundCollision || n.invMass == 0) continue;
        double h = t.height(n.pos.x, n.pos.y);
        double pen = h + n.radius - n.pos.z;
        if (pen <= 0) continue;
        Vec3 nrm = t.normal(n.pos.x, n.pos.y);
        double vn = n.vel.dot(nrm);
        // Penalty contact scaled by node mass so behaviour is mass independent (~200 Hz contact).
        double k = n.mass * 1.6e6, c = n.mass * 1.6e3;
        double fn = std::max(0.0, k * pen * nrm.z - c * vn);
        n.force += nrm * fn;
        Vec3 vt = n.vel - nrm * vn;
        double vtl = vt.length();
        if (vtl > 1e-6) {
            double mu = n.friction * t.friction(n.pos.x, n.pos.y);
            double ft = std::min(mu * fn, n.mass * 2000.0 * vtl);
            n.force -= (vt / vtl) * ft;
        }
    }
}

void SoftBody::integrate(double dt) {
    for (auto& n : nodes) {
        if (n.invMass == 0) continue;
        n.vel += n.force * (n.invMass * dt);
        n.pos += n.vel * dt;
    }
}

void SoftBody::translate(const Vec3& d) { for (auto& n : nodes) n.pos += d; }

void SoftBody::transform(const Mat3& R, const Vec3& pivot, const Vec3& offset) {
    for (auto& n : nodes) { n.pos = R * (n.pos - pivot) + pivot + offset; n.vel = R * n.vel; }
}

void SoftBody::zeroVelocities() { for (auto& n : nodes) n.vel = {}; }

double SoftBody::totalMass() const { double m = 0; for (auto& n : nodes) m += n.mass; return m; }

Vec3 SoftBody::centreOfMass() const {
    Vec3 c; double m = 0;
    for (auto& n : nodes) { c += n.pos * n.mass; m += n.mass; }
    return m > 0 ? c / m : c;
}

Vec3 SoftBody::averageVelocity() const {
    Vec3 v; double m = 0;
    for (auto& n : nodes) { v += n.vel * n.mass; m += n.mass; }
    return m > 0 ? v / m : v;
}

}  // namespace ids
