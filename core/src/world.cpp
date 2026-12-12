#include "ids/world.h"

namespace ids {

int World::addVehicle(const VehicleProfile& p, double x, double y, double heading) {
    auto v = std::make_unique<Vehicle>(p);
    v->spawn(terrain, x, y, heading);
    vehicles.push_back(std::move(v));
    boxContact_.emplace_back();
    trailerContact_.emplace_back();
    dynContact_.emplace_back();
    return static_cast<int>(vehicles.size()) - 1;
}

void World::tick(const std::vector<DriverInputs>& inputs) {
    if (external) {
        external->step(*this, inputs, kControlDt);
        time_ += kControlDt;
        ++ticks_;
        return;
    }
    for (std::size_t i = 0; i < vehicles.size(); ++i) {
        DriverInputs in = i < inputs.size() ? inputs[i] : DriverInputs{};
        Vehicle& v = *vehicles[i];
        v.controlUpdate(kControlDt, in, time_);
        const auto& ps = v.powertrain().state();
        if (ps.gearGrind) events_.push_back({time_, "gear_grind", "gear change refused (clutch not pressed)", 0, static_cast<int>(i)});
        if (v.transfer().refused) events_.push_back({time_, "transfer_refused", v.transfer().refusedWhy, 0, static_cast<int>(i)});
    }
    const bool rec = recovery.enabled();
    if (rec) recovery.control(*this, kControlDt);
    for (int s = 0; s < kSubsteps; ++s) {
        if (rec) recovery.applyForces(*this, kPhysicsDt);
        for (std::size_t i = 0; i < vehicles.size(); ++i) {
            Vehicle& v = *vehicles[i];
            bool wasRunning = v.powertrain().state().running;
            v.physicsStep(kPhysicsDt, terrain);
            if (wasRunning && v.powertrain().state().stalledEvent) {
                events_.push_back({time_, "stall", "engine stalled", v.powertrain().state().engineRpm, static_cast<int>(i)});
                v.powertrain().state().stalledEvent = false;
            }
            if (v.trailer())
                for (auto& he : v.drainHitchEvents()) events_.push_back({time_, he.first, he.second, v.telemetry().speed, static_cast<int>(i)});
        }
        if (rec) recovery.stepCasualty(*this, kPhysicsDt);
        // Collisions are evaluated every 4th substep (500 Hz) as forces for the next steps.
        if (s % 4 == 0) {
            for (std::size_t i = 0; i < vehicles.size(); ++i) {
                collideObstacles(*vehicles[i], static_cast<int>(i), false);
                if (vehicles[i]->trailer()) collideObstacles(*vehicles[i]->trailer(), static_cast<int>(i), true);
            }
            if (vehicles.size() > 1) collideVehicles();
            if (!dynamics.empty())
                for (std::size_t i = 0; i < vehicles.size(); ++i) {
                    collideDynamics(*vehicles[i], static_cast<int>(i), s * kPhysicsDt, false);
                    if (vehicles[i]->trailer()) collideDynamics(*vehicles[i]->trailer(), static_cast<int>(i), s * kPhysicsDt, true);
                }
        }
    }
    time_ += kControlDt;
    ++ticks_;
}

void World::collideDynamics(Vehicle& v, int vi, double tOffset, bool trailer) {
    // AI vehicles are boxes moving at constant velocity during the tick; pedestrians are cylinders.
    // A vehicle node inside a box is pushed out and its approaching velocity exchanged with the box
    // (mass-weighted, the box keeps its kinematic path and TrafficSystem stops it after the crash).
    SoftBody& b = v.body();
    Vec3 vp = v.position();
    double reachV = v.profile().length * 0.6 + 1.0;
    for (auto& d : dynamics) {
        Vec3 c = d.center + d.velocity * tOffset;
        double reach = reachV + std::max(d.length, d.width) * 0.6;
        if (std::fabs(c.x - vp.x) > reach || std::fabs(c.y - vp.y) > reach) continue;
        std::string key = (d.label.empty() ? (d.pedestrian ? "pedestrian " : "traffic vehicle ") + std::to_string(d.id) : d.label) + (trailer ? " (trailer)" : "");
        bool hit = false;
        double cs = std::cos(d.heading), sn = std::sin(d.heading);
        if (d.pedestrian) {
            // against the vehicle's footprint (a pedestrian fits between chassis nodes); a pedestrian
            // walking into a parked vehicle is not a collision by the vehicle, and gives no
            // meaningful reaction force on it
            Vec3 rel = v.frame().transposeMul(c - vp);
            double r = d.width * 0.5, speed = v.telemetry().speed;
            if (trailer) speed = vehicles[static_cast<std::size_t>(vi)]->telemetry().speed;
            if (std::fabs(rel.x) < v.profile().length * 0.5 + r && std::fabs(rel.y) < v.profile().width * 0.5 + r &&
                rel.z > -2.0 && rel.z < v.profile().height && speed > 0.5) {
                hit = true; d.hitSpeed = std::max(d.hitSpeed, speed);
            }
        }
        for (int ni : v.chassisNodes()) {
            if (d.pedestrian) break;
            Node& n = b.nodes[static_cast<std::size_t>(ni)];
            double rz = n.pos.z - c.z;
            if (rz < -0.3 || rz > d.height) continue;
            double dx = n.pos.x - c.x, dy = n.pos.y - c.y;
            double s = dx * cs + dy * sn, t = -dx * sn + dy * cs;
            double ps = d.length * 0.5 + n.radius - std::fabs(s), pt = d.width * 0.5 + n.radius - std::fabs(t);
            if (ps <= 0 || pt <= 0) continue;
            Vec3 nrm = ps < pt ? Vec3{cs, sn, 0} * sign(s) : Vec3{-sn, cs, 0} * sign(t);
            double pen = std::min(ps, pt);
            double vn = (n.vel - d.velocity).dot(nrm);
            n.pos += nrm * (pen * 0.5);
            if (vn < 0) {
                double k = d.mass / (d.mass + n.mass * 25.0);   // node stands for a share of the chassis
                n.vel -= nrm * (vn * (1.0 + 0.2) * k);
                d.hitSpeed = std::max(d.hitSpeed, -vn);
                b.stats.maxImpactSpeed = std::max(b.stats.maxImpactSpeed, -vn);
            }
            hit = true;
        }
        if (hit) {
            d.hitBy = vi;
            // one event per contact: a new event only after 1 s without touching this body
            auto& last = dynContact_[static_cast<std::size_t>(vi)];
            auto it = last.find(key);
            if (it == last.end() || time_ - it->second > 1.0)
                events_.push_back({time_, "collision", key, v.telemetry().speed, vi});
            last[key] = time_;
        }
    }
}

void World::collideObstacles(Vehicle& v, int vi, bool trailer) {
    SoftBody& b = v.body();
    std::set<std::string> touching;
    for (const auto& ob : terrain.obstacles()) {
        double reach = std::max(ob.area.length, ob.area.width) * 0.5 + 1.0;
        if ((Vec3{ob.area.center.x, ob.area.center.y, 0} - Vec3{v.position().x, v.position().y, 0}).length() > v.profile().length + reach) continue;
        double gz = terrain.height(ob.area.center.x, ob.area.center.y);
        for (std::size_t ni = 0; ni < b.nodes.size(); ++ni) {
            Node& n = b.nodes[ni];
            double rad = n.radius;
            for (const auto& w : v.wheels()) if (static_cast<std::size_t>(w.hub) == ni) rad = w.tyre.radius;
            if (n.pos.z - rad > gz + ob.height) continue;
            double s, t; ob.area.toLocal(n.pos.x, n.pos.y, s, t);
            double ps = ob.area.length * 0.5 + rad - std::fabs(s);
            double pt = ob.area.width * 0.5 + rad - std::fabs(t);
            if (ps <= 0 || pt <= 0) continue;
            if (ob.kind == Obstacle::Kind::Cone) {
                if (!knocked_.count(ob.id)) {
                    knocked_.insert(ob.id);
                    events_.push_back({time_, "cone_hit", trailer ? ob.id + " (trailer)" : ob.id, v.telemetry().speed, vi});
                }
                continue;  // cones are light: no meaningful reaction force on the vehicle
            }
            touching.insert(ob.id);
            double c = std::cos(ob.area.heading), sn = std::sin(ob.area.heading);
            Vec3 nrm = ps < pt ? Vec3{c, sn, 0} * sign(s) : Vec3{-sn, c, 0} * sign(t);
            double pen = std::min(ps, pt);
            double vn = n.vel.dot(nrm);
            if (vn < 0) b.stats.maxImpactSpeed = std::max(b.stats.maxImpactSpeed, -vn);
            // Contact is resolved on velocities/positions because forces are cleared at the start of
            // each physics step: remove approaching normal velocity (small restitution) and push out.
            if (vn < 0) n.vel -= nrm * (vn * 1.1);
            n.pos += nrm * (pen * 0.5);
        }
    }
    auto& contacts = trailer ? trailerContact_[static_cast<std::size_t>(vi)] : boxContact_[static_cast<std::size_t>(vi)];
    for (const auto& id : touching)
        if (!contacts.count(id))
            events_.push_back({time_, "collision", trailer ? id + " (trailer)" : id, v.telemetry().speed, vi});
    contacts = touching;
}

void World::collideVehicles() {
    // Node vs oriented bounding box of another trainee's vehicle or trailer; equal and opposite
    // reaction on that body's chassis. A tractor and its own trailer do not collide here (the
    // coupling's articulation stop covers cab contact).
    struct Body { Vehicle* v; int owner; bool trailer; };
    std::vector<Body> bodies;
    for (std::size_t i = 0; i < vehicles.size(); ++i) {
        bodies.push_back({vehicles[i].get(), static_cast<int>(i), false});
        if (vehicles[i]->trailer()) bodies.push_back({vehicles[i]->trailer(), static_cast<int>(i), true});
    }
    for (std::size_t bi = 0; bi < bodies.size(); ++bi)
        for (std::size_t bj = 0; bj < bodies.size(); ++bj) {
            if (bodies[bi].owner == bodies[bj].owner) continue;
            Vehicle& a = *bodies[bi].v;
            Vehicle& o = *bodies[bj].v;
            std::size_t i = static_cast<std::size_t>(bodies[bi].owner);
            int j = bodies[bj].owner;
            if ((a.position() - o.position()).length() > (a.profile().length + o.profile().length) * 0.6) continue;
            const Mat3& F = o.frame();
            Vec3 c = o.position();
            double hl = o.profile().length / 2, hw = o.profile().width / 2, hh = o.profile().height;
            bool hit = false;
            for (int ni : a.chassisNodes()) {
                Node& n = a.body().nodes[static_cast<std::size_t>(ni)];
                Vec3 lp = F.transposeMul(n.pos - c);
                if (std::fabs(lp.x) > hl || std::fabs(lp.y) > hw || lp.z < 0 || lp.z > hh) continue;
                double px = hl - std::fabs(lp.x), py = hw - std::fabs(lp.y);
                Vec3 nb = px < py ? Vec3{sign(lp.x), 0, 0} : Vec3{0, sign(lp.y), 0};
                Vec3 nw = F * nb;
                double pen = std::min(px, py);
                Vec3 ov = o.body().averageVelocity();
                double vn = (n.vel - ov).dot(nw);
                n.pos += nw * (pen * 0.5);
                if (vn < 0) {
                    // Inelastic exchange of normal momentum with the other vehicle's chassis.
                    Vec3 dv = nw * (-vn * 0.55);
                    n.vel += dv;
                    double mo = 0; for (int oi : o.chassisNodes()) mo += o.body().nodes[static_cast<std::size_t>(oi)].mass;
                    Vec3 dvo = dv * (-n.mass / mo);
                    for (int oi : o.chassisNodes()) o.body().nodes[static_cast<std::size_t>(oi)].vel += dvo;
                }
                hit = true;
            }
            std::string key = "vehicle_" + std::to_string(j) + (bodies[bj].trailer ? "_trailer" : "") + (bodies[bi].trailer ? " (trailer)" : "");
            auto& contacts = boxContact_[i];
            if (hit && !contacts.count(key)) {
                events_.push_back({time_, "collision", key, vehicles[i]->telemetry().speed, static_cast<int>(i)});
                contacts.insert(key);
            } else if (!hit) contacts.erase(key);
        }
}

}  // namespace ids
