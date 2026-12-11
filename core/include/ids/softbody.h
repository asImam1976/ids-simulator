// IDS Engine - node/beam soft-body structure.
//
// A vehicle body is a lattice of point masses (nodes) joined by damped springs (beams).
// Beams yield plastically past a strain limit (permanent deformation) and break past a
// second limit, which gives crash deformation and damage without separate rigid bodies.
// Integration is semi-implicit (symplectic) Euler at a fixed 2 kHz step.
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "ids/math.h"

namespace ids {

class Terrain;

struct Node {
    Vec3 pos, vel, force;
    double mass = 1.0, invMass = 1.0;
    double radius = 0.05;        // collision radius
    double friction = 0.8;       // ground friction coefficient for this node (body scrape)
    bool groundCollision = true;
    std::string tag;             // optional semantic label (e.g. "hub_FL", "ref_front")
};

enum class BeamType : std::uint8_t { Structure, Suspension, Mount };

struct Beam {
    int a = 0, b = 0;
    double restLength = 1.0;
    double stiffness = 1e5;      // N/m
    double damping = 100;        // N s/m
    double yieldStrain = 0.03;   // |strain| above which rest length creeps (plastic)
    double breakStrain = 0.25;   // |strain| above which the beam fails
    // Suspension-only: travel limits relative to rest geometry (bump stops), metres.
    double minLength = 0, maxLength = 1e9, stopStiffness = 0;
    BeamType type = BeamType::Structure;
    bool broken = false;
    bool deformable = true;
    double lastForce = 0;        // tension positive, for visualisation / FFB
    double originalRest = 1.0;
};

struct SoftBodyStats {
    int brokenBeams = 0;
    double plasticDeformation = 0;   // accumulated |rest length change| [m]
    double maxImpactSpeed = 0;       // largest node-into-obstacle normal speed seen [m/s]
};

class SoftBody {
public:
    int addNode(const Vec3& p, double mass, const std::string& tag = "");
    int addBeam(int a, int b, double stiffness, double damping, BeamType type = BeamType::Structure);
    int findNode(const std::string& tag) const;

    void clearForces();
    void accumulateBeamForces();
    void accumulateGravity();
    void collideTerrain(const Terrain& t, double dt);
    void integrate(double dt);

    void translate(const Vec3& d);
    void transform(const Mat3& R, const Vec3& pivot, const Vec3& offset);
    void zeroVelocities();
    void setNodeMass(int i, double m) { nodes[i].mass = m; nodes[i].invMass = m > 0 ? 1.0 / m : 0; }
    double totalMass() const;
    Vec3 centreOfMass() const;
    Vec3 averageVelocity() const;

    std::vector<Node> nodes;
    std::vector<Beam> beams;
    SoftBodyStats stats;
};

}  // namespace ids
