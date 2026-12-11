#include "ids/convoy.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sstream>

namespace ids {

namespace {
double dist2d(const Vec3& a, const Vec3& b) { return std::hypot(a.x - b.x, a.y - b.y); }
int kindFromName(const std::string& n) {
    if (n == "car" || n == "lead" || n == "pilot") return 0;
    if (n == "minibus" || n == "bus") return 1;
    if (n == "artic" || n == "articulated") return 4;
    return 3;   // "truck" and anything else: a load-carrying truck
}
void buildAcc(const std::vector<Vec3>& pts, std::vector<double>& acc) {
    acc.assign(pts.size(), 0.0);
    for (std::size_t i = 1; i < pts.size(); ++i) acc[i] = acc[i - 1] + dist2d(pts[i], pts[i - 1]);
}
double aiLength(int kind) { TrafficVehicle c; TrafficSystem::setKind(c, kind); return c.length; }
// Centre positions along the route, front member first, `gap` between bumpers, the rear member's
// rear bumper 1 m past the route start.
std::vector<double> layout(const std::vector<double>& lengths, double gap) {
    std::vector<double> s(lengths.size(), 0.0);
    double cur = 1.0;
    for (std::size_t k = lengths.size(); k-- > 0;) {
        cur += lengths[k] * 0.5;
        s[k] = cur;
        cur += lengths[k] * 0.5 + gap;
    }
    return s;
}
std::string ordinal(int n) {
    const char* suf = (n % 100 >= 11 && n % 100 <= 13) ? "th" : n % 10 == 1 ? "st" : n % 10 == 2 ? "nd" : n % 10 == 3 ? "rd" : "th";
    return std::to_string(n) + suf;
}
}  // namespace

ConvoyConfig ConvoyConfig::fromJson(const Json& j, const std::vector<Vec3>& routeFromLesson) {
    ConvoyConfig c;
    if (!j.isObject()) return c;
    if (j.has("path")) for (auto& p : j["path"].items()) c.route.push_back({p[0].num(), p[1].num(), 0});
    else c.route = routeFromLesson;
    if (c.route.size() < 2) throw std::runtime_error("convoy: the route needs at least two points (\"path\" or \"route_lesson\" with an autodriver leg)");
    c.speedKph = j.get("speed_kph", c.speedKph);
    c.maxKph = j.get("max_kph", c.speedKph + 10);
    c.startGap = j.get("start_gap_m", c.startGap);
    c.startDelay = j.get("start_delay_s", c.startDelay);
    c.cornerLatAccel = j.get("corner_lat_accel", c.cornerLatAccel);
    const Json& sp = j["spacing"];
    c.minGap = sp.get("min_m", c.minGap);
    c.maxGap = sp.get("max_m", c.maxGap);
    c.lostGap = sp.get("lost_m", std::max(c.lostGap, c.maxGap * 2));
    c.haltMinGap = sp.get("halt_min_m", c.haltMinGap);
    if (c.speedKph < 5 || c.speedKph > 200) throw std::runtime_error("convoy: speed_kph must be 5 to 200");
    if (!(c.minGap > 0 && c.maxGap > c.minGap && c.lostGap > c.maxGap)) throw std::runtime_error("convoy: spacing needs 0 < min_m < max_m < lost_m");
    for (auto& m : j["members"].items()) {
        ConvoyMember cm;
        if (m.has("slot")) { cm.slot = static_cast<int>(m["slot"].num(-1)); cm.ai = false; }
        else { cm.ai = true; cm.kind = kindFromName(m.get("ai", "truck")); }
        cm.label = m.get("label", "");
        c.members.push_back(cm);
    }
    if (c.members.empty()) throw std::runtime_error("convoy: no members");
    for (auto& h : j["halts"].items()) c.halts.push_back({h.get("at_m", 0.0), h.get("hold_s", 30.0)});
    std::sort(c.halts.begin(), c.halts.end(), [](const ConvoyHalt& a, const ConvoyHalt& b) { return a.atM < b.atM; });
    const Json& sc = j["scoring"];
    c.closePenalty = sc.get("close_penalty", c.closePenalty);
    c.farPenalty = sc.get("far_penalty", c.farPenalty);
    c.lostPenalty = sc.get("lost_penalty", c.lostPenalty);
    c.lostCritical = sc.getBool("lost_critical", c.lostCritical);
    c.speedPenalty = sc.get("speed_penalty", c.speedPenalty);
    c.orderPenalty = sc.get("order_penalty", c.orderPenalty);
    c.closeS = sc.get("close_s", c.closeS);
    c.farS = sc.get("far_s", c.farS);
    c.lostS = sc.get("lost_s", c.lostS);
    c.speedS = sc.get("speed_s", c.speedS);
    c.enabled = true;
    return c;
}

int ConvoyConfig::memberOfSlot(int slot) const {
    for (std::size_t i = 0; i < members.size(); ++i) if (!members[i].ai && members[i].slot == slot) return static_cast<int>(i);
    return -1;
}

std::vector<ConvoySystem::Pose> ConvoySystem::startPoses(const ConvoyConfig& cfg, const std::vector<double>& slotLengths, std::vector<Pose>* aiPoses) {
    std::vector<double> len;
    for (auto& m : cfg.members) len.push_back(m.ai ? aiLength(m.kind) : (m.slot >= 0 && m.slot < static_cast<int>(slotLengths.size()) ? slotLengths[static_cast<std::size_t>(m.slot)] : 4.5));
    std::vector<double> s = layout(len, cfg.startGap);
    ConvoySystem tmp; tmp.cfg_ = cfg; buildAcc(cfg.route, tmp.acc_);
    std::vector<Pose> out(slotLengths.size());
    if (aiPoses) aiPoses->clear();
    for (std::size_t k = 0; k < cfg.members.size(); ++k) {
        Vec3 p; double yaw;
        tmp.sample(s[k], p, yaw);
        Pose ps{p.x, p.y, yaw};
        if (cfg.members[k].ai) { if (aiPoses) aiPoses->push_back(ps); }
        else if (cfg.members[k].slot >= 0 && cfg.members[k].slot < static_cast<int>(out.size())) out[static_cast<std::size_t>(cfg.members[k].slot)] = ps;
    }
    return out;
}

void ConvoySystem::sample(double s, Vec3& p, double& yaw) const {
    const auto& P = cfg_.route;
    s = std::max(0.0, std::min(s, routeLength()));
    std::size_t i = static_cast<std::size_t>(std::upper_bound(acc_.begin(), acc_.end(), s) - acc_.begin());
    i = std::max<std::size_t>(1, std::min(i, P.size() - 1));
    double L = acc_[i] - acc_[i - 1];
    double u = L > 1e-9 ? (s - acc_[i - 1]) / L : 0;
    p = {P[i - 1].x + (P[i].x - P[i - 1].x) * u, P[i - 1].y + (P[i].y - P[i - 1].y) * u, 0};
    yaw = std::atan2(P[i].y - P[i - 1].y, P[i].x - P[i - 1].x);
}

double ConvoySystem::project(const Vec3& p, std::size_t& seg) const {
    const auto& P = cfg_.route;
    std::size_t n = P.size() - 1;
    std::size_t a = seg > 6 ? seg - 6 : 0, b = std::min(n, seg + 40);
    if (seg == static_cast<std::size_t>(-1)) { a = 0; b = n; }
    double best = 1e18, bestS = 0; std::size_t bestSeg = a;
    for (std::size_t i = a; i < b; ++i) {
        double dx = P[i + 1].x - P[i].x, dy = P[i + 1].y - P[i].y, l2 = dx * dx + dy * dy;
        double u = l2 > 1e-12 ? clamp(((p.x - P[i].x) * dx + (p.y - P[i].y) * dy) / l2, 0.0, 1.0) : 0.0;
        double qx = P[i].x + dx * u - p.x, qy = P[i].y + dy * u - p.y, d = qx * qx + qy * qy;
        if (d < best) { best = d; bestS = acc_[i] + u * std::sqrt(l2); bestSeg = i; }
    }
    seg = bestSeg;
    return bestS;
}

double ConvoySystem::bendSpeed(double s, double range) const {
    // slowest speed over the next `range` metres for the heading change per metre of route
    double v = 1e9;
    for (double d = 0; d < range; d += 5.0) {
        Vec3 p; double y0, y1;
        sample(s + d, p, y0); sample(s + d + 10.0, p, y1);
        double k = std::fabs(wrapAngle(y1 - y0)) / 10.0;   // curvature [1/m]
        if (k < 1e-4) continue;
        double vb = std::sqrt(cfg_.cornerLatAccel / k);
        // can we slow to it by then?
        v = std::min(v, std::sqrt(vb * vb + 2 * 1.0 * d));
    }
    return v;
}

void ConvoySystem::begin(const ConvoyConfig& cfg, World& world, TrafficSystem& traffic) {
    cfg_ = cfg; m_.clear();
    started_ = halted_ = arrived_ = false; nextHalt_ = 0; haltTimer_ = startTimer_ = 0; leadHoldS_ = -1;
    dropped_.clear();
    if (!cfg_.enabled) return;
    buildAcc(cfg_.route, acc_);
    if (!traffic.enabled()) traffic.enableWithoutLanes(world);
    std::vector<double> len;
    for (auto& mb : cfg_.members) {
        M m;
        if (mb.ai) m.length = aiLength(mb.kind);
        else if (mb.slot >= 0 && mb.slot < static_cast<int>(world.vehicles.size())) m.length = world.vehicles[static_cast<std::size_t>(mb.slot)]->profile().length;
        len.push_back(m.length);
        m_.push_back(m);
    }
    std::vector<double> s = layout(len, cfg_.startGap);
    int aiNo = 0;
    for (std::size_t k = 0; k < m_.size(); ++k) {
        M& m = m_[k];
        const ConvoyMember& mb = cfg_.members[k];
        if (mb.ai) {
            m.s = s[k];
            m.traffic = traffic.addExternal(mb.kind, 900 + (++aiNo));
            TrafficVehicle& c = traffic.external(m.traffic);
            Vec3 p; double yaw; sample(m.s, p, yaw);
            c.pos = {p.x, p.y, world.terrain.height(p.x, p.y)}; c.yaw = yaw; c.speed = 0; c.active = true;
            c.colour = 7;   // convoy livery
        } else if (mb.slot >= 0 && mb.slot < static_cast<int>(world.vehicles.size())) {
            m.seg = static_cast<std::size_t>(-1);
            m.s = project(world.vehicles[static_cast<std::size_t>(mb.slot)]->position(), m.seg);
        }
    }
    dropped_.assign(m_.size(), false);
}

double ConvoySystem::memberSpeed(const World& world, int k) const {
    const ConvoyMember& mb = cfg_.members[static_cast<std::size_t>(k)];
    if (mb.ai) return m_[static_cast<std::size_t>(k)].speed;
    if (mb.slot < 0 || mb.slot >= static_cast<int>(world.vehicles.size())) return 0;
    return std::max(0.0, world.vehicles[static_cast<std::size_t>(mb.slot)]->telemetry().forwardSpeed);
}

int ConvoySystem::aheadOf(int k) const {
    for (int a = k - 1; a >= 0; --a) if (!dropped_[static_cast<std::size_t>(a)]) return a;
    return -1;
}

double ConvoySystem::gapAhead(int k) const {
    int a = aheadOf(k);
    if (a < 0) return 1e9;
    const M& m = m_[static_cast<std::size_t>(k)];
    const M& o = m_[static_cast<std::size_t>(a)];
    return o.s - m.s - (o.length + m.length) * 0.5;
}

// Nearest obstacle on the route ahead of AI member k that is not the member it follows (AI
// traffic, pedestrians crossing, other vehicles): bumper-to-obstacle distance [m].
double ConvoySystem::obstacleGap(const World& world, const TrafficSystem& traffic, int k) const {
    const M& m = m_[static_cast<std::size_t>(k)];
    double best = 1e9;
    const double halfW = 1.3;
    auto test = [&](const Vec3& c, double len, int skipMember) {
        (void)skipMember;
        std::size_t seg = m.seg;
        double s = project(c, seg);
        double ds = s - m.s;
        if (ds < 0 || ds > 90) return;
        Vec3 p; double yaw; sample(s, p, yaw);
        if (dist2d(p, c) > halfW + 1.2) return;
        best = std::min(best, ds - m.length * 0.5 - len * 0.5);
    };
    const auto& cars = traffic.vehicles();
    for (std::size_t i = 0; i < cars.size(); ++i) {
        const auto& c = cars[i];
        if (!c.active || static_cast<int>(i) == m.traffic) continue;
        if (dist2d(c.pos, cars[static_cast<std::size_t>(m.traffic)].pos) > 100) continue;
        test(c.pos, c.length, -1);
    }
    for (auto& v : world.vehicles) {
        Vec3 c = v->position();
        if (dist2d(c, cars[static_cast<std::size_t>(m.traffic)].pos) > 100) continue;
        test(c, v->profile().length, -1);
    }
    for (auto& p : traffic.pedestrians()) {
        if (!p.active || (p.state != Pedestrian::State::Cross && p.state != Pedestrian::State::Down)) continue;
        if (dist2d(p.pos, cars[static_cast<std::size_t>(m.traffic)].pos) > 60) continue;
        test(p.pos, 0.6, -1);
    }
    return best;
}

double ConvoySystem::leadTarget(const World& world) const {
    const M& m = m_[0];
    if (!started_ || halted_) return 0;
    double v = std::min(cfg_.speedKph / 3.6, bendSpeed(m.s, 60));
    // stop at the next halt and at the debus point (front bumper on the mark)
    double stopAt = routeLength() - 1.0;
    if (nextHalt_ < static_cast<int>(cfg_.halts.size())) stopAt = std::min(stopAt, cfg_.halts[static_cast<std::size_t>(nextHalt_)].atM);
    double toStop = stopAt - (m.s + m.length * 0.5);
    v = std::min(v, std::sqrt(std::max(0.0, 2 * 1.2 * toStop)));
    if (toStop < 0.3) v = 0;
    // keep the convoy together: ease off as the worst gap behind opens beyond the band, stop at lost contact
    double worst = 0;
    for (int k = 1; k < static_cast<int>(m_.size()); ++k) if (!dropped_[static_cast<std::size_t>(k)]) worst = std::max(worst, gapAhead(k));
    const double ease = cfg_.maxGap * 0.85;
    if (worst > ease) {
        double f = clamp(1.0 - (worst - ease) / (cfg_.lostGap - ease), 0.0, 1.0);
        v *= f;
    }
    (void)world;
    return v;
}

void ConvoySystem::step(const World& world, TrafficSystem& traffic) {
    if (!cfg_.enabled) return;
    const double dt = World::kControlDt;
    if (!started_) { startTimer_ += dt; if (startTimer_ >= cfg_.startDelay) started_ = true; }
    // trainee members: where they are along the route
    for (std::size_t k = 0; k < m_.size(); ++k) {
        const ConvoyMember& mb = cfg_.members[k];
        if (mb.ai || mb.slot < 0 || mb.slot >= static_cast<int>(world.vehicles.size())) continue;
        m_[k].s = project(world.vehicles[static_cast<std::size_t>(mb.slot)]->position(), m_[k].seg);
        m_[k].speed = memberSpeed(world, static_cast<int>(k));
    }
    // AI members, front to back
    for (std::size_t k = 0; k < m_.size(); ++k) {
        if (!cfg_.members[k].ai) continue;
        M& m = m_[k];
        TrafficVehicle& c = traffic.external(m.traffic);
        double target;
        if (k == 0) target = leadTarget(world);
        else {
            int a = aheadOf(static_cast<int>(k));
            if (a < 0) target = leadTarget(world);
            else {
                double gap = gapAhead(static_cast<int>(k));
                double va = memberSpeed(world, a);
                double want = cfg_.minGap + 0.35 * (cfg_.maxGap - cfg_.minGap);
                target = va + 0.25 * (gap - want);
                target = std::min(target, std::sqrt(std::max(0.0, va * va + 2 * 2.0 * (gap - cfg_.haltMinGap - 2.0))));
                target = std::min(target, std::min(cfg_.maxKph, cfg_.speedKph + 8) / 3.6);
                target = std::min(target, bendSpeed(m.s, 60));
                if (!started_) target = 0;
            }
        }
        double og = obstacleGap(world, traffic, static_cast<int>(k));
        if (og < 1e8) target = std::min(target, std::sqrt(std::max(0.0, 2 * 3.0 * (og - 3.0))));
        if (c.crashed) target = 0;
        target = std::max(0.0, target);
        // the lead pulls away gently so that loaded trucks behind can keep their place
        double accel = k == 0 ? 0.6 : (c.kind == 0 ? 1.4 : 0.9);
        double dv = clamp(target - m.speed, -6.0 * dt, accel * dt);
        if (target < m.speed && m.speed - target < 0.4) dv = std::max(dv, -2.0 * dt);
        m.speed = std::max(0.0, m.speed + dv);
        c.accel = dv / dt;
        m.s = std::min(routeLength(), m.s + m.speed * dt);
        Vec3 p; double yaw; sample(m.s, p, yaw);
        c.pos = {p.x, p.y, world.terrain.height(p.x, p.y)}; c.yaw = yaw; c.speed = m.speed;
        m.seg = 0; project(p, m.seg);
    }
    // halts and arrival (lead vehicle)
    const M& lead = m_[0];
    double front = lead.s + lead.length * 0.5;
    if (started_ && nextHalt_ < static_cast<int>(cfg_.halts.size()) && lead.speed < 0.05 && cfg_.halts[static_cast<std::size_t>(nextHalt_)].atM - front < (cfg_.members[0].ai ? 1.5 : 25.0)) {
        haltTimer_ += dt;
        if (haltTimer_ >= cfg_.halts[static_cast<std::size_t>(nextHalt_)].holdS) { ++nextHalt_; haltTimer_ = 0; }
    }
    if (started_ && !arrived_ && lead.speed < 0.3 && routeLength() - front < (cfg_.members[0].ai ? 2.0 : 25.0)) arrived_ = true;
}

void ConvoySystem::assess(const World& world, int slot, Assessor& a, double timeLimit) {
    int k = cfg_.memberOfSlot(slot);
    if (!cfg_.enabled || k < 0) return;
    auto uk = static_cast<std::size_t>(k);
    if (a.finished()) { dropped_[uk] = a.finishReason() != "completed"; return; }
    M& m = m_[uk];
    const Vehicle& v = *world.vehicles[static_cast<std::size_t>(slot)];
    const double dt = World::kControlDt, t = world.time();
    double speed = std::max(0.0, v.telemetry().forwardSpeed), kph = speed * 3.6;
    char b[200];
    if (!started_) return;
    // speed discipline
    if (kph > cfg_.maxKph + 0.5) {
        m.speedT += dt; m.overSpeed += dt;
        if (!m.speedOn && m.speedT >= cfg_.speedS) {
            m.speedOn = true; ++m.speedN;
            std::snprintf(b, sizeof b, "exceeded the convoy maximum speed: %.0f km/h (maximum %g km/h)", kph, cfg_.maxKph);
            a.addEvent(t, "convoy_speed", b, cfg_.speedPenalty, false);
        }
    } else { m.speedT = 0; m.speedOn = false; }

    int ah = aheadOf(k);
    std::string aheadName = ah < 0 ? std::string() : (cfg_.members[static_cast<std::size_t>(ah)].label.empty() ? "the vehicle ahead" : cfg_.members[static_cast<std::size_t>(ah)].label);
    if (ah >= 0) {
        double gap = gapAhead(k);
        double va = memberSpeed(world, ah);
        // order: overtaking the vehicle ahead
        if (m.s > m_[static_cast<std::size_t>(ah)].s) {
            if (!m.orderOn) {
                m.orderOn = true; ++m.orderN;
                std::snprintf(b, sizeof b, "left convoy position: overtook %s", aheadName.c_str());
                a.addEvent(t, "convoy_order", b, cfg_.orderPenalty, false);
            }
        } else if (gap > 5.0) m.orderOn = false;
        bool rolling = va > 1.0 || speed > 1.0;
        if (rolling && gap > -5.0) {
            m.haltCloseOn = false;
            m.gapSum += gap * dt; m.gapTime += dt;
            if (gap >= cfg_.minGap && gap <= cfg_.maxGap) m.inBand += dt;
            if (speed > 2.0) m.minGap = std::min(m.minGap, gap);
            m.maxGap = std::max(m.maxGap, gap);
            if (gap < cfg_.minGap && speed > 2.0) {
                m.closeT += dt;
                if (!m.closeOn && m.closeT >= cfg_.closeS) {
                    m.closeOn = true; ++m.closeN;
                    std::snprintf(b, sizeof b, "closed up: %.0f m behind %s at %.0f km/h (keep at least %g m)", gap, aheadName.c_str(), kph, cfg_.minGap);
                    a.addEvent(t, "convoy_spacing", b, cfg_.closePenalty, false);
                }
            } else { m.closeT = 0; if (gap >= cfg_.minGap) m.closeOn = false; }
            if (gap > cfg_.maxGap) {
                m.farT += dt;
                if (!m.farOn && m.farT >= cfg_.farS) {
                    m.farOn = true; ++m.farN;
                    std::snprintf(b, sizeof b, "dropped back: %.0f m behind %s (keep within %g m)", gap, aheadName.c_str(), cfg_.maxGap);
                    a.addEvent(t, "convoy_spacing", b, cfg_.farPenalty, false);
                }
            } else { m.farT = 0; m.farOn = false; }
            if (gap > cfg_.lostGap) {
                m.lostT += dt;
                if (!m.lostOn && m.lostT >= cfg_.lostS) {
                    m.lostOn = true; ++m.lostN;
                    std::snprintf(b, sizeof b, "lost contact with %s: %.0f m gap (contact lost beyond %g m)", aheadName.c_str(), gap, cfg_.lostGap);
                    a.addEvent(t, "convoy_contact", b, cfg_.lostPenalty, cfg_.lostCritical);
                }
            } else if (gap < cfg_.maxGap) { m.lostT = 0; m.lostOn = false; }
        } else if (!rolling) {
            // halted: keep the dispersion, do not close right up on the vehicle ahead
            m.closeT = m.farT = 0;
            if (gap < cfg_.haltMinGap && gap > -5.0 && !m.haltCloseOn) {
                m.haltCloseOn = true; ++m.closeN;
                std::snprintf(b, sizeof b, "closed up at the halt: %.1f m behind %s (leave at least %g m)", std::max(0.0, gap), aheadName.c_str(), cfg_.haltMinGap);
                a.addEvent(t, "convoy_spacing", b, cfg_.closePenalty, false);
            }
        }
    }
    a.setMetric("convoy_position", k + 1);
    a.setMetric("convoy_mean_gap_m", m.gapTime > 0 ? std::round(m.gapSum / m.gapTime * 10) / 10 : -1.0);
    a.setMetric("convoy_time_in_band_pct", m.gapTime > 0 ? std::round(m.inBand / m.gapTime * 1000) / 10 : -1.0);
    a.setMetric("convoy_min_gap_m", m.minGap < 1e8 ? std::round(m.minGap * 10) / 10 : -1.0);
    a.setMetric("convoy_max_gap_m", m.gapTime > 0 ? std::round(m.maxGap * 10) / 10 : -1.0);
    a.setMetric("convoy_time_over_speed_s", std::round(m.overSpeed * 10) / 10);
    a.setMetric("convoy_spacing_faults", m.closeN + m.farN);
    a.setMetric("convoy_lost_contact", m.lostN);

    // debus point: the lead has arrived; stop in your place (within the band) with the handbrake on
    if (arrived_) {
        bool placed = ah < 0 || (gapAhead(k) <= cfg_.maxGap && memberSpeed(world, ah) < 0.3);
        if (placed && speed < 0.3 && v.lastInputs().handbrake > 0.5) {
            m.stillT += dt;
            if (m.stillT > 2.0) { a.finishNow("completed"); return; }
        } else m.stillT = 0;
    }
    if (t + dt >= timeLimit)
        a.addEvent(t, "convoy_debus", "did not reach the debus point in place before the time limit", 20, false);
}

double ConvoySystem::advisorySpeed(const World& world, int slot) const {
    int k = cfg_.memberOfSlot(slot);
    if (!cfg_.enabled || k < 0) return 1e9;
    if (!started_) return 0;
    const M& m = m_[static_cast<std::size_t>(k)];
    int a = aheadOf(k);
    double cap = cfg_.speedKph / 3.6;
    if (a < 0) {
        // trainee leads: convoy speed, halts at the halt points
        if (halted_) return 0;
        if (nextHalt_ < static_cast<int>(cfg_.halts.size())) {
            double toStop = cfg_.halts[static_cast<std::size_t>(nextHalt_)].atM - (m.s + m.length * 0.5);
            cap = std::min(cap, std::sqrt(std::max(0.0, 2 * 1.2 * toStop)));
            if (toStop < 0.5) cap = 0;
        }
        return cap;
    }
    double gap = gapAhead(k), va = memberSpeed(world, a);
    double want = cfg_.minGap + 0.22 * (cfg_.maxGap - cfg_.minGap);
    cap = std::min(std::min(cfg_.maxKph - 3, cfg_.speedKph + 6) / 3.6, std::max(0.0, va + 0.35 * (gap - want)));
    cap = std::min(cap, std::sqrt(std::max(0.0, va * va + 2 * 1.5 * (gap - cfg_.haltMinGap - 3.0))));
    return std::max(0.0, cap);
}

std::string ConvoySystem::hudLine(const World& world, int slot) const {
    int k = cfg_.memberOfSlot(slot);
    if (!cfg_.enabled || k < 0) return std::string();
    char b[200];
    int a = aheadOf(k);
    std::string state = !started_ ? "forming up" : arrived_ ? "at the debus point" : halted_ ? "halted" : "moving";
    if (a < 0) std::snprintf(b, sizeof b, "Convoy (%s): you lead, %g km/h", state.c_str(), cfg_.speedKph);
    else std::snprintf(b, sizeof b, "Convoy (%s): %s of %d, gap %.0f m (keep %g-%g m), max %g km/h", state.c_str(), ordinal(k + 1).c_str(), members(), gapAhead(k), cfg_.minGap, cfg_.maxGap, cfg_.maxKph);
    (void)world;
    return b;
}

bool ConvoySystem::command(const std::string& args, double t, Json& reply, std::string& logText) {
    std::istringstream is(args);
    std::string sub; is >> sub;
    reply["ok"] = true;
    char b[160];
    if (!cfg_.enabled) { reply["ok"] = false; reply["error"] = "this lesson has no convoy"; return true; }
    if (sub.empty() || sub == "status") { reply["convoy"] = status(); return true; }
    if (sub == "halt") { halted_ = true; logText = "convoy halt ordered"; }
    else if (sub == "go" || sub == "resume" || sub == "start") {
        halted_ = false;
        if (!started_) started_ = true;
        else if (nextHalt_ < static_cast<int>(cfg_.halts.size()) && haltTimer_ > 0) { ++nextHalt_; haltTimer_ = 0; }
        logText = "convoy move ordered";
    } else if (sub == "speed" || sub == "max") {
        double v = -1; is >> v;
        if (!(v >= 5 && v <= 200)) { reply["ok"] = false; reply["error"] = "speed must be 5 to 200 km/h"; return true; }
        if (sub == "speed") { cfg_.speedKph = v; cfg_.maxKph = std::max(cfg_.maxKph, v); } else cfg_.maxKph = std::max(v, cfg_.speedKph);
        std::snprintf(b, sizeof b, "convoy speed %g km/h, maximum %g km/h", cfg_.speedKph, cfg_.maxKph); logText = b;
    } else if (sub == "spacing") {
        double lo = -1, hi = -1; is >> lo >> hi;
        if (!(lo > 0 && hi > lo && hi < cfg_.lostGap)) { reply["ok"] = false; reply["error"] = "spacing MIN MAX in metres, 0 < MIN < MAX < lost-contact distance"; return true; }
        cfg_.minGap = lo; cfg_.maxGap = hi;
        std::snprintf(b, sizeof b, "convoy spacing %g-%g m", lo, hi); logText = b;
    } else return false;
    (void)t;
    reply["convoy"] = status();
    return true;
}

std::string ConvoySystem::state() const {
    return !started_ ? "forming_up" : arrived_ ? "arrived" : halted_ ? "halted" : (nextHalt_ < static_cast<int>(cfg_.halts.size()) && haltTimer_ > 0) ? "at_halt" : "moving";
}

Json ConvoySystem::status() const {
    Json s = Json::object();
    s["state"] = state();
    s["speed_kph"] = cfg_.speedKph; s["max_kph"] = cfg_.maxKph;
    s["min_gap_m"] = cfg_.minGap; s["max_gap_m"] = cfg_.maxGap; s["lost_gap_m"] = cfg_.lostGap;
    s["route_m"] = std::round(routeLength());
    s["lead_m"] = m_.empty() ? 0.0 : std::round(m_[0].s + m_[0].length * 0.5);
    s["halts_done"] = nextHalt_; s["halts"] = static_cast<double>(cfg_.halts.size());
    Json mem = Json::array();
    for (std::size_t k = 0; k < m_.size(); ++k) {
        Json e = Json::object();
        const ConvoyMember& mb = cfg_.members[k];
        e["label"] = mb.label.empty() ? (mb.ai ? "AI " + std::to_string(k + 1) : "Station " + std::to_string(mb.slot + 1)) : mb.label;
        e["ai"] = mb.ai;
        if (!mb.ai) e["slot"] = mb.slot;
        e["speed_kph"] = std::round(m_[k].speed * 36) / 10;
        double g = gapAhead(static_cast<int>(k));
        e["gap_m"] = g < 1e8 ? std::round(g * 10) / 10 : -1.0;
        e["dropped"] = static_cast<bool>(dropped_[k]);
        mem.push(e);
    }
    s["members"] = mem;
    return s;
}

std::uint64_t ConvoySystem::stateHash() const {
    std::uint64_t h = 1469598103934665603ULL;
    auto mix = [&](double d) { std::uint64_t u; std::memcpy(&u, &d, 8); for (int i = 0; i < 8; ++i) { h ^= (u >> (i * 8)) & 0xFF; h *= 1099511628211ULL; } };
    for (auto& m : m_) { mix(m.s); mix(m.speed); }
    mix(started_); mix(halted_); mix(arrived_); mix(nextHalt_); mix(haltTimer_);
    return h;
}

}  // namespace ids
