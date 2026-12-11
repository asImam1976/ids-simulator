#include "ids/traffic.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <map>

namespace ids {

// ---------------------------------------------------------------- configuration

TrafficConfig TrafficConfig::fromJson(const Json& j) {
    TrafficConfig c;
    if (!j.isObject()) return c;
    c.enabled = j.getBool("enabled", true);
    c.seed = static_cast<std::uint64_t>(j.get("seed", 1.0));
    c.vehicles = static_cast<int>(j.get("vehicles", 24.0));
    c.pedestrians = static_cast<int>(j.get("pedestrians", 24.0));
    c.activeRadius = j.get("active_radius_m", c.activeRadius);
    c.spawnMinDistance = j.get("spawn_min_distance_m", c.spawnMinDistance);
    c.initialMinDistance = j.get("initial_min_distance_m", c.initialMinDistance);
    c.speedFactorMin = j.get("speed_factor_min", c.speedFactorMin);
    c.speedFactorMax = j.get("speed_factor_max", c.speedFactorMax);
    c.timeHeadway = j.get("time_headway_s", c.timeHeadway);
    c.minGap = j.get("min_gap_m", c.minGap);
    c.maxAccel = j.get("max_accel", c.maxAccel);
    c.comfortDecel = j.get("comfort_decel", c.comfortDecel);
    c.cornerLatAccel = j.get("corner_lat_accel", c.cornerLatAccel);
    c.carelessPedestrianShare = j.get("careless_pedestrian_share", c.carelessPedestrianShare);
    c.crossingIntervalMin = j.get("crossing_interval_min_s", c.crossingIntervalMin);
    c.crossingIntervalMax = j.get("crossing_interval_max_s", c.crossingIntervalMax);
    c.joinTolerance = j.get("join_tolerance_m", c.joinTolerance);
    if (j.has("mix")) {
        const Json& m = j["mix"];
        c.mixCar = m.get("car", c.mixCar); c.mixBus = m.get("minibus", c.mixBus);
        c.mixTricycle = m.get("tricycle", c.mixTricycle); c.mixTruck = m.get("truck", c.mixTruck);
        c.mixArtic = m.get("artic", c.mixArtic);
    }
    c.vehicles = std::max(0, std::min(c.vehicles, 120));
    c.pedestrians = std::max(0, std::min(c.pedestrians, 120));
    return c;
}

Json TrafficConfig::toJson() const {
    Json j = Json::object();
    j["enabled"] = enabled; j["seed"] = static_cast<double>(seed);
    j["vehicles"] = vehicles; j["pedestrians"] = pedestrians;
    j["active_radius_m"] = activeRadius; j["spawn_min_distance_m"] = spawnMinDistance;
    j["careless_pedestrian_share"] = carelessPedestrianShare;
    return j;
}

// ---------------------------------------------------------------- helpers

static double headingOf(const Vec3& a, const Vec3& b) { return std::atan2(b.y - a.y, b.x - a.x); }
static double dist2d(const Vec3& a, const Vec3& b) { return std::hypot(a.x - b.x, a.y - b.y); }

void TrafficSystem::samplePolyline(const std::vector<Vec3>& pts, const std::vector<double>& acc, double s, Vec3& p, double& hdg) {
    if (pts.empty()) { p = {}; hdg = 0; return; }
    if (pts.size() == 1) { p = pts[0]; hdg = 0; return; }
    s = clamp(s, 0.0, acc.back());
    std::size_t i = static_cast<std::size_t>(std::upper_bound(acc.begin(), acc.end(), s) - acc.begin());
    if (i == 0) i = 1;
    if (i >= pts.size()) i = pts.size() - 1;
    double seg = acc[i] - acc[i - 1];
    double u = seg > 1e-9 ? (s - acc[i - 1]) / seg : 0;
    p = pts[i - 1] + (pts[i] - pts[i - 1]) * u;
    hdg = headingOf(pts[i - 1], pts[i]);
}

static void buildAcc(const std::vector<Vec3>& pts, std::vector<double>& acc) {
    acc.assign(pts.size(), 0);
    for (std::size_t i = 1; i < pts.size(); ++i) acc[i] = acc[i - 1] + dist2d(pts[i], pts[i - 1]);
}

static bool segmentsCross(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d) {
    auto cr = [](const Vec3& o, const Vec3& p, const Vec3& q) { return (p.x - o.x) * (q.y - o.y) - (p.y - o.y) * (q.x - o.x); };
    double d1 = cr(c, d, a), d2 = cr(c, d, b), d3 = cr(a, b, c), d4 = cr(a, b, d);
    return ((d1 > 0) != (d2 > 0)) && ((d3 > 0) != (d4 > 0)) && d1 != 0 && d2 != 0 && d3 != 0 && d4 != 0;
}

static double pointSegDist(const Vec3& p, const Vec3& a, const Vec3& b) {
    double dx = b.x - a.x, dy = b.y - a.y, L2 = dx * dx + dy * dy;
    double u = L2 > 1e-12 ? clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / L2, 0.0, 1.0) : 0;
    return std::hypot(p.x - (a.x + u * dx), p.y - (a.y + u * dy));
}

// ---------------------------------------------------------------- graph

void TrafficSystem::buildGraph(const Terrain& t) {
    lanes_.clear(); conns_.clear(); nodes_.clear();
    const Json& raw = t.raw();
    for (auto& lj : raw["lanes"].items()) {
        GLane l;
        l.id = lj.get("id", "lane");
        l.road = lj.has("road") ? lj["road"].str() : l.id;
        l.laneNo = static_cast<int>(lj.get("lane", -1.0));
        l.width = lj.get("width", 3.5);
        l.limit = clamp(lj.get("speed_limit_kph", 50.0), 5.0, 200.0);
        for (auto& p : lj["points"].items()) {
            Vec3 v{p[0].num(), p[1].num(), p.size() > 2 ? p[2].num() : 0.0};
            if (!l.pts.empty() && dist2d(v, l.pts.back()) < 1e-3) continue;
            l.pts.push_back(v);
        }
        if (l.pts.size() < 2) continue;
        buildAcc(l.pts, l.acc);
        if (l.length() < 2.0) continue;
        lanes_.push_back(std::move(l));
    }
    const std::size_t N = lanes_.size();
    auto endHdg = [&](const GLane& l) { return headingOf(l.pts[l.pts.size() - 2], l.pts.back()); };
    auto startHdg = [&](const GLane& l) { return headingOf(l.pts[0], l.pts[1]); };

    // junction nodes: clusters of lane ends within 15 m
    std::vector<int> parent(N);
    for (std::size_t i = 0; i < N; ++i) parent[i] = static_cast<int>(i);
    std::function<int(int)> find = [&](int x) { while (parent[static_cast<std::size_t>(x)] != x) x = parent[static_cast<std::size_t>(x)] = parent[static_cast<std::size_t>(parent[static_cast<std::size_t>(x)])]; return x; };
    for (std::size_t i = 0; i < N; ++i)
        for (std::size_t j = i + 1; j < N; ++j)
            if (dist2d(lanes_[i].pts.back(), lanes_[j].pts.back()) < 15.0) parent[static_cast<std::size_t>(find(static_cast<int>(i)))] = find(static_cast<int>(j));
    std::map<int, int> nodeOf;
    std::vector<int> nodeCount;
    for (std::size_t i = 0; i < N; ++i) {
        int r = find(static_cast<int>(i));
        auto it = nodeOf.find(r);
        int nid;
        if (it == nodeOf.end()) { nid = static_cast<int>(nodes_.size()); nodeOf[r] = nid; nodes_.push_back({}); nodeCount.push_back(0); }
        else nid = it->second;
        nodes_[static_cast<std::size_t>(nid)] += lanes_[i].pts.back();
        ++nodeCount[static_cast<std::size_t>(nid)];
        lanes_[i].endNode = nid;
    }
    for (std::size_t n = 0; n < nodes_.size(); ++n) nodes_[n] = nodes_[n] / static_cast<double>(nodeCount[n]);

    // successors and connectors (same join rule as the route planner: within the join distance,
    // at most a 120 degree heading change, so no U-turns)
    // Lane discipline on multi-lane approaches (keep right): turn right only from the outermost
    // lane of the road side, turn left only from the innermost one. Without it an AI car in the
    // left lane would cut across a trainee going straight on in the right lane.
    std::map<std::pair<std::string, int>, std::pair<int, int>> sideLanes;   // (road, side) -> (min, max |lane|)
    for (auto& l : lanes_) {
        auto key = std::make_pair(l.road, l.laneNo < 0 ? -1 : 1);
        auto it = sideLanes.find(key);
        int n = std::abs(l.laneNo);
        if (it == sideLanes.end()) sideLanes[key] = {n, n};
        else { it->second.first = std::min(it->second.first, n); it->second.second = std::max(it->second.second, n); }
    }
    for (std::size_t i = 0; i < N; ++i) {
      const auto& span = sideLanes[std::make_pair(lanes_[i].road, lanes_[i].laneNo < 0 ? -1 : 1)];
      for (int pass = 0; pass < 2 && lanes_[i].succ.empty(); ++pass) {
        const GLane& a = lanes_[i];
        double he = endHdg(a);
        for (std::size_t j = 0; j < N; ++j) {
            if (i == j) continue;
            const GLane& b = lanes_[j];
            double d = dist2d(b.pts.front(), a.pts.back());
            if (d > cfg_.joinTolerance) continue;
            double turn = wrapAngle(startHdg(b) - he);
            if (std::fabs(turn) > deg2rad(120)) continue;
            {
                // the next lane must start ahead of this lane's end, and this lane's end must lie
                // behind the next lane's start (short links inside a junction otherwise produce
                // connectors that double back on themselves)
                double hs0 = startHdg(b);
                double dx = b.pts.front().x - a.pts.back().x, dy = b.pts.front().y - a.pts.back().y;
                if (d > 2.0 && (dx * std::cos(he) + dy * std::sin(he) < -0.5 || dx * std::cos(hs0) + dy * std::sin(hs0) < -0.5)) continue;
            }
            if (pass == 0 && span.first != span.second) {
                if (turn < -deg2rad(35) && std::abs(a.laneNo) != span.second) continue;
                if (turn > deg2rad(35) && std::abs(a.laneNo) != span.first) continue;
            }
            Connector c;
            c.from = static_cast<int>(i); c.to = static_cast<int>(j); c.node = a.endNode; c.turn = turn;
            Vec3 p0 = a.pts.back(), p3 = b.pts.front();
            if (d < 0.3) c.pts = {p0, p3};
            else {
                double h = d * 0.5;
                Vec3 p1 = p0 + Vec3{std::cos(he), std::sin(he), 0} * h;
                double hs = startHdg(b);
                Vec3 p2 = p3 - Vec3{std::cos(hs), std::sin(hs), 0} * h;
                for (int k = 0; k <= 12; ++k) {
                    double u = k / 12.0, w = 1 - u;
                    c.pts.push_back(p0 * (w * w * w) + p1 * (3 * w * w * u) + p2 * (3 * w * u * u) + p3 * (u * u * u));
                }
            }
            buildAcc(c.pts, c.acc);
            // one successor per road side: no lane changes inside junctions (they would cross the
            // paths of the neighbouring lane); keep the nearest lane start of each road and direction
            bool replaced = false, skip = false;
            for (std::size_t k = 0; k < lanes_[i].succ.size(); ++k) {
                const GLane& o = lanes_[static_cast<std::size_t>(lanes_[i].succ[k])];
                if (o.road != b.road || (o.laneNo < 0) != (b.laneNo < 0)) continue;
                Connector& prev = conns_[static_cast<std::size_t>(lanes_[i].conn[k])];
                if (d < dist2d(prev.pts.front(), prev.pts.back())) { int keep = lanes_[i].conn[k]; c.from = static_cast<int>(i); conns_[static_cast<std::size_t>(keep)] = std::move(c); lanes_[i].succ[k] = static_cast<int>(j); replaced = true; }
                else skip = true;
                break;
            }
            if (replaced || skip) continue;
            lanes_[i].succ.push_back(static_cast<int>(j));
            lanes_[i].conn.push_back(static_cast<int>(conns_.size()));
            conns_.push_back(std::move(c));
        }
      }
    }
    // conflicts between connectors of the same junction node: crossing paths or a shared target
    for (std::size_t a = 0; a < conns_.size(); ++a)
        for (std::size_t b = a + 1; b < conns_.size(); ++b) {
            Connector& A = conns_[a]; Connector& B = conns_[b];
            if (A.node != B.node || A.from == B.from) continue;
            bool conflict = A.to == B.to;
            for (std::size_t i = 1; i < A.pts.size() && !conflict; ++i)
                for (std::size_t j = 1; j < B.pts.size() && !conflict; ++j)
                    if (segmentsCross(A.pts[i - 1], A.pts[i], B.pts[j - 1], B.pts[j])) conflict = true;
            if (conflict) { A.conflicts.push_back(static_cast<int>(b)); B.conflicts.push_back(static_cast<int>(a)); }
        }
    // Give-way lines. Imported lanes run to the junction centre, so a vehicle that waits at the lane
    // end would block the junction. Walk back from the end until a waiting vehicle's front corners
    // stay clear of every conflicting path and of the conflicting approach and exit lanes.
    for (std::size_t i = 0; i < N; ++i) {
        GLane& l = lanes_[i];
        std::vector<const std::vector<Vec3>*> others;
        std::vector<int> mine;
        for (int ci : l.conn) mine.push_back(ci);
        bool any = false;
        for (int ci : l.conn) for (int bi : conns_[static_cast<std::size_t>(ci)].conflicts) {
            any = true;
            const Connector& b = conns_[static_cast<std::size_t>(bi)];
            others.push_back(&b.pts);
            others.push_back(&lanes_[static_cast<std::size_t>(b.from)].pts);
            if (std::find(l.succ.begin(), l.succ.end(), b.to) == l.succ.end()) others.push_back(&lanes_[static_cast<std::size_t>(b.to)].pts);
        }
        if (!any) continue;
        double clear = l.width * 0.5 + 1.0;
        double back = 0;
        for (; back < std::min(25.0, l.length() - 0.5); back += 0.5) {
            Vec3 p; double h; samplePolyline(l.pts, l.acc, l.length() - back, p, h);
            Vec3 side{-std::sin(h) * 0.9, std::cos(h) * 0.9, 0};
            bool ok = true;
            for (const Vec3& q : {p, p + side, p - side}) {
                for (auto* poly : others) {
                    // only the part of the other path near this junction matters
                    for (std::size_t k = 1; k < poly->size() && ok; ++k) {
                        const Vec3& a = (*poly)[k - 1]; const Vec3& b = (*poly)[k];
                        if (dist2d(a, nodes_[static_cast<std::size_t>(l.endNode)]) > 40 && dist2d(b, nodes_[static_cast<std::size_t>(l.endNode)]) > 40) continue;
                        if (pointSegDist(q, a, b) < clear - 0.6) ok = false;
                    }
                    if (!ok) break;
                }
                if (!ok) break;
            }
            if (ok) break;
        }
        l.stopBack = back;
    }
}

void TrafficSystem::buildWalkways() {
    walks_.clear();
    // outermost lane of each road side gets a walkway beyond its right edge
    std::map<std::pair<std::string, int>, int> outer;   // (road, side) -> lane index
    for (std::size_t i = 0; i < lanes_.size(); ++i) {
        const GLane& l = lanes_[i];
        if (l.length() < 15.0) continue;
        auto key = std::make_pair(l.road, l.laneNo < 0 ? -1 : 1);
        auto it = outer.find(key);
        if (it == outer.end() || std::abs(lanes_[static_cast<std::size_t>(it->second)].laneNo) < std::abs(l.laneNo)) outer[key] = static_cast<int>(i);
    }
    std::map<std::pair<std::string, int>, int> walkOf;
    auto onCarriageway = [&](const Vec3& q) {
        for (auto& l : lanes_)
            for (std::size_t k = 1; k < l.pts.size(); ++k) {
                const Vec3& a = l.pts[k - 1]; const Vec3& b = l.pts[k];
                if (std::fabs(q.x - a.x) > 40 && std::fabs(q.x - b.x) > 40) continue;
                if (std::fabs(q.y - a.y) > 40 && std::fabs(q.y - b.y) > 40) continue;
                if (pointSegDist(q, a, b) < l.width * 0.5 + 0.7) return true;
            }
        return false;
    };
    for (auto& [key, li] : outer) {
        const GLane& l = lanes_[static_cast<std::size_t>(li)];
        double off = l.width * 0.5 + 1.4;
        std::vector<Vec3> all;
        for (std::size_t k = 0; k < l.pts.size(); ++k) {
            Vec3 a = l.pts[k > 0 ? k - 1 : 0], b = l.pts[k + 1 < l.pts.size() ? k + 1 : k];
            double h = headingOf(a, b);
            Vec3 right{std::sin(h), -std::cos(h), 0};
            all.push_back(l.pts[k] + right * off);
        }
        // densify, then keep only the stretches that stay off every carriageway (walkways would
        // otherwise run across the side roads at junctions)
        std::vector<Vec3> dense;
        for (std::size_t k = 0; k < all.size(); ++k) {
            if (k > 0) {
                double d = dist2d(all[k - 1], all[k]);
                int n = static_cast<int>(d / 2.0);
                for (int m = 1; m < n; ++m) dense.push_back(all[k - 1] + (all[k] - all[k - 1]) * (static_cast<double>(m) / n));
            }
            dense.push_back(all[k]);
        }
        std::vector<Vec3> run;
        Walkway best; best.lane = li;
        auto flush = [&]() {
            if (run.size() >= 2) {
                std::vector<double> acc; buildAcc(run, acc);
                if (acc.back() >= 15.0 && acc.back() > best.length()) { best.pts = run; best.acc = acc; }
            }
            run.clear();
        };
        for (auto& q : dense) { if (onCarriageway(q)) flush(); else run.push_back(q); }
        flush();
        if (best.pts.empty()) continue;
        walkOf[key] = static_cast<int>(walks_.size());
        walks_.push_back(std::move(best));
    }
    for (auto& [key, wi] : walkOf) {
        auto it = walkOf.find({key.first, -key.second});
        if (it != walkOf.end()) walks_[static_cast<std::size_t>(wi)].opposite = it->second;
    }
}

// ---------------------------------------------------------------- lifecycle

void TrafficSystem::clear() {
    enabled_ = false; lanes_.clear(); conns_.clear(); walks_.clear(); nodes_.clear();
    cars_.clear(); peds_.clear(); notices_.clear(); dynMap_.clear(); time_ = 0;
}

bool TrafficSystem::init(const TrafficConfig& cfg, const World& world) {
    clear();
    cfg_ = cfg;
    if (!cfg.enabled) return false;
    buildGraph(world.terrain);
    if (lanes_.empty()) return false;
    bindControls(world.terrain);
    ctl_ = &world.terrain.controls(); now_ = world.time();
    buildWalkways();
    rng_.s = cfg.seed * 0x2545F4914F6CDD1DULL + 12345;
    enabled_ = true;
    auto tr = trainees(world);
    cars_.resize(static_cast<std::size_t>(cfg.vehicles));
    for (std::size_t i = 0; i < cars_.size(); ++i) {
        cars_[i].id = static_cast<int>(i) + 1;
        spawnVehicle(cars_[i], tr, cfg.initialMinDistance, true);
    }
    peds_.resize(static_cast<std::size_t>(walks_.empty() ? 0 : cfg.pedestrians));
    for (std::size_t i = 0; i < peds_.size(); ++i) {
        peds_[i].id = static_cast<int>(i) + 1;
        spawnPedestrian(peds_[i], tr, cfg.initialMinDistance);
    }
    return true;
}

void TrafficSystem::enableWithoutLanes(const World& world) {
    if (enabled_) return;
    clear();
    ctl_ = &world.terrain.controls(); now_ = world.time();
    rng_.s = cfg_.seed * 0x2545F4914F6CDD1DULL + 12345;
    enabled_ = true;
}

int TrafficSystem::addExternal(int kind, int id) {
    TrafficVehicle c;
    c.id = id; c.external = true; c.active = true; c.lane = -1;
    setKind(c, kind);
    cars_.push_back(c);
    return static_cast<int>(cars_.size()) - 1;
}

std::vector<TrafficSystem::Trainee> TrafficSystem::trainees(const World& w) const {
    std::vector<Trainee> out;
    for (std::size_t i = 0; i < w.vehicles.size(); ++i) {
        const Vehicle& v = *w.vehicles[i];
        Trainee t;
        t.index = static_cast<int>(i);
        t.pos = v.position();
        t.vel = v.telemetry().velocity;
        t.yaw = std::atan2(v.frame().c0.y, v.frame().c0.x);
        t.speed = std::max(0.0, v.telemetry().forwardSpeed);
        t.yawRate = clamp(v.telemetry().angVelBody.z, -0.8, 0.8);
        t.length = v.profile().length; t.width = v.profile().width;
        double lat = 0;
        t.lane = matchLane(t.pos, t.yaw, t.s, lat);
        t.onLane = t.lane >= 0;
        // where it will go at the end of its lane: indicators tell, otherwise straight on
        t.likelyConn = -1;
        if (t.onLane) {
            const GLane& l = lanes_[static_cast<std::size_t>(t.lane)];
            const DriverInputs& in = v.lastInputs();
            double best = 1e9;
            for (int ci : l.conn) {
                double turn = conns_[static_cast<std::size_t>(ci)].turn;
                double score = in.indicatorLeft && !in.hazard ? -turn : in.indicatorRight && !in.hazard ? turn : std::fabs(turn);
                if (score < best) { best = score; t.likelyConn = ci; }
            }
        }
        out.push_back(t);
        if (const Vehicle* trl = v.trailer()) {
            // a trainee's semi-trailer is an obstacle for traffic too (same trainee index)
            Trainee u = t;
            u.pos = trl->position();
            u.vel = trl->telemetry().velocity;
            u.yaw = std::atan2(trl->frame().c0.y, trl->frame().c0.x);
            u.speed = std::max(0.0, trl->telemetry().forwardSpeed);
            u.length = trl->profile().length; u.width = trl->profile().width;
            double la = 0;
            u.lane = matchLane(u.pos, u.yaw, u.s, la);
            u.onLane = u.lane >= 0;
            if (u.lane != t.lane) u.likelyConn = -1;
            out.push_back(u);
        }
    }
    return out;
}

int TrafficSystem::matchLane(const Vec3& p, double yaw, double& sOut, double& latOut) const {
    int best = -1; double bestD = 1e9;
    for (std::size_t li = 0; li < lanes_.size(); ++li) {
        const GLane& l = lanes_[li];
        for (std::size_t k = 1; k < l.pts.size(); ++k) {
            const Vec3& a = l.pts[k - 1]; const Vec3& b = l.pts[k];
            double dx = b.x - a.x, dy = b.y - a.y, L = std::hypot(dx, dy);
            if (L < 1e-6) continue;
            double u = ((p.x - a.x) * dx + (p.y - a.y) * dy) / L;
            if (u < -0.5 || u > L + 0.5) continue;
            double lat = (-(p.x - a.x) * dy + (p.y - a.y) * dx) / L;
            if (std::fabs(lat) > l.width * 0.75 || std::fabs(lat) >= bestD) continue;
            if (std::fabs(wrapAngle(std::atan2(dy, dx) - yaw)) > deg2rad(50)) continue;
            bestD = std::fabs(lat); best = static_cast<int>(li); sOut = l.acc[k - 1] + clamp(u, 0.0, L); latOut = lat;
        }
    }
    return best;
}

static void vehicleKind(int kind, TrafficVehicle& c) {
    switch (kind) {
        case 1: c.length = 4.9; c.width = 1.9; c.height = 2.1; c.mass = 2300; break;     // minibus (danfo)
        case 2: c.length = 2.7; c.width = 1.35; c.height = 1.75; c.mass = 450; break;    // tricycle (keke)
        case 3: c.length = 8.5; c.width = 2.4; c.height = 3.0; c.mass = 9000; break;     // truck
        case 4: c.length = 15.3; c.width = 2.5; c.height = 4.0; c.mass = 30000; break;   // articulated truck (whole combination)
        default: c.length = 4.5; c.width = 1.8; c.height = 1.45; c.mass = 1300; break;   // car
    }
}

void TrafficSystem::setKind(TrafficVehicle& c, int kind) { c.kind = kind; vehicleKind(kind, c); }

static double kindMaxKph(int kind) { return kind == 2 ? 45 : kind == 4 ? 70 : kind == 3 ? 80 : kind == 1 ? 100 : 200; }

TrafficSystem::ArticBodies TrafficSystem::articBodies(const TrafficVehicle& c) {
    // The combination's centre follows the lane; the tractor sits at the front and the trailer
    // hangs off the fifth wheel (1.3 m behind the tractor centre) with its kingpin 4.9 m ahead of
    // its own centre, heading `trailerYaw`.
    ArticBodies b;
    Vec3 dir{std::cos(c.yaw), std::sin(c.yaw), 0};
    b.tractorYaw = c.yaw; b.trailerYaw = c.trailerYaw;
    b.tractor = c.pos + dir * (c.length / 2 - b.tractorLength / 2);
    Vec3 king = b.tractor - dir * 1.3;
    b.trailer = king - Vec3{std::cos(c.trailerYaw), std::sin(c.trailerYaw), 0} * 4.9;
    return b;
}

bool TrafficSystem::spawnVehicle(TrafficVehicle& c, const std::vector<Trainee>& tr, double minDist, bool initial) {
    c.active = false;
    // candidate lanes: those with a point inside the active radius of some trainee
    std::vector<int> cand; std::vector<double> w; double total = 0;
    for (std::size_t li = 0; li < lanes_.size(); ++li) {
        const GLane& l = lanes_[li];
        if (l.length() < 25 || l.succ.empty()) continue;
        bool near = tr.empty();
        for (auto& t : tr) for (std::size_t k = 0; k < l.pts.size() && !near; ++k) if (dist2d(l.pts[k], t.pos) < cfg_.activeRadius) near = true;
        if (!near) continue;
        cand.push_back(static_cast<int>(li)); w.push_back(l.length()); total += l.length();
    }
    if (cand.empty()) return false;
    for (int attempt = 0; attempt < 40; ++attempt) {
        double r = rng_.uniform() * total; std::size_t k = 0;
        while (k + 1 < cand.size() && r > w[k]) { r -= w[k]; ++k; }
        int li = cand[k];
        const GLane& l = lanes_[static_cast<std::size_t>(li)];
        double s = rng_.range(8.0, l.length() - 12.0);
        Vec3 p; double h; samplePolyline(l.pts, l.acc, s, p, h);
        bool ok = true;
        for (auto& t : tr) {
            double d = dist2d(p, t.pos);
            if (d < minDist) { ok = false; break; }
            if (!initial && d > cfg_.activeRadius) { ok = false; break; }
        }
        if (ok && !initial) {
            // keep respawns out of sight-lines straight ahead of trainees on the same lane
            for (auto& t : tr) if (t.lane == li && s > t.s && s - t.s < 250) ok = false;
        }
        for (auto& n : nodes_) if (ok && dist2d(n, p) < 18) ok = false;
        for (auto& o : cars_) if (ok && o.active && &o != &c && dist2d(o.pos, p) < 22) ok = false;
        if (!ok) continue;
        double u = rng_.uniform() * (cfg_.mixCar + cfg_.mixBus + cfg_.mixTricycle + cfg_.mixTruck + cfg_.mixArtic);
        int kind = u < cfg_.mixCar ? 0 : u < cfg_.mixCar + cfg_.mixBus ? 1 : u < cfg_.mixCar + cfg_.mixBus + cfg_.mixTricycle ? 2
                 : u < cfg_.mixCar + cfg_.mixBus + cfg_.mixTricycle + cfg_.mixTruck ? 3 : 4;
        vehicleKind(kind, c);
        c.kind = kind;
        c.lane = li; c.s = s; c.inConnector = false;
        c.speedFactor = rng_.range(cfg_.speedFactorMin, cfg_.speedFactorMax);
        c.speed = std::min(l.limit * c.speedFactor, kindMaxKph(kind)) / 3.6 * 0.7;
        c.accel = 0; c.crashed = false; c.wait = 0; c.yielding = false; c.stopDone = -1; c.goThrough = -1; c.leaderTrainee = -1; c.leaderSince = 0; c.hardBrakeTimer = 0;
        c.colour = rng_.below(8);
        c.next = chooseNext(li);
        c.next2 = c.next >= 0 ? chooseNext(c.next) : -1;
        c.active = true;
        placeVehicle(c);
        c.trailerYaw = c.yaw;
        return true;
    }
    return false;
}

int TrafficSystem::chooseNext(int lane) {
    const GLane& l = lanes_[static_cast<std::size_t>(lane)];
    if (l.succ.empty()) return -1;
    // prefer going straight on, but turn often enough to spread traffic over the network
    std::vector<double> w;
    double total = 0;
    bool anyOpen = false;
    for (int sc : l.succ) anyOpen |= !lanes_[static_cast<std::size_t>(sc)].noEntry;
    for (std::size_t k = 0; k < l.succ.size(); ++k) {
        double turn = std::fabs(conns_[static_cast<std::size_t>(l.conn[k])].turn);
        double wk = turn < 0.35 ? 3.0 : 1.0;
        if (anyOpen && lanes_[static_cast<std::size_t>(l.succ[k])].noEntry) wk = 0;   // NO ENTRY
        w.push_back(wk); total += wk;
    }
    double r = rng_.uniform() * total;
    for (std::size_t k = 0; k < w.size(); ++k) { if (w[k] > 0 && r < w[k]) return l.succ[k]; r -= w[k]; }
    for (std::size_t k = w.size(); k-- > 0;) if (w[k] > 0) return l.succ[k];
    return l.succ.back();
}

int TrafficSystem::connectorIndex(int from, int to) const {
    if (from < 0 || to < 0) return -1;
    const GLane& l = lanes_[static_cast<std::size_t>(from)];
    for (std::size_t k = 0; k < l.succ.size(); ++k) if (l.succ[k] == to) return l.conn[k];
    return -1;
}

void TrafficSystem::placeVehicle(TrafficVehicle& c) const {
    if (c.inConnector) {
        int ci = connectorIndex(c.lane, c.next);
        if (ci >= 0) { const Connector& k = conns_[static_cast<std::size_t>(ci)]; samplePolyline(k.pts, k.acc, c.s, c.pos, c.yaw); return; }
    }
    const GLane& l = lanes_[static_cast<std::size_t>(c.lane)];
    samplePolyline(l.pts, l.acc, c.s, c.pos, c.yaw);
}

// Points ahead along a vehicle's path (current lane, connector, next lane), every `step` metres.
void TrafficSystem::pathAhead(const TrafficVehicle& c, double range, double step, std::vector<Vec3>& out) const {
    out.clear();
    struct Piece { const std::vector<Vec3>* pts; const std::vector<double>* acc; double s0; };
    std::vector<Piece> pieces;
    int ci = connectorIndex(c.lane, c.next);
    const GLane& L = lanes_[static_cast<std::size_t>(c.lane)];
    if (!c.inConnector) {
        pieces.push_back({&L.pts, &L.acc, c.s});
        if (ci >= 0) pieces.push_back({&conns_[static_cast<std::size_t>(ci)].pts, &conns_[static_cast<std::size_t>(ci)].acc, 0});
    } else if (ci >= 0) pieces.push_back({&conns_[static_cast<std::size_t>(ci)].pts, &conns_[static_cast<std::size_t>(ci)].acc, c.s});
    if (c.next >= 0) { const GLane& N = lanes_[static_cast<std::size_t>(c.next)]; pieces.push_back({&N.pts, &N.acc, 0}); }
    double along = 0;
    for (auto& pc : pieces) {
        double len = pc.acc->back();
        double s = pc.s0;
        for (; s <= len && along <= range; s += step, along += step) {
            Vec3 p; double h; samplePolyline(*pc.pts, *pc.acc, s, p, h);
            out.push_back(p);
        }
        if (along > range) break;
    }
}

// ---------------------------------------------------------------- vehicles

double TrafficSystem::gapAhead(const TrafficVehicle& c, const std::vector<Trainee>& tr, double range, double& leaderSpeed, int& leaderTrainee) const {
    leaderSpeed = 0; leaderTrainee = -1;
    std::vector<Vec3> P;
    const double step = 2.0;
    pathAhead(c, range, step, P);
    if (P.size() < 2) return 1e9;
    double best = 1e9;
    double hc = c.yaw;
    auto test = [&](const Vec3& centre, double yaw, double len, double width, double speed, int trainee) {
        if (dist2d(centre, c.pos) > range + len) return;
        double cs = std::cos(yaw), sn = std::sin(yaw);
        int nAx = std::max(1, static_cast<int>(len / 2.5));
        double thr = (c.width + width) * 0.5 * 0.92 + 0.15;
        for (int a = 0; a <= nAx; ++a) {
            double off = nAx == 0 ? 0 : -len * 0.5 + len * a / nAx;
            Vec3 q{centre.x + cs * off, centre.y + sn * off, 0};
            for (std::size_t k = 1; k < P.size(); ++k) {
                double d = pointSegDist(q, P[k - 1], P[k]);
                if (d > thr) continue;
                double along = (k - 1) * step;
                double gap = along - c.length * 0.5;
                // a body already alongside or behind our front bumper is not a leader
                if (gap < -0.5 && trainee < 0) break;
                gap = std::max(gap, 0.0);
                if (gap < best) {
                    best = gap;
                    leaderSpeed = std::max(0.0, speed * std::cos(wrapAngle(yaw - hc)));
                    leaderTrainee = trainee;
                }
                break;
            }
        }
    };
    int myConn = c.inConnector ? connectorIndex(c.lane, c.next) : -1;
    for (auto& o : cars_) {
        if (!o.active || &o == &c) continue;
        if (myConn >= 0 && o.inConnector && o.lane != c.lane) {
            // both inside a junction on crossing paths: the one with priority carries on
            int oc = connectorIndex(o.lane, o.next);
            if (oc >= 0 && conns_[static_cast<std::size_t>(oc)].node == conns_[static_cast<std::size_t>(myConn)].node && hasPriority(myConn, oc)) continue;
        }
        if (!c.inConnector && !o.inConnector && o.lane != c.lane && o.next == c.next && c.next >= 0) {
            // two approaches merging into the same lane: the one nearer the merge goes first
            double dc = lanes_[static_cast<std::size_t>(c.lane)].length() - c.s, dO = lanes_[static_cast<std::size_t>(o.lane)].length() - o.s;
            if (dO > dc || (dO == dc && o.id > c.id)) continue;
        }
        test(o.pos, o.yaw, o.length, o.width, o.speed, -1);
    }
    for (auto& t : tr) test(t.pos, t.yaw, t.length, t.width, t.speed, t.index);
    for (auto& p : peds_) {
        if (!p.active || (p.state != Pedestrian::State::Cross && p.state != Pedestrian::State::Down)) continue;
        test(p.pos, p.yaw, 0.5, 0.9, 0.0, -1);
    }
    return best;
}

double TrafficSystem::timeToLaneEnd(int lane, double s, double speed) const {
    double d = lanes_[static_cast<std::size_t>(lane)].length() - s;
    return speed > 0.3 ? d / speed : 1e9;
}

// Priority of connector b over connector a at the same junction (keep right rules).
bool TrafficSystem::hasPriority(int b, int a) const {
    const Connector& A = conns_[static_cast<std::size_t>(a)];
    const Connector& B = conns_[static_cast<std::size_t>(b)];
    bool ma = lanes_[static_cast<std::size_t>(A.from)].minor, mb = lanes_[static_cast<std::size_t>(B.from)].minor;
    if (ma != mb) return ma;            // STOP / GIVE WAY sign: the signed approach gives way
    double la = lanes_[static_cast<std::size_t>(A.from)].limit, lb = lanes_[static_cast<std::size_t>(B.from)].limit;
    if (lb > la + 1) return true;       // major road
    if (la > lb + 1) return false;
    bool sa = std::fabs(A.turn) < 0.5, sb = std::fabs(B.turn) < 0.5;
    if (sb && !sa) return true;         // straight on before turning
    if (sa && !sb) return false;
    // equal: give way to traffic from the right
    const GLane& LA = lanes_[static_cast<std::size_t>(A.from)];
    double h = headingOf(LA.pts[LA.pts.size() - 2], LA.pts.back());
    const GLane& LB = lanes_[static_cast<std::size_t>(B.from)];
    // opposite approaches (both turning): neither is "from the right", so break the tie
    if (std::fabs(wrapAngle(headingOf(LB.pts[LB.pts.size() - 2], LB.pts.back()) - h)) > deg2rad(150)) return b < a;
    Vec3 r = LB.pts.back() - LA.pts.back();
    double cross = std::cos(h) * r.y - std::sin(h) * r.x;
    if (std::fabs(cross) > 0.5) return cross < 0;
    return b < a;
}

bool TrafficSystem::mustYield(const TrafficVehicle& c, int ci, const std::vector<Trainee>& tr, int& blockingTrainee, bool* traineePrio) const {
    blockingTrainee = -1;
    if (traineePrio) *traineePrio = false;
    if (ci < 0) return false;
    const Connector& me = conns_[static_cast<std::size_t>(ci)];
    if (me.conflicts.empty()) return false;
    // our distance to the line and the time we need to get through the junction
    const GLane& myLane = lanes_[static_cast<std::size_t>(me.from)];
    double toLine = 0;
    if (!c.inConnector && c.lane == me.from) toLine = std::max(0.0, myLane.length() - c.s);
    else if (c.inConnector && c.next == me.from) {
        int ci0 = connectorIndex(c.lane, c.next);
        toLine = (ci0 >= 0 ? conns_[static_cast<std::size_t>(ci0)].length() - c.s : 0) + myLane.length();
    }
    double vAI = std::max(c.speed, 3.0);
    double tClear = (toLine + me.length() + c.length + 4.0) / vAI;
    // distance along another vehicle's path to the end of lane `from` (its lane or the next one)
    auto distTo = [&](const TrafficVehicle& o, int from, int to) {
        if (o.lane < 0) return 1e9;
        const GLane& ol = lanes_[static_cast<std::size_t>(o.lane)];
        if (!o.inConnector && o.lane == from && o.next == to) return ol.length() - o.s;
        if (o.next == from && o.next2 == to) {
            int oc = connectorIndex(o.lane, o.next);
            double cl = oc >= 0 ? conns_[static_cast<std::size_t>(oc)].length() : 0;
            return (o.inConnector ? cl - o.s : ol.length() - o.s + cl) + lanes_[static_cast<std::size_t>(from)].length();
        }
        return 1e9;
    };
    // at a signalised junction, traffic held by its own red light is no conflict for us on green
    bool myGreen = myLane.endSignal >= 0 && !redAhead(me.from);
    for (int bi : me.conflicts) {
        const Connector& b = conns_[static_cast<std::size_t>(bi)];
        bool prio = hasPriority(bi, ci);
        bool bHeld = myGreen && redAhead(b.from);
        for (auto& o : cars_) {
            if (!o.active || &o == &c || o.crashed) continue;
            if (o.inConnector && o.lane == b.from && o.next == b.to) {
                if (o.s < b.length() + o.length * 0.5) return true;   // junction occupied
                continue;
            }
            if (bHeld && !o.inConnector && o.goThrough < 0) continue;
            double dist = distTo(o, b.from, b.to);
            if (dist > 1e8) continue;
            double tta = dist / std::max(o.speed, 0.1);
            if (prio && o.speed > 1.0 && tta < tClear + 1.5) return true;
            if (prio && dist < 12 && o.speed <= 1.0 && c.wait < o.wait + 4.0 && c.wait < 8.0) return true;
        }
        // trainee vehicles approaching on the conflicting lane (their indicators tell which way they go)
        for (auto& t : tr) {
            if (!t.onLane || t.lane != b.from || t.likelyConn != bi || t.speed <= 1.0) continue;
            // a trainee facing red who can still stop comfortably is expected to stop
            if (bHeld && t.speed * t.speed / (2 * std::max(0.5, lanes_[static_cast<std::size_t>(t.lane)].length() - lanes_[static_cast<std::size_t>(t.lane)].stopBack - t.s - t.length * 0.5)) < 3.5) continue;
            double tta = timeToLaneEnd(t.lane, t.s, t.speed);
            bool yield = prio ? tta < tClear + 1.5
                              : tta < 2.0 && c.speed * c.speed / (2 * std::max(toLine - c.length * 0.5, 0.5)) < cfg_.comfortDecel * 1.4;
            if (yield) {
                blockingTrainee = t.index; if (traineePrio) *traineePrio = prio; return true;
            }
        }
    }
    // Trainees near the junction: predict each one straight ahead for 4 s and accept the gap only
    // if we would be through the conflict point well before it gets there.
    for (auto& t : tr) {
        if (dist2d(t.pos, nodes_[static_cast<std::size_t>(me.node)]) > 90) continue;
        {
            // a trainee following us in the same direction is not crossing our path
            double rx = t.pos.x - c.pos.x, ry = t.pos.y - c.pos.y;
            if (rx * std::cos(c.yaw) + ry * std::sin(c.yaw) < 0 && std::fabs(wrapAngle(t.yaw - c.yaw)) < deg2rad(45)) continue;
            // nor is one ahead going our way: that is a vehicle to follow (car-following handles it)
            if (std::fabs(wrapAngle(t.yaw - c.yaw)) < deg2rad(30)) continue;
        }
        // A trainee heading into this junction from close by (its line passes the junction centre)
        // may turn either way, and turning drivers slow down so a straight prediction misses them:
        // wait for it unless we are already committed.
        if (!c.inConnector && t.speed > 1.5) {
            const Vec3& nd = nodes_[static_cast<std::size_t>(me.node)];
            double dx = nd.x - t.pos.x, dy = nd.y - t.pos.y, dn = std::sqrt(dx * dx + dy * dy);
            double fwd = dx * std::cos(t.yaw) + dy * std::sin(t.yaw);
            double lat = std::fabs(-dx * std::sin(t.yaw) + dy * std::cos(t.yaw));
            double needDecel = c.speed * c.speed / (2 * std::max(toLine - c.length * 0.5, 0.5));
            if (dn < 35 && dn > 10 && fwd > 0 && lat < 12 && fwd / t.speed < 5.0 && needDecel < cfg_.comfortDecel * 1.4) {
                if (traineePrio) *traineePrio = true;
                blockingTrainee = t.index; return true;
            }
        }
        double thr = t.width * 0.5 + c.width * 0.5 + 0.8;
        // predicted along an arc with its present yaw rate (a trainee already turning keeps turning)
        double px = t.pos.x, py = t.pos.y, ph = t.yaw;
        for (double tp = 0; tp <= 4.0; tp += 0.25) {
            if (tp > 0) {
                ph += t.yawRate * 0.25;
                px += std::cos(ph) * t.speed * 0.25; py += std::sin(ph) * t.speed * 0.25;
            }
            double cs = std::cos(ph), sn = std::sin(ph);
            bool hit = false; double along = 0;
            for (double off : {-0.5, 0.0, 0.5}) {
                Vec3 q{px + cs * off * t.length, py + sn * off * t.length, 0};
                for (std::size_t k = 1; k < me.pts.size() && !hit; ++k)
                    if (pointSegDist(q, me.pts[k - 1], me.pts[k]) < thr) { hit = true; along = me.acc[k - 1]; }
                if (hit) break;
            }
            if (!hit) { if (t.speed < 0.3) break; continue; }
            double tAI = (toLine + along + c.length) / vAI;   // when our rear clears that point
            // Who must give way? If we have priority and cannot stop comfortably any more, carry on:
            // the trainee has to wait (car-following still brakes if they pull out in front of us).
            bool trineeInJunction = dist2d(t.pos, nodes_[static_cast<std::size_t>(me.node)]) < 12.0;
            bool aiPrio = trineeInJunction ? false
                        : (t.likelyConn >= 0 && conns_[static_cast<std::size_t>(t.likelyConn)].node == me.node) ? !hasPriority(t.likelyConn, ci) : true;
            double needDecel = c.speed * c.speed / (2 * std::max(toLine - c.length * 0.5, 0.5));
            if (aiPrio && needDecel > cfg_.comfortDecel * 1.4) break;
            if (tp < tAI + 1.5) {
                if (traineePrio) *traineePrio = !aiPrio;
                blockingTrainee = t.index; return true;
            }
            break;
        }
    }
    return false;
}

// Controls from the map, attached to the lane graph (lanes are matched by id).
void TrafficSystem::bindControls(const Terrain& t) {
    const TrafficControls& tc = t.controls();
    if (tc.empty()) return;
    std::map<std::string, int> byId;
    for (std::size_t i = 0; i < lanes_.size(); ++i) byId[lanes_[i].id] = static_cast<int>(i);
    for (std::size_t ci = 0; ci < tc.controls().size(); ++ci) {
        const TrafficControl& c = tc.controls()[ci];
        for (auto& ln : c.lines) {
            auto it = byId.find(ln.laneId);
            if (it == byId.end()) continue;
            GLane& l = lanes_[static_cast<std::size_t>(it->second)];
            Vec3 m = (ln.a + ln.b) * 0.5;
            double best = 1e300, s = 0;
            for (std::size_t k = 1; k < l.pts.size(); ++k) {
                Vec3 a = l.pts[k - 1], b = l.pts[k];
                double dx = b.x - a.x, dy = b.y - a.y, L2 = dx * dx + dy * dy;
                if (L2 < 1e-9) continue;
                double u = clamp(((m.x - a.x) * dx + (m.y - a.y) * dy) / L2, 0.0, 1.0);
                double d = std::hypot(a.x + u * dx - m.x, a.y + u * dy - m.y);
                if (d < best) { best = d; s = l.acc[k - 1] + u * std::sqrt(L2); }
            }
            double toEnd = l.length() - s;
            bool atJunction = l.endNode >= 0 && !l.succ.empty() && toEnd < 30.0;
            // a line at a junction never sits beyond the give-way line (clear of crossing traffic)
            if (atJunction && (c.kind == ControlKind::Signal || c.kind == ControlKind::Stop || c.kind == ControlKind::GiveWay))
                s = std::min(s, l.length() - l.stopBack);
            if (c.kind == ControlKind::Signal && atJunction) l.endSignal = static_cast<int>(ci);
            if ((c.kind == ControlKind::Stop || c.kind == ControlKind::GiveWay) && atJunction) l.minor = true;
            if (c.kind == ControlKind::NoEntry && s < 15.0) l.noEntry = true;
            if (c.kind == ControlKind::SpeedLimit && c.value > 0) l.limit = clamp(c.value, 5.0, 200.0);
            if (c.kind == ControlKind::Signal || c.kind == ControlKind::Stop) l.ctl.push_back({static_cast<int>(ci), s, static_cast<int>(c.kind)});
        }
    }
    for (auto& l : lanes_) std::sort(l.ctl.begin(), l.ctl.end(), [](const GLane::Ctl& a, const GLane::Ctl& b) { return a.s < b.s; });
}

bool TrafficSystem::redAhead(int lane) const {
    if (!ctl_ || lane < 0) return false;
    int sig = lanes_[static_cast<std::size_t>(lane)].endSignal;
    if (sig < 0) return false;
    Aspect a = ctl_->aspect(sig, now_);
    return a == Aspect::Red || a == Aspect::Amber;
}

// Distance (front bumper, with the IDM standstill gap folded in) to the next stop line the AI
// vehicle must stop at: a red light, an amber it can stop for, or a STOP line not yet stopped at.
double TrafficSystem::controlGap(TrafficVehicle& c) const {
    if (!ctl_ || ctl_->empty() || c.crashed) return 1e9;
    double best = 1e9;
    double look = c.speed * c.speed / (2 * cfg_.comfortDecel) + 30.0;
    auto consider = [&](int lane, double base) {
        if (lane < 0) return false;
        for (auto& lc : lanes_[static_cast<std::size_t>(lane)].ctl) {
            double d = base + lc.s;                      // centre to line
            double g = d - c.length * 0.5;               // front bumper to line
            if (g < -0.5) continue;
            if (g > look) return false;
            bool stop = false;
            if (lc.kind == static_cast<int>(ControlKind::Signal)) {
                Aspect a = ctl_->aspect(lc.control, now_);
                if (c.goThrough == lc.control && a != Aspect::Green) continue;
                if (a == Aspect::Red) stop = g > -0.2;
                else if (a == Aspect::Amber) {
                    // stop if that is comfortable, or if the line cannot be reached before the red
                    double need = c.speed * c.speed / (2 * std::max(g, 0.1));
                    bool reach = c.speed > 0.5 && g / c.speed < ctl_->timeToChange(lc.control, now_);
                    stop = g > 0.5 && (need < 3.5 || (!reach && need < 6.0));
                    if (!stop) { c.goThrough = lc.control; continue; }
                } else if (a == Aspect::Green) {
                    c.goThrough = -1;
                    stop = c.speed < 0.5 && g < 4.0 && ctl_->timeToChange(lc.control, now_) < 2.5;
                }
            } else if (lc.kind == static_cast<int>(ControlKind::Stop)) {
                if (c.stopDone == lc.control) continue;
                if (c.speed < 0.3 && g < cfg_.minGap + 2.5) { c.stopDone = lc.control; continue; }
                stop = true;
            }
            if (stop) { best = std::min(best, std::max(0.0, g) + cfg_.minGap - 1.0); return true; }
        }
        return false;
    };
    if (!c.inConnector) {
        const GLane& L = lanes_[static_cast<std::size_t>(c.lane)];
        if (!consider(c.lane, -c.s) && c.next >= 0) {
            int ci = connectorIndex(c.lane, c.next);
            consider(c.next, L.length() - c.s + (ci >= 0 ? conns_[static_cast<std::size_t>(ci)].length() : 0));
        }
    } else if (c.next >= 0) {
        int ci = connectorIndex(c.lane, c.next);
        consider(c.next, (ci >= 0 ? conns_[static_cast<std::size_t>(ci)].length() : 0) - c.s);
    }
    return best;
}

void TrafficSystem::stepVehicle(TrafficVehicle& c, const std::vector<Trainee>& tr, double dt) {
    if (c.crashed) {
        c.speed = std::max(0.0, c.speed - 7.0 * dt);
        c.accel = c.speed > 0 ? -7.0 : 0;
    } else {
        const GLane& L = lanes_[static_cast<std::size_t>(c.lane)];
        double limit = L.limit;
        if (c.inConnector && c.next >= 0) limit = std::min(limit, lanes_[static_cast<std::size_t>(c.next)].limit);
        double v0 = std::min(limit * c.speedFactor, kindMaxKph(c.kind)) / 3.6;
        v0 *= cond_.speedScale;
        if (cond_.maxSpeed < 1e8) v0 = std::min(v0, cond_.maxSpeed * c.speedFactor);   // speed for the conditions
        const double cornerLat = cfg_.cornerLatAccel * cond_.cornerScale;
        const double comfort = cfg_.comfortDecel * cond_.decelScale;
        // bends ahead: limit speed so lateral acceleration stays comfortable
        {
            std::vector<Vec3> P; pathAhead(c, 70, 5.0, P);
            for (std::size_t k = 2; k < P.size(); ++k) {
                double h0 = headingOf(P[k - 2], P[k - 1]), h1 = headingOf(P[k - 1], P[k]);
                double seg = dist2d(P[k - 1], P[k]);
                if (seg < 0.5) continue;
                double kap = std::fabs(wrapAngle(h1 - h0)) / seg;
                if (kap < 1e-3) continue;
                double vc = std::max(2.5, std::sqrt(cornerLat / kap));
                double ahead = std::max(0.0, (k - 2) * 5.0 - 2.0);
                v0 = std::min(v0, std::sqrt(vc * vc + 2 * comfort * ahead));
            }
        }
        double range = clamp(c.speed * 4.0 + 35.0, 40.0, 160.0);
        double leaderSpeed = 0; int leaderT = -1;
        double gap = gapAhead(c, tr, range, leaderSpeed, leaderT);
        // give way at junctions: a virtual stopped obstacle at the next give-way line (the end of
        // this lane, or of the next one while crossing a junction, so short lanes are seen in time)
        c.yielding = false;
        bool heldByControl = false;
        int yieldT = -1;
        bool yieldTraineePrio = false;
        {
            int lineLane = -1, lineConn = -1; double toLine = 1e9;
            if (!c.inConnector && c.next >= 0) {
                lineLane = c.lane; lineConn = connectorIndex(c.lane, c.next);
                toLine = L.length() - L.stopBack - c.s;
            } else if (c.inConnector && c.next >= 0 && c.next2 >= 0) {
                int ci = connectorIndex(c.lane, c.next);
                const GLane& Nl = lanes_[static_cast<std::size_t>(c.next)];
                double connLeft = ci >= 0 ? conns_[static_cast<std::size_t>(ci)].length() - c.s : 0;
                toLine = connLeft + Nl.length() - Nl.stopBack;
                // never stop inside the junction being crossed: only if the line leaves room after it
                if (toLine - c.length * 0.5 > connLeft + 1.0) { lineLane = c.next; lineConn = connectorIndex(c.next, c.next2); }
                else toLine = 1e9;
            }
            if (!c.inConnector && toLine < 1e8 && c.next >= 0 && c.next2 >= 0 && toLine + L.stopBack < 60) {
                // also look one junction further when this lane is short
                const GLane& Nl = lanes_[static_cast<std::size_t>(c.next)];
                int ci = connectorIndex(c.lane, c.next);
                double far = L.length() - c.s + (ci >= 0 ? conns_[static_cast<std::size_t>(ci)].length() : 0) + Nl.length() - Nl.stopBack;
                int y2 = -1;
                double look = c.speed * c.speed / (2 * comfort) + 12.0;
                if (far < look && mustYield(c, connectorIndex(c.next, c.next2), tr, y2, &yieldTraineePrio)) {
                    // stop at this lane's line if the junction after it is blocked and there is no room between
                    double g = std::max(0.0, std::min(toLine, far) - c.length * 0.5);
                    if (Nl.length() - Nl.stopBack < c.length + 4) { c.yielding = true; if (g < gap) { gap = g; leaderSpeed = 0; leaderT = y2; yieldT = y2; } }
                }
            }
            if (lineConn >= 0 && lineLane >= 0) {
                double look = c.speed * c.speed / (2 * comfort) + 12.0;
                // past the line (or nearly stopped across it): committed, clear the junction
                bool committed = !c.inConnector && toLine < c.length * 0.5 - 1.0 && c.speed > 1.0;
                int y = -1;
                if (toLine < look && !committed && mustYield(c, lineConn, tr, y, &yieldTraineePrio)) {
                    double g = std::max(0.0, toLine - c.length * 0.5);
                    c.yielding = true;
                    if (g < gap) { gap = g; leaderSpeed = 0; leaderT = y; yieldT = y; }
                }
            }
        }
        {
            // traffic signals and STOP signs: a virtual stopped obstacle at the stop line
            double g = controlGap(c);
            if (g < gap) { gap = g; leaderSpeed = 0; leaderT = -1; yieldT = -1; }
            heldByControl = g < 1e8;
        }
        // time stood still (waiting at a red light or a STOP line does not count: the impatience
        // rule at junctions must not make everyone who waited at a red light push in on green)
        if (heldByControl) c.wait = 0;
        else if (c.speed < 0.5) c.wait += dt; else if (c.speed > 1.5) c.wait = 0;
        // Intelligent Driver Model
        double a = cfg_.maxAccel * (1 - std::pow(c.speed / std::max(0.5, v0), 4));
        if (gap < 1e8) {
            double dv = c.speed - leaderSpeed;
            double sStar = cfg_.minGap + std::max(0.0, c.speed * cfg_.timeHeadway * cond_.headwayScale + c.speed * dv / (2 * std::sqrt(cfg_.maxAccel * comfort)));
            a -= cfg_.maxAccel * (sStar / std::max(gap, 0.1)) * (sStar / std::max(gap, 0.1));
        }
        if (gap < 1e8) {
            // The IDM brakes hard when a slow leader appears far ahead (large speed difference). If a
            // plain kinematic stop or slow-down is comfortable, brake only as much as that needs.
            double dv = c.speed - leaderSpeed;
            double bKin = dv > 0 ? (dv * dv) / (2 * std::max(gap - cfg_.minGap, 0.5)) : 0;
            if (bKin < comfort && gap > cfg_.minGap + 2) a = std::max(a, -(1.3 * bKin + 0.3));
        }
        a = clamp(a, -8.0, cfg_.maxAccel);
        if (leaderT >= 0) {
            if (leaderT == c.leaderTrainee) c.leaderSince += dt; else { c.leaderTrainee = leaderT; c.leaderSince = 0; }
        } else { c.leaderTrainee = -1; c.leaderSince = 0; }
        c.hardBrakeTimer = std::max(0.0, c.hardBrakeTimer - dt);
        // A trainee who pulls out, cuts in or blocks a junction so that traffic must brake hard has
        // failed to give way. Following a trainee who brakes for a hazard is not counted.
        // Only counted when the trainee is moving and close: the gap was under two seconds of travel.
        const Trainee* lt = nullptr;
        for (auto& t : tr) if (t.index == c.leaderTrainee) lt = &t;
        bool close = gap < std::max(15.0, c.speed * 2.0);
        // Giving way to a trainee who had priority is the AI's own late judgement: not a trainee fault.
        if (a < -3.5 && lt && lt->speed > 1.5 && close && c.hardBrakeTimer <= 0 && c.speed > 2.0 &&
            ((yieldT >= 0 && !yieldTraineePrio) || (yieldT < 0 && c.leaderSince < 3.0))) {
            notices_.push_back({time_, c.leaderTrainee, yieldT >= 0 ? "junction_conflict" : "forced_brake", c.id, -a});
            c.hardBrakeTimer = 6.0;
        }
        c.accel = a;
        c.speed = std::max(0.0, c.speed + a * dt);
    }
    // advance along lane / connector
    double ds = c.speed * dt;
    c.s += ds;
    for (int guard = 0; guard < 4; ++guard) {
        if (!c.inConnector) {
            double len = lanes_[static_cast<std::size_t>(c.lane)].length();
            if (c.s <= len) break;
            if (c.next < 0) { c.active = false; return; }   // dead end: respawn elsewhere
            int ci = connectorIndex(c.lane, c.next);
            c.s -= len;
            if (ci >= 0 && conns_[static_cast<std::size_t>(ci)].length() > 0.5) c.inConnector = true;
            else { c.lane = c.next; c.next = c.next2; c.next2 = c.next >= 0 ? chooseNext(c.next) : -1; c.stopDone = -1; c.goThrough = -1; }
        } else {
            int ci = connectorIndex(c.lane, c.next);
            double len = ci >= 0 ? conns_[static_cast<std::size_t>(ci)].length() : 0;
            if (c.s <= len) break;
            c.s -= len; c.inConnector = false; c.lane = c.next; c.next = c.next2; c.next2 = c.next >= 0 ? chooseNext(c.next) : -1;
            c.stopDone = -1; c.goThrough = -1;
        }
    }
    placeVehicle(c);
}

// ---------------------------------------------------------------- pedestrians

bool TrafficSystem::spawnPedestrian(Pedestrian& p, const std::vector<Trainee>& tr, double minDist) {
    p.active = false;
    if (walks_.empty()) return false;
    for (int attempt = 0; attempt < 30; ++attempt) {
        int wi = rng_.below(static_cast<int>(walks_.size()));
        const Walkway& w = walks_[static_cast<std::size_t>(wi)];
        double s = rng_.range(2.0, std::max(2.5, w.length() - 2.0));
        Vec3 pos; double h; samplePolyline(w.pts, w.acc, s, pos, h);
        bool ok = true, near = tr.empty();
        for (auto& t : tr) {
            double d = dist2d(pos, t.pos);
            if (d < minDist) ok = false;
            if (d < cfg_.activeRadius * 0.8) near = true;
        }
        if (!ok || !near) continue;
        p.walkway = wi; p.s = s; p.dir = rng_.uniform() < 0.5 ? 1 : -1;
        p.speed = rng_.range(1.05, 1.55);
        p.careless = rng_.uniform() < cfg_.carelessPedestrianShare;
        p.state = Pedestrian::State::Walk;
        p.timer = rng_.range(cfg_.crossingIntervalMin * 0.3, cfg_.crossingIntervalMax);
        p.colour = rng_.below(8);
        p.pos = pos; p.yaw = h + (p.dir < 0 ? kPi : 0);
        p.active = true;
        return true;
    }
    return false;
}

void TrafficSystem::stepPedestrian(Pedestrian& p, const std::vector<Trainee>& tr, double dt) {
    using S = Pedestrian::State;
    const Walkway& w = walks_[static_cast<std::size_t>(p.walkway)];
    switch (p.state) {
        case S::Down: return;
        case S::Walk: {
            {
                // something parked across the walkway ahead: turn back
                Vec3 ahead; double hh; samplePolyline(w.pts, w.acc, p.s + p.dir * 1.2, ahead, hh);
                bool blocked = false;
                for (auto& t : tr) {
                    double cs = std::cos(t.yaw), sn = std::sin(t.yaw);
                    double dx = ahead.x - t.pos.x, dy = ahead.y - t.pos.y;
                    if (std::fabs(dx * cs + dy * sn) < t.length * 0.5 + 0.4 && std::fabs(-dx * sn + dy * cs) < t.width * 0.5 + 0.4) blocked = true;
                }
                for (auto& c : cars_) {
                    if (!c.active || dist2d(c.pos, ahead) > 6) continue;
                    double cs = std::cos(c.yaw), sn = std::sin(c.yaw);
                    double dx = ahead.x - c.pos.x, dy = ahead.y - c.pos.y;
                    if (std::fabs(dx * cs + dy * sn) < c.length * 0.5 + 0.4 && std::fabs(-dx * sn + dy * cs) < c.width * 0.5 + 0.4) blocked = true;
                }
                if (blocked) p.dir = -p.dir;
            }
            p.s += p.dir * p.speed * dt;
            if (p.s < 0) { p.s = 0; p.dir = 1; }
            if (p.s > w.length()) { p.s = w.length(); p.dir = -1; }
            double h; samplePolyline(w.pts, w.acc, p.s, p.pos, h);
            p.yaw = h + (p.dir < 0 ? kPi : 0);
            p.timer -= dt;
            if (p.timer <= 0) {
                p.timer = rng_.range(cfg_.crossingIntervalMin, cfg_.crossingIntervalMax);
                if (w.opposite < 0) break;   // one-way roads: no crossing
                const Walkway& o = walks_[static_cast<std::size_t>(w.opposite)];
                // nearest point on the far walkway
                double bestD = 1e9, bestS = 0;
                for (std::size_t k = 1; k < o.pts.size(); ++k) {
                    const Vec3& a = o.pts[k - 1]; const Vec3& b = o.pts[k];
                    double dx = b.x - a.x, dy = b.y - a.y, L = std::hypot(dx, dy);
                    if (L < 1e-6) continue;
                    double u = clamp(((p.pos.x - a.x) * dx + (p.pos.y - a.y) * dy) / L, 0.0, L);
                    Vec3 q = a + Vec3{dx, dy, 0} * (u / L);
                    double d = dist2d(q, p.pos);
                    if (d < bestD) { bestD = d; bestS = o.acc[k - 1] + u; }
                }
                bool nearJunction = false;
                for (auto& n : nodes_) if (dist2d(n, p.pos) < 18) nearJunction = true;
                if (bestD > 30 || bestD < 3 || nearJunction) break;
                double h2; samplePolyline(o.pts, o.acc, bestS, p.crossTo, h2);
                p.crossFrom = p.pos; p.crossLen = dist2d(p.crossFrom, p.crossTo); p.crossS = 0;
                p.crossTarget = w.opposite; p.crossTargetS = bestS;
                p.state = S::Wait; p.timer = 0;
            }
            break;
        }
        case S::Wait: {
            // look both ways: every vehicle that would reach the crossing line within the needed gap
            double need = p.careless ? 2.2 : 5.5;
            Vec3 A = p.crossFrom, B = p.crossTo;
            double ex = B.x - A.x, ey = B.y - A.y;
            bool safe = true;
            auto check = [&](const Vec3& pos, double yaw, double speed, double len) {
                if (dist2d(pos, A) > 160) return;
                double dx = std::cos(yaw), dy = std::sin(yaw);
                double den = dx * ey - dy * ex;
                double rx = A.x - pos.x, ry = A.y - pos.y;
                if (std::fabs(den) < 1e-6) return;
                double u = (rx * ey - ry * ex) / den;        // distance along the vehicle heading
                double wv = (rx * dy - ry * dx) / den;       // position along the crossing (0..1)
                if (wv < -0.15 || wv > 1.15) return;
                if (std::fabs(u) < len * 0.5 + 1.5) { safe = false; return; }   // on the crossing now
                if (u < 0 || speed < 0.5) return;
                if ((u - len * 0.5) / speed < need) safe = false;
            };
            for (auto& c : cars_) if (c.active) check(c.pos, c.yaw, c.speed, c.length);
            for (auto& t : tr) check(t.pos, t.yaw, t.speed, t.length);
            p.yaw = headingOf(A, B);
            p.timer += dt;
            if (safe) { p.state = S::Cross; p.crossS = 0; }
            else if (p.timer > 40) { p.state = S::Walk; p.timer = rng_.range(cfg_.crossingIntervalMin, cfg_.crossingIntervalMax); }
            break;
        }
        case S::Cross: {
            p.crossS += p.speed * dt;
            double u = p.crossLen > 1e-6 ? clamp(p.crossS / p.crossLen, 0.0, 1.0) : 1.0;
            p.pos = p.crossFrom + (p.crossTo - p.crossFrom) * u;
            p.yaw = headingOf(p.crossFrom, p.crossTo);
            if (u >= 1.0) {
                p.walkway = p.crossTarget; p.s = p.crossTargetS;
                p.dir = rng_.uniform() < 0.5 ? 1 : -1;
                p.state = S::Walk;
                p.timer = rng_.range(cfg_.crossingIntervalMin, cfg_.crossingIntervalMax);
            }
            break;
        }
    }
}

// ---------------------------------------------------------------- per tick

void TrafficSystem::update(World& world) {
    if (!enabled_) return;
    const double dt = World::kControlDt;
    // hits from the previous tick
    for (std::size_t k = 0; k < world.dynamics.size() && k < dynMap_.size(); ++k) {
        const DynamicBody& d = world.dynamics[k];
        if (d.hitBy < 0) continue;
        auto [isPed, idx] = dynMap_[k];
        if (isPed) { auto& p = peds_[static_cast<std::size_t>(idx)]; p.state = Pedestrian::State::Down; p.timer = 0; }
        else cars_[static_cast<std::size_t>(idx)].crashed = true;
    }
    ctl_ = &world.terrain.controls(); now_ = world.time();
    auto tr = trainees(world);
    for (auto& c : cars_) {
        if (c.external) continue;   // moved by the convoy system before this update
        if (c.active) {
            stepVehicle(c, tr, dt);
            if (c.kind == 4) c.trailerYaw = wrapAngle(c.trailerYaw + dt * c.speed / 7.8 * std::sin(wrapAngle(c.yaw - c.trailerYaw)));
            if (c.active) {
                double nearest = 1e9;
                for (auto& t : tr) nearest = std::min(nearest, dist2d(t.pos, c.pos));
                if (!tr.empty() && nearest > cfg_.activeRadius * 1.15) c.active = false;            // left the area
                if (c.crashed && c.speed == 0 && nearest > 200) c.active = false;                  // clear old wrecks
                // Blocked by a stopped trainee across its path in a tight junction: neither can pass. A real
                // driver would back out of the way; the AI car leaves the scene instead.
                if (!c.crashed && c.speed < 0.05 && c.wait > 12.0 && c.leaderTrainee >= 0)
                    for (auto& t : tr)
                        if (t.index == c.leaderTrainee && t.speed < 0.3 && std::fabs(wrapAngle(t.yaw - c.yaw)) > deg2rad(45)) c.active = false;
            }
        }
        if (!c.active) {
            c.wait += dt;   // retry respawning about once a second
            if (std::fmod(c.wait, 1.0) < dt) spawnVehicle(c, tr, cfg_.spawnMinDistance, false);
        }
    }
    for (auto& p : peds_) {
        if (p.active) {
            stepPedestrian(p, tr, dt);
            double nearest = 1e9;
            for (auto& t : tr) nearest = std::min(nearest, dist2d(t.pos, p.pos));
            if (!tr.empty() && nearest > cfg_.activeRadius * 1.15 && p.state != Pedestrian::State::Cross) p.active = false;
            if (p.state == Pedestrian::State::Down && nearest > 200) p.active = false;
        } else {
            p.timer += dt;
            if (std::fmod(p.timer, 1.0) < dt) spawnPedestrian(p, tr, cfg_.spawnMinDistance * 0.6);
        }
    }
    // hand the obstacles to World for this tick
    world.dynamics.clear(); dynMap_.clear();
    for (std::size_t i = 0; i < cars_.size(); ++i) {
        const auto& c = cars_[i];
        if (!c.active) continue;
        DynamicBody d;
        d.id = c.id; d.center = c.pos; d.heading = c.yaw;
        d.length = c.length; d.width = c.width; d.height = c.height; d.mass = c.mass;
        d.velocity = Vec3{std::cos(c.yaw), std::sin(c.yaw), 0} * c.speed;
        if (c.kind == 4) {
            // tractor and semi-trailer are separate boxes
            ArticBodies b = articBodies(c);
            DynamicBody t = d;
            d.center = b.tractor; d.length = b.tractorLength; d.height = 3.0; d.mass = 7000;
            t.center = b.trailer; t.heading = b.trailerYaw; t.length = b.trailerLength; t.mass = c.mass - 7000;
            t.velocity = Vec3{std::cos(b.trailerYaw), std::sin(b.trailerYaw), 0} * c.speed;
            world.dynamics.push_back(t); dynMap_.push_back({false, static_cast<int>(i)});
        }
        world.dynamics.push_back(d); dynMap_.push_back({false, static_cast<int>(i)});
    }
    for (std::size_t i = 0; i < peds_.size(); ++i) {
        const auto& p = peds_[i];
        if (!p.active || p.state == Pedestrian::State::Down) continue;
        DynamicBody d;
        d.id = p.id; d.pedestrian = true; d.center = p.pos; d.heading = p.yaw;
        d.length = d.width = 0.55; d.height = 1.75; d.mass = 75;
        double v = (p.state == Pedestrian::State::Walk || p.state == Pedestrian::State::Cross) ? p.speed : 0;
        d.velocity = Vec3{std::cos(p.yaw), std::sin(p.yaw), 0} * v;
        world.dynamics.push_back(d); dynMap_.push_back({true, static_cast<int>(i)});
    }
    time_ += dt;
}

std::uint64_t TrafficSystem::stateHash() const {
    std::uint64_t h = 1469598103934665603ULL;
    auto mix = [&](double d) { std::uint64_t u; std::memcpy(&u, &d, 8); for (int i = 0; i < 8; ++i) { h ^= (u >> (i * 8)) & 0xFF; h *= 1099511628211ULL; } };
    for (auto& c : cars_) { mix(c.active ? 1 : 0); mix(c.pos.x); mix(c.pos.y); mix(c.speed); mix(c.lane); mix(c.crashed ? 1 : 0); if (c.kind == 4) mix(c.trailerYaw); }
    for (auto& p : peds_) { mix(p.active ? 1 : 0); mix(p.pos.x); mix(p.pos.y); mix(static_cast<double>(static_cast<int>(p.state))); }
    mix(static_cast<double>(rng_.s));
    return h;
}

// ---------------------------------------------------------------- reference-driver advice

double TrafficSystem::advisorySpeed(const World& world, int vi, const std::vector<Vec3>& path, std::size_t from, bool* urgent) const {
    if (urgent) *urgent = false;
    if (vi < 0 || vi >= static_cast<int>(world.vehicles.size()) || path.size() < 2) return 1e9;
    if (!enabled_ && world.vehicles.size() < 2) return 1e9;
    const Vehicle& v = *world.vehicles[static_cast<std::size_t>(vi)];
    Vec3 pos = v.position();
    double yaw = std::atan2(v.frame().c0.y, v.frame().c0.x);
    double L = v.profile().length, W = v.profile().width;
    double speed = std::max(0.0, v.telemetry().forwardSpeed);
    // resample the path ahead from the vehicle's projection
    std::vector<Vec3> P;
    std::size_t i0 = from > 0 ? from - 1 : 0;
    P.push_back({pos.x, pos.y, 0});
    double along = 0;
    for (std::size_t i = i0; i < path.size() && along < 120; ++i) {
        Vec3 q{path[i].x, path[i].y, 0};
        Vec3 d = q - P.back();
        if (d.length() < 0.5) continue;
        if (P.size() == 1 && Vec3{std::cos(yaw), std::sin(yaw), 0}.dot(d) < 0) continue;   // behind us
        along += d.length();
        P.push_back(q);
    }
    if (P.size() < 2) return 1e9;
    std::vector<double> acc; buildAcc(P, acc);
    double cap = 1e9;
    const double b = 2.0;
    auto onPath = [&](const Vec3& q, double thr, double& alongOut) {
        for (std::size_t k = 1; k < P.size(); ++k)
            if (pointSegDist(q, P[k - 1], P[k]) < thr) {
                double dx = P[k].x - P[k - 1].x, dy = P[k].y - P[k - 1].y, l2 = dx * dx + dy * dy;
                double u = l2 > 1e-9 ? clamp(((q.x - P[k - 1].x) * dx + (q.y - P[k - 1].y) * dy) / l2, 0.0, 1.0) : 0;
                alongOut = acc[k - 1] + u * std::sqrt(l2);
                return true;
            }
        return false;
    };
    // vehicles ahead on the path
    auto leader = [&](const Vec3& c, double oyaw, double olen, double ow, double ospeed) {
        if (dist2d(c, pos) > 130) return;
        double cs = std::cos(oyaw), sn = std::sin(oyaw);
        double thr = (W + ow) * 0.5 * 0.92 + (ospeed < 2.0 ? 0.9 : 0.3);   // wider berth to stopped vehicles (long vehicles cut corners)
        double best = 1e9;
        for (double off : {-0.5, -0.25, 0.0, 0.25, 0.5}) {
            Vec3 q{c.x + cs * off * olen, c.y + sn * off * olen, 0};
            double a; if (onPath(q, thr, a)) best = std::min(best, a);
        }
        if (best > 1e8) return;
        double gap = best - L * 0.5;
        if (gap < -1.0) return;   // alongside or behind
        double vl = std::max(0.0, ospeed * std::cos(wrapAngle(oyaw - yaw)));
        double brakingLimit = std::sqrt(std::max(0.0, vl * vl + 2 * b * (gap - 4.5)));
        if (urgent && speed > vl && (speed * speed - vl * vl) / (2 * std::max(gap - 4.5, 0.1)) > 2.5) *urgent = true;
        double follow = vl + 0.3 * (gap - (5.0 + 2.6 * vl));
        cap = std::min(cap, std::max(0.0, std::min(brakingLimit, std::max(follow, vl * 0.6))));
    };
    for (auto& c : cars_) if (c.active) leader(c.pos, c.yaw, c.length, c.width, c.speed);
    for (std::size_t k = 0; k < world.vehicles.size(); ++k) {
        if (static_cast<int>(k) == vi) continue;
        const Vehicle& o = *world.vehicles[k];
        leader(o.position(), std::atan2(o.frame().c0.y, o.frame().c0.x), o.profile().length, o.profile().width, std::max(0.0, o.telemetry().forwardSpeed));
    }
    // pedestrians: stop for anyone crossing on our path, slow down near anyone waiting to cross
    for (auto& p : peds_) {
        if (!p.active) continue;
        double a;
        if ((p.state == Pedestrian::State::Cross || p.state == Pedestrian::State::Down) && onPath(p.pos, W * 0.5 + 2.0, a)) {
            double d = a - L * 0.5 - 4.0;
            cap = std::min(cap, std::sqrt(std::max(0.0, 2 * 2.5 * d)));
            if (urgent && speed * speed / (2 * std::max(d, 0.1)) > 2.5) *urgent = true;
        } else if (p.state == Pedestrian::State::Wait && onPath(p.pos, W * 0.5 + 5.5, a) && a < 50) {
            cap = std::min(cap, 20.0 / 3.6);
        }
    }
    // junctions: give way to traffic that is in, or about to enter, a junction our path crosses
    for (std::size_t n = 0; n < nodes_.size(); ++n) {
        double a;
        if (!onPath(nodes_[n], 9.0, a)) continue;
        if (a > 70) continue;
        double stopAt = a - 9.0 - L * 0.5;
        bool inside = dist2d(pos, nodes_[n]) < 14.0;
        if (inside) continue;   // committed: clear the junction
        bool conflict = false;
        for (auto& c : cars_) {
            if (!c.active || c.crashed) continue;
            double dn = dist2d(c.pos, nodes_[n]);
            double rel = std::fabs(wrapAngle(c.yaw - yaw));
            if (rel < deg2rad(25)) continue;   // same direction of travel
            // oncoming traffic only matters if we turn across it; it rarely shares our path otherwise
            if (dn < 12.0 && c.speed > 0.5) conflict = true;
            else if (c.speed > 1.0 && c.lane >= 0) {
                // distance along its path to this junction (this lane or the next one)
                const GLane& cl = lanes_[static_cast<std::size_t>(c.lane)];
                double dn2 = 1e9;
                if (!c.inConnector && cl.endNode == static_cast<int>(n)) dn2 = cl.length() - c.s;
                else if (c.next >= 0 && lanes_[static_cast<std::size_t>(c.next)].endNode == static_cast<int>(n)) {
                    int ci = connectorIndex(c.lane, c.next);
                    double cl2 = ci >= 0 ? conns_[static_cast<std::size_t>(ci)].length() : 0;
                    dn2 = (c.inConnector ? cl2 - c.s : cl.length() - c.s + cl2) + lanes_[static_cast<std::size_t>(c.next)].length();
                }
                // gap acceptance: we need time to get across, more from a standstill and in a long vehicle
                double tClear = (a + 12.0 + L) / std::max(speed, 3.0);
                if (dn2 / c.speed < std::max(5.0, tClear + 1.5)) conflict = true;
            }
        }
        // stop only if that is comfortable; otherwise carry on through (stopping in the junction is worse)
        if (conflict && stopAt > 0.5 && speed * speed / (2 * stopAt) < 2.5) cap = std::min(cap, std::sqrt(2 * b * stopAt));
        else if (conflict && stopAt <= 0.5 && stopAt > -4.0 && speed < 1.5) cap = 0;   // waiting at the line: stay there
    }
    return cap;
}

}  // namespace ids
