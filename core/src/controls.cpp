// IDS Engine - traffic signals and signs: map data, signal timing, trainee scoring and the
// reference driver's speed cap. See ids/controls.h.
#include "ids/controls.h"
#include <cmath>
#include <cstdio>
#include <map>
#include "ids/assessment.h"
#include "ids/terrain.h"
#include "ids/world.h"

namespace ids {

namespace {
double dist2d(const Vec3& a, const Vec3& b) { return std::hypot(a.x - b.x, a.y - b.y); }
}  // namespace

const char* controlKindName(ControlKind k) {
    switch (k) {
        case ControlKind::Signal: return "signal";
        case ControlKind::Stop: return "stop";
        case ControlKind::GiveWay: return "give_way";
        case ControlKind::NoEntry: return "no_entry";
        case ControlKind::SpeedLimit: return "speed_limit";
        case ControlKind::PedCrossing: return "ped_crossing";
    }
    return "stop";
}

bool parseControlKind(const std::string& s, ControlKind& out) {
    static const std::pair<const char*, ControlKind> names[] = {
        {"signal", ControlKind::Signal}, {"traffic_signals", ControlKind::Signal}, {"stop", ControlKind::Stop},
        {"give_way", ControlKind::GiveWay}, {"no_entry", ControlKind::NoEntry}, {"speed_limit", ControlKind::SpeedLimit},
        {"ped_crossing", ControlKind::PedCrossing}, {"crossing", ControlKind::PedCrossing}};
    for (auto& n : names) if (s == n.first) { out = n.second; return true; }
    return false;
}

const char* aspectName(Aspect a) {
    switch (a) {
        case Aspect::Green: return "green";
        case Aspect::Amber: return "amber";
        case Aspect::Red: return "red";
        case Aspect::Dark: return "dark";
        case Aspect::FlashingAmber: return "flashing_amber";
    }
    return "dark";
}

std::string controlTitle(ControlKind k, double value) {
    switch (k) {
        case ControlKind::Signal: return "TRAFFIC LIGHTS";
        case ControlKind::Stop: return "STOP";
        case ControlKind::GiveWay: return "GIVE WAY";
        case ControlKind::NoEntry: return "NO ENTRY";
        case ControlKind::SpeedLimit: { char b[40]; std::snprintf(b, sizeof b, "SPEED LIMIT %.0f", value); return b; }
        case ControlKind::PedCrossing: return "PEDESTRIAN CROSSING";
    }
    return "SIGN";
}

// ------------------------------------------------------------------------------------ map data

void TrafficControls::load(const Json& map, const std::vector<Lane>& lanes) {
    clear();
    std::map<std::string, int> laneIndex, groupIndex;
    for (std::size_t i = 0; i < lanes.size(); ++i) laneIndex[lanes[i].id] = static_cast<int>(i);
    for (auto& g : map["signal_groups"].items()) {
        SignalGroup sg;
        sg.id = g.get("id", "group");
        sg.centre = {g.get("x", 0.0), g.get("y", 0.0), 0};
        sg.phases = std::max(1, static_cast<int>(g.get("phases", 2.0)));
        sg.green = clamp(g.get("green_s", 25.0), 3.0, 180.0);
        sg.amber = clamp(g.get("amber_s", 3.0), 2.0, 8.0);
        sg.allRed = clamp(g.get("all_red_s", 2.0), 0.0, 10.0);
        sg.offset = g.get("offset_s", 0.0);
        groupIndex[sg.id] = static_cast<int>(groups_.size());
        groups_.push_back(sg);
    }
    byLane_.assign(lanes.size(), {});
    for (auto& c : map["controls"].items()) {
        TrafficControl tc;
        if (!parseControlKind(c.get("kind", ""), tc.kind)) continue;
        tc.id = c.get("id", ("control" + std::to_string(controls_.size())).c_str());
        tc.source = c.get("source", "");
        tc.value = c.get("value", 0.0);
        tc.pos = {c.get("x", 0.0), c.get("y", 0.0), c.get("z", 0.0)};
        tc.heading = c.get("heading", 0.0);
        tc.phase = static_cast<int>(c.get("phase", 0.0));
        if (tc.kind == ControlKind::Signal) {
            std::string g = c.get("group", "");
            auto it = groupIndex.find(g);
            if (it == groupIndex.end()) {
                // a signal without a group runs its own two-phase plan (the second phase is the side road or pedestrians)
                SignalGroup sg; sg.id = g.empty() ? tc.id : g; sg.centre = tc.pos;
                groupIndex[sg.id] = static_cast<int>(groups_.size());
                it = groupIndex.find(sg.id);
                groups_.push_back(sg);
            }
            tc.group = it->second;
            tc.phase = std::max(0, std::min(tc.phase, groups_[static_cast<std::size_t>(tc.group)].phases - 1));
        }
        for (auto& lj : c["lines"].items()) {
            ControlLine ln;
            ln.laneId = lj.get("lane", "");
            const Json& a = lj["a"]; const Json& b = lj["b"];
            ln.a = {a[0].num(), a[1].num(), a.size() > 2 ? a[2].num() : 0.0};
            ln.b = {b[0].num(), b[1].num(), b.size() > 2 ? b[2].num() : 0.0};
            auto it = laneIndex.find(ln.laneId);
            if (it != laneIndex.end()) {
                ln.lane = it->second;
                double lat, along, hd;
                Vec3 m = (ln.a + ln.b) * 0.5;
                if (lanes[static_cast<std::size_t>(ln.lane)].project(m.x, m.y, lat, along, hd)) ln.s = along;
            }
            tc.lines.push_back(ln);
        }
        int ci = static_cast<int>(controls_.size());
        for (std::size_t k = 0; k < tc.lines.size(); ++k)
            if (tc.lines[k].lane >= 0) byLane_[static_cast<std::size_t>(tc.lines[k].lane)].push_back({ci, static_cast<int>(k)});
        controls_.push_back(std::move(tc));
    }
    for (auto& v : byLane_)
        std::sort(v.begin(), v.end(), [&](const std::pair<int, int>& x, const std::pair<int, int>& y) {
            return controls_[static_cast<std::size_t>(x.first)].lines[static_cast<std::size_t>(x.second)].s <
                   controls_[static_cast<std::size_t>(y.first)].lines[static_cast<std::size_t>(y.second)].s;
        });
}

const std::vector<std::pair<int, int>>& TrafficControls::onLane(int lane) const {
    static const std::vector<std::pair<int, int>> none;
    if (lane < 0 || static_cast<std::size_t>(lane) >= byLane_.size()) return none;
    return byLane_[static_cast<std::size_t>(lane)];
}

int TrafficControls::count(ControlKind k) const {
    int n = 0;
    for (auto& c : controls_) n += c.kind == k;
    return n;
}

Aspect TrafficControls::phaseAspect(int group, int phase, double t) const {
    if (mode_ == SignalMode::Off) return Aspect::Dark;
    if (mode_ == SignalMode::FlashingAmber) return Aspect::FlashingAmber;
    if (group < 0 || static_cast<std::size_t>(group) >= groups_.size()) return Aspect::Dark;
    const SignalGroup& g = groups_[static_cast<std::size_t>(group)];
    double cyc = g.cycle();
    double local = std::fmod(t + g.offset, cyc);
    if (local < 0) local += cyc;
    int k = static_cast<int>(local / g.slot());
    double within = local - k * g.slot();
    if (k != phase) return Aspect::Red;
    if (within < g.green) return Aspect::Green;
    if (within < g.green + g.amber) return Aspect::Amber;
    return Aspect::Red;
}

Aspect TrafficControls::aspect(int control, double t) const {
    if (control < 0 || static_cast<std::size_t>(control) >= controls_.size()) return Aspect::Dark;
    const TrafficControl& c = controls_[static_cast<std::size_t>(control)];
    if (c.kind != ControlKind::Signal) return Aspect::Dark;
    return phaseAspect(c.group, c.phase, t);
}

double TrafficControls::aspectElapsed(int control, double t) const {
    Aspect a = aspect(control, t);
    double e = 0;
    for (; e < 400; e += 0.05) if (aspect(control, t - e - 0.05) != a) break;
    return e;
}

double TrafficControls::timeToChange(int control, double t) const {
    Aspect a = aspect(control, t);
    double e = 0;
    for (; e < 400; e += 0.05) if (aspect(control, t + e + 0.05) != a) break;
    return e + 0.05;
}

// ------------------------------------------------------------------------------------ scoring

ControlRules ControlRules::fromJson(const Json& j) {
    ControlRules r;
    if (!j.isObject()) return r;
    r.enabled = j.getBool("enabled", true);
    const Json& red = j["red_light"];
    r.redPenalty = red.get("penalty", r.redPenalty); r.redCritical = red.getBool("critical", r.redCritical);
    const Json& am = j["amber_light"];
    r.amberPenalty = am.get("penalty", r.amberPenalty); r.amberCritical = am.getBool("critical", r.amberCritical);
    r.amberStopDecel = clamp(am.get("stop_decel", r.amberStopDecel), 1.5, 8.0);
    const Json& st = j["stop_sign"];
    r.stopPenalty = st.get("penalty", r.stopPenalty); r.stopCritical = st.getBool("critical", r.stopCritical);
    r.stopKph = clamp(st.get("stop_kph", r.stopKph), 0.5, 10.0);
    const Json& ne = j["no_entry"];
    r.noEntryPenalty = ne.get("penalty", r.noEntryPenalty); r.noEntryCritical = ne.getBool("critical", r.noEntryCritical);
    return r;
}

namespace {

// Signed distance of p past a control line (positive = beyond it in the travel direction) and its
// lateral offset from the line centre. Returns false when p is beside the line or travelling the
// other way.
struct LineFrame { Vec3 mid, n, t; double half; };
LineFrame lineFrame(const ControlLine& ln, double heading) {
    LineFrame f;
    f.mid = (ln.a + ln.b) * 0.5;
    Vec3 ab{ln.b.x - ln.a.x, ln.b.y - ln.a.y, 0};
    double len = std::max(1e-6, std::hypot(ab.x, ab.y));
    f.t = ab / len;
    f.n = {-f.t.y, f.t.x, 0};
    if (f.n.x * std::cos(heading) + f.n.y * std::sin(heading) < 0) f.n = -f.n;
    f.half = 0.5 * len;
    return f;
}

}  // namespace

void ControlMonitor::begin(const ControlRules& rules, int vehicle) {
    r_ = rules; vehicle_ = vehicle; faults_ = 0; tr_.clear();
}

bool ControlMonitor::stoppedAt(int control) const {
    if (control < 0 || static_cast<std::size_t>(control) >= tr_.size()) return false;
    const Track& t = tr_[static_cast<std::size_t>(control)];
    return t.valid && t.held;
}

void ControlMonitor::update(const World& world, Assessor& assessor) {
    const TrafficControls& tc = world.terrain.controls();
    if (tc.empty() || vehicle_ < 0 || static_cast<std::size_t>(vehicle_) >= world.vehicles.size()) return;
    tr_.resize(tc.controls().size());
    const Vehicle& v = *world.vehicles[static_cast<std::size_t>(vehicle_)];
    double yaw = std::atan2(v.frame().c0.y, v.frame().c0.x);
    Vec3 fwd{std::cos(yaw), std::sin(yaw), 0};
    Vec3 front = v.position() + fwd * (0.5 * v.profile().length);
    double speed = std::max(0.0, v.telemetry().forwardSpeed);
    double t = world.time();
    for (std::size_t ci = 0; ci < tc.controls().size(); ++ci) {
        const TrafficControl& c = tc.controls()[ci];
        Track& k = tr_[ci];
        if (c.kind == ControlKind::GiveWay || c.kind == ControlKind::SpeedLimit || c.kind == ControlKind::PedCrossing) continue;
        if (dist2d(front, c.pos) > 120) { k = Track{}; continue; }
        // nearest governed line the vehicle is lined up with
        bool found = false; double d = 0;
        for (auto& ln : c.lines) {
            LineFrame f = lineFrame(ln, c.heading);
            Vec3 r{front.x - f.mid.x, front.y - f.mid.y, 0};
            double dd = r.x * f.n.x + r.y * f.n.y, lat = r.x * f.t.x + r.y * f.t.y;
            if (std::fabs(lat) > f.half + 0.9 || dd < -90 || dd > 8) continue;
            if (fwd.x * f.n.x + fwd.y * f.n.y < 0.5) continue;
            if (!found || std::fabs(dd) < std::fabs(d)) { d = dd; found = true; }
        }
        if (!found) { k = Track{}; continue; }
        Aspect asp = tc.aspect(static_cast<int>(ci), t);
        if (!k.valid) { k.valid = true; k.d = d; k.minSpeed = 1e9; k.last = asp; k.amberCanStop = false; k.stopped = false; k.held = false; }
        double zoneBack = c.kind == ControlKind::Stop ? -20.0 : -6.0;
        if (d >= zoneBack && d <= 2.0) {
            k.minSpeed = std::min(k.minSpeed, speed);
            if (speed * 3.6 <= r_.stopKph) k.stopped = true;
            if (speed < 0.1) k.held = true;      // standstill (the reference driver waits for this)
        }
        if (c.kind == ControlKind::Signal && k.last == Aspect::Green && asp == Aspect::Amber && d < 0) {
            // could the driver have stopped comfortably when the amber came on? (1 s to react)
            k.amberCanStop = -d > speed * 1.0 + speed * speed / (2 * r_.amberStopDecel);
        }
        double crossAt = c.kind == ControlKind::Stop ? 2.0 : c.kind == ControlKind::NoEntry ? 1.0 : 0.0;
        bool crossed = k.d < crossAt && d >= crossAt && speed > 0.2;
        if (crossed && r_.enabled) {
            char msg[200];
            if (c.kind == ControlKind::Signal && asp == Aspect::Red) {
                std::snprintf(msg, sizeof msg, "Crossed the stop line on a red traffic light at %.0f km/h", speed * 3.6);
                assessor.addEvent(t, "red_light", msg, r_.redPenalty, r_.redCritical); ++faults_;
            } else if (c.kind == ControlKind::Signal && asp == Aspect::Amber && k.amberCanStop) {
                std::snprintf(msg, sizeof msg, "Went through on amber when there was room to stop (%.0f km/h)", speed * 3.6);
                assessor.addEvent(t, "amber_light", msg, r_.amberPenalty, r_.amberCritical); ++faults_;
            } else if (c.kind == ControlKind::Stop && !k.stopped) {
                std::snprintf(msg, sizeof msg, "Did not come to a complete stop at the STOP sign (slowest %.1f km/h)", k.minSpeed * 3.6);
                assessor.addEvent(t, "stop_sign", msg, r_.stopPenalty, r_.stopCritical); ++faults_;
            } else if (c.kind == ControlKind::NoEntry) {
                assessor.addEvent(t, "no_entry", "Drove past a NO ENTRY sign", r_.noEntryPenalty, r_.noEntryCritical); ++faults_;
            }
        }
        if (asp != Aspect::Amber) k.amberCanStop = asp == Aspect::Green ? false : k.amberCanStop;
        k.last = asp;
        k.d = d;
    }
    int red = 0;
    for (auto& e : assessor.events()) red += e.rule == "red_light";
    assessor.setMetric("red_light_faults", red);
}

double ControlMonitor::advisorySpeed(const World& world, const std::vector<Vec3>& path, std::size_t from, bool* urgent) const {
    const TrafficControls& tc = world.terrain.controls();
    double cap = 1e9;
    if (tc.empty() || path.empty() || vehicle_ < 0 || static_cast<std::size_t>(vehicle_) >= world.vehicles.size()) return cap;
    const Vehicle& v = *world.vehicles[static_cast<std::size_t>(vehicle_)];
    double yaw = std::atan2(v.frame().c0.y, v.frame().c0.x);
    Vec3 front = v.position() + Vec3{std::cos(yaw), std::sin(yaw), 0} * (0.5 * v.profile().length);
    double speed = std::max(0.0, v.telemetry().forwardSpeed);
    double t = world.time();
    const double b = 1.6;   // planned deceleration for stop lines [m/s^2]
    std::vector<bool> seen(tc.controls().size(), false);
    Vec3 p0 = front; double D = 0;
    for (std::size_t i = std::min(from, path.size() - 1); i < path.size() && D < 160; ++i) {
        Vec3 p1 = path[i];
        Vec3 seg{p1.x - p0.x, p1.y - p0.y, 0};
        double L = std::hypot(seg.x, seg.y);
        if (L < 1e-3) continue;
        for (std::size_t ci = 0; ci < tc.controls().size(); ++ci) {
            const TrafficControl& c = tc.controls()[ci];
            if (seen[ci] || (c.kind != ControlKind::Signal && c.kind != ControlKind::Stop)) continue;
            if (dist2d(c.pos, p0) > L + 40) continue;
            for (auto& ln : c.lines) {
                LineFrame f = lineFrame(ln, c.heading);
                double d0 = (p0.x - f.mid.x) * f.n.x + (p0.y - f.mid.y) * f.n.y;
                double d1 = (p1.x - f.mid.x) * f.n.x + (p1.y - f.mid.y) * f.n.y;
                if (!(d0 < 0 && d1 >= 0)) continue;
                double u = d0 / (d0 - d1);
                Vec3 x = p0 + seg * u;
                double lat = (x.x - f.mid.x) * f.t.x + (x.y - f.mid.y) * f.t.y;
                if (std::fabs(lat) > f.half + 0.5) continue;
                seen[ci] = true;
                double Dl = D + u * L;
                bool hold = false;
                if (c.kind == ControlKind::Signal) {
                    Aspect a = tc.aspect(static_cast<int>(ci), t);
                    if (a != Aspect::Amber && ci < amberGo_.size()) amberGo_[ci] = 0;
                    if (a == Aspect::Red) hold = true;
                    else if (a == Aspect::Amber) {
                        // decide once when the amber is first seen: go only if the line is reached
                        // before the red, or if stopping would need harsh braking
                        if (amberGo_.size() < tc.controls().size()) amberGo_.resize(tc.controls().size(), 0);
                        signed char& dec = amberGo_[ci];
                        if (dec == 0) {
                            bool reach = speed > 0.5 && Dl / speed < tc.timeToChange(static_cast<int>(ci), t) - 0.3;
                            double need = speed * speed / (2 * std::max(Dl - 1.5, 0.1));
                            dec = (reach || need > 4.5) ? 1 : -1;
                        }
                        hold = dec < 0;
                    }
                    else if (a == Aspect::Green) {
                        // waiting at the line: do not move off into a junction the light is about to close
                        hold = speed < 0.5 && Dl < 6.0 && tc.timeToChange(static_cast<int>(ci), t) < 3.0;
                    }
                } else hold = !stoppedAt(static_cast<int>(ci));
                if (hold) {
                    double room = std::max(0.0, Dl - 1.5);
                    double vc = std::sqrt(2 * b * room);
                    if (vc < cap) {
                        cap = vc;
                        // the driver lags a smoothed cap: brake on the exact profile once it is needed
                        if (urgent) *urgent = speed * speed / (2 * std::max(room, 0.1)) > 1.2;
                    }
                }
                break;
            }
        }
        D += L; p0 = p1;
    }
    return cap;
}

}  // namespace ids
