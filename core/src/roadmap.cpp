// IDS Engine - road network -> IDS map conversion, map loading, lane-graph routing and route lessons.
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <limits>
#include <map>
#include <queue>
#include <stdexcept>
#include "ids/controls.h"
#include "ids/roadnet.h"

namespace ids {

namespace {

double r3(double v) { return std::round(v * 1000.0) / 1000.0; }
double dist2(const Vec3& a, const Vec3& b) { return std::hypot(a.x - b.x, a.y - b.y); }

bool endsWith(const std::string& s, const std::string& suf) {
    if (s.size() < suf.size()) return false;
    for (std::size_t i = 0; i < suf.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(s[s.size() - suf.size() + i])) != suf[i]) return false;
    return true;
}

bool isDrivingType(const std::string& t) {
    return t == "driving" || t == "entry" || t == "exit" || t == "onRamp" || t == "offRamp" || t == "connectingRamp" ||
           t == "bidirectional" || t == "slipLane";
}

// Surface for a lane: explicit material wins, then the lane type table, then the default.
std::string laneSurface(const odr::Lane& l, const Json& defaults) {
    static const char* known[] = {"asphalt", "concrete", "gravel", "dirt", "grass", "mud", "sand"};
    if (!l.material.empty()) {
        std::string m = l.material;
        for (auto& k : known) if (m == k) return m;
        const Json& alias = defaults["surface_aliases"];
        if (alias.has(m)) return alias[m].str("asphalt");
        return "asphalt";
    }
    const Json& byType = defaults["surface_by_lane_type"];
    if (byType.has(l.type)) return byType[l.type].str("asphalt");
    if (l.type == "shoulder") return "gravel";
    if (l.type == "sidewalk" || l.type == "curb" || l.type == "walking") return "concrete";
    if (l.type == "median") return "grass";
    return defaults["surface_by_lane_type"].get("default", "asphalt");
}

double speedFor(const odr::Road& r, const odr::Lane& l, double s, const Json& defaults) {
    if (!l.speeds.empty() && l.speeds.front().kph > 0) return l.speeds.front().kph;
    const odr::TypeRecord* tr = nullptr;
    for (auto& t : r.types) if (t.s <= s + 1e-9) tr = &t;
    if (tr && tr->speedKph > 0) return tr->speedKph;
    std::string type = tr ? tr->type : "town";
    const Json& tbl = defaults["speed_by_road_type_kph"];
    if (tbl.has(type)) return tbl[type].num(50);
    if (type == "motorway") return 100;
    if (type == "rural") return 80;
    return 50;
}

}  // namespace

Json roadNetworkToMap(const odr::Network& net, const RoadImportOptions& opt) {
    struct StripOut { std::string id, surface; bool lit = false; std::vector<std::array<double, 4>> pts; };
    struct LaneOut { std::string id, road; int lane = 0; double widthSum = 0; int n = 0; double speed = 50; std::vector<Vec3> pts; };
    std::vector<StripOut> strips;
    std::vector<LaneOut> lanes;
    const double ch = std::cos(net.offHdg), sh = std::sin(net.offHdg);
    double zmin = std::numeric_limits<double>::max();

    for (auto& r : net.roads) {
        if (r.plan.empty() || r.sections.empty() || r.length <= 0) continue;
        bool lht = r.rule == "LHT";
        for (std::size_t si = 0; si < r.sections.size(); ++si) {
            const auto& sec = r.sections[si];
            double s0 = sec.s, s1 = std::min(r.sectionEnd(si), r.length);
            if (s1 - s0 < 1e-3) continue;
            // sample positions: adaptive to curvature, always including geometry boundaries
            std::vector<double> ss;
            double s = s0;
            while (s < s1 - 1e-6) {
                ss.push_back(s);
                double k = std::fabs(r.curvatureAt(s));
                double step = k > 1e-9 ? std::sqrt(8.0 * opt.chordTolerance / k) : opt.maxStep;
                step = clamp(step, 0.5, opt.maxStep);
                double next = s + step;
                for (auto& g : r.plan) if (g.s > s + 1e-6 && g.s < next) { next = g.s; break; }
                s = next;
            }
            ss.push_back(s1);

            std::size_t nl = sec.left.size(), nr = sec.right.size();
            std::vector<StripOut> secStrips(nl + nr);
            std::vector<LaneOut> secLanes(nl + nr);
            char buf[160];
            for (std::size_t i = 0; i < nl + nr; ++i) {
                const odr::Lane& l = i < nl ? sec.left[i] : sec.right[i - nl];
                std::snprintf(buf, sizeof buf, "%s_s%zu_%d", r.id.c_str(), si, l.id);
                secStrips[i].id = buf;
                secStrips[i].lit = r.lit;
                secStrips[i].surface = laneSurface(l, opt.defaults);
                secLanes[i].id = buf; secLanes[i].road = r.id; secLanes[i].lane = l.id;
                secLanes[i].speed = speedFor(r, l, s0, opt.defaults);
            }
            std::vector<std::pair<double, double>> le, re;
            for (double sv : ss) {
                double x, y, hdg;
                r.refPose(sv, x, y, hdg);
                double z = r.elevationAt(sv) + net.offZ;
                r.laneEdges(si, sv, le, re);
                double nx = -std::sin(hdg), ny = std::cos(hdg);  // left normal
                for (std::size_t i = 0; i < nl + nr; ++i) {
                    auto e = i < nl ? le[i] : re[i - nl];
                    double tc = 0.5 * (e.first + e.second), w = std::fabs(e.second - e.first);
                    double px = x + nx * tc, py = y + ny * tc;
                    double wx = net.offX + px * ch - py * sh, wy = net.offY + px * sh + py * ch;
                    secStrips[i].pts.push_back({wx, wy, z, w});
                    secLanes[i].pts.push_back({wx, wy, z});
                    secLanes[i].widthSum += w; secLanes[i].n++;
                    zmin = std::min(zmin, z);
                }
            }
            for (std::size_t i = 0; i < nl + nr; ++i) {
                const odr::Lane& l = i < nl ? sec.left[i] : sec.right[i - nl];
                if (l.type == "none" || l.type == "border") continue;
                double maxW = 0; for (auto& p : secStrips[i].pts) maxW = std::max(maxW, p[3]);
                if (maxW < 0.05) continue;
                strips.push_back(secStrips[i]);
                if (isDrivingType(l.type)) {
                    LaneOut lo = secLanes[i];
                    bool forward = (l.id < 0) != lht;  // RHT: right lanes travel along +s
                    if (!forward) std::reverse(lo.pts.begin(), lo.pts.end());
                    lanes.push_back(std::move(lo));
                }
            }
        }
    }
    if (strips.empty()) throw std::runtime_error("road network has no usable lanes");
    double zoff = opt.rebaseElevation ? zmin : 0.0;

    Json map = Json::object();
    map["name"] = net.name;
    map["description"] = "Imported road network" + (net.source.empty() ? std::string() : " (" + net.source + ")") + ". Right-hand traffic unless the data says otherwise.";
    if (!net.attribution.empty()) map["attribution"] = net.attribution;
    map["base_surface"] = opt.baseSurface;
    double minx = 1e300, miny = 1e300, maxx = -1e300, maxy = -1e300;
    Json roads = Json::array();
    for (auto& st : strips) {
        Json r = Json::object(); r["id"] = st.id; r["surface"] = st.surface;
        if (st.lit) r["lit"] = true;
        Json pts = Json::array();
        for (auto& p : st.pts) {
            Json q = Json::array(); q.push(r3(p[0])); q.push(r3(p[1])); q.push(r3(p[2] - zoff)); q.push(r3(p[3]));
            pts.push(q);
            minx = std::min(minx, p[0]); maxx = std::max(maxx, p[0]); miny = std::min(miny, p[1]); maxy = std::max(maxy, p[1]);
        }
        r["points"] = pts;
        roads.push(r);
    }
    map["roads"] = roads;
    if (!net.streetLamps.empty()) {
        Json sl = Json::array();
        for (auto& l : net.streetLamps) {
            Json q = Json::array();
            q.push(r3(net.offX + l[0] * ch - l[1] * sh)); q.push(r3(net.offY + l[0] * sh + l[1] * ch)); q.push(r3(l[2]));
            sl.push(q);
        }
        map["street_lights"] = sl;
    }

    // Traffic signals and signs: each road signal becomes a control on the lanes it governs
    // (stop lines across those lanes at the signal's s). Speed-limit signs set their lanes' limit.
    Json controls = Json::array(), groupsJ = Json::array();
    {
        std::map<std::string, std::size_t> laneAt;
        for (std::size_t i = 0; i < lanes.size(); ++i) laneAt[lanes[i].id] = i;
        std::map<std::string, std::string> controllerOf;
        for (auto& c : net.controllers) for (auto& sid : c.signalIds) controllerOf[sid] = c.id;
        struct SigOut { Json j; std::string group; double heading; Vec3 pos; };
        std::vector<SigOut> sigs;
        auto world = [&](double px, double py) { return Vec3{net.offX + px * ch - py * sh, net.offY + px * sh + py * ch, 0}; };
        for (auto& r : net.roads) {
            if (r.plan.empty() || r.sections.empty()) continue;
            bool lht = r.rule == "LHT";
            for (auto& g : r.signals) {
                std::string kind = odr::signalKind(g);
                if (kind.empty()) continue;
                double s = clamp(g.s, 0.0, r.length);
                std::size_t si = 0;
                for (std::size_t k = 0; k < r.sections.size(); ++k) if (r.sections[k].s <= s + 1e-9) si = k;
                double x, y, hdg; r.refPose(s, x, y, hdg);
                double z = r.elevationAt(s) + net.offZ - zoff;
                double nx = -std::sin(hdg), ny = std::cos(hdg);
                std::vector<std::pair<double, double>> le, re;
                r.laneEdges(si, s, le, re);
                std::vector<std::string> dirs;
                if (g.orientation == "-") dirs = {"-"};
                else if (g.orientation == "none" && kind != "ped_crossing") dirs = {"+", "-"};
                else dirs = {g.orientation == "none" ? "none" : "+"};
                for (auto& dir : dirs) {
                    Json c = Json::object();
                    c["id"] = g.id + (dirs.size() > 1 ? (dir == "+" ? "_f" : "_b") : "");
                    c["kind"] = kind;
                    c["source"] = g.source.empty() ? "OpenDRIVE road " + r.id + " signal " + g.id : g.source;
                    double heading = dir == "-" ? hdg + kPi : hdg;
                    double tPost = g.t;
                    if (dirs.size() > 1) {
                        // one post per direction, on its own kerb
                        double tr = re.empty() ? -3 : re.back().second, tl = le.empty() ? 3 : le.back().second;
                        tPost = dir == "-" ? tl + 0.6 : tr - 0.6;
                    }
                    Vec3 post = world(x + nx * tPost, y + ny * tPost);
                    c["x"] = r3(post.x); c["y"] = r3(post.y); c["z"] = r3(z + g.zOffset);
                    c["heading"] = r3(wrapAngle(heading + net.offHdg));
                    if (g.value > 0) c["value"] = r3(g.value);
                    if (g.height > 0) c["height"] = r3(g.height);
                    Json lines = Json::array();
                    const auto& sec = r.sections[si];
                    for (int side = 0; side < 2; ++side) {
                        const auto& ls = side == 0 ? sec.left : sec.right;
                        const auto& es = side == 0 ? le : re;
                        for (std::size_t i = 0; i < ls.size(); ++i) {
                            const odr::Lane& l = ls[i];
                            if (!isDrivingType(l.type)) continue;
                            bool forward = (l.id < 0) != lht;
                            if (dir == "+" && !forward) continue;
                            if (dir == "-" && forward) continue;
                            char buf[160]; std::snprintf(buf, sizeof buf, "%s_s%zu_%d", r.id.c_str(), si, l.id);
                            auto it = laneAt.find(buf);
                            if (it == laneAt.end()) continue;
                            if (kind == "speed_limit" && g.value > 0) lanes[it->second].speed = clamp(g.value, 5.0, 200.0);
                            Vec3 a = world(x + nx * es[i].first, y + ny * es[i].first), b = world(x + nx * es[i].second, y + ny * es[i].second);
                            Json lj = Json::object(); lj["lane"] = std::string(buf);
                            Json ja = Json::array(); ja.push(r3(a.x)); ja.push(r3(a.y)); ja.push(r3(z));
                            Json jb = Json::array(); jb.push(r3(b.x)); jb.push(r3(b.y)); jb.push(r3(z));
                            lj["a"] = ja; lj["b"] = jb;
                            lines.push(lj);
                        }
                    }
                    if (lines.size() == 0) continue;
                    c["lines"] = lines;
                    SigOut so; so.j = c; so.heading = heading + net.offHdg; so.pos = post;
                    if (kind == "signal") { auto it = controllerOf.find(g.id); so.group = it != controllerOf.end() ? it->second : std::string(); }
                    sigs.push_back(so);
                }
            }
        }
        // signals without a controller: those within 45 m of each other form one junction
        for (std::size_t i = 0; i < sigs.size(); ++i) {
            if (sigs[i].j["kind"].str() != "signal" || !sigs[i].group.empty()) continue;
            sigs[i].group = "signals_" + sigs[i].j["id"].str();
            for (std::size_t j = i + 1; j < sigs.size(); ++j)
                if (sigs[j].j["kind"].str() == "signal" && sigs[j].group.empty() && dist2(sigs[i].pos, sigs[j].pos) < 45.0) sigs[j].group = sigs[i].group;
        }
        // fixed-time plans: approaches on the same axis share a phase; phase 2 serves the cross
        // traffic (or pedestrians, at a crossing with signals on one road only)
        const Json& st = opt.defaults["signals"];
        double green = st.get("green_s", 25.0), amber = st.get("amber_s", 3.0), allRed = st.get("all_red_s", 2.0);
        std::map<std::string, int> groupNo;
        std::vector<std::string> order;
        for (auto& so : sigs) if (so.j["kind"].str() == "signal" && !groupNo.count(so.group)) { groupNo[so.group] = static_cast<int>(order.size()); order.push_back(so.group); }
        for (std::size_t gi = 0; gi < order.size(); ++gi) {
            double h0 = 0; bool have = false; Vec3 cen; int n = 0;
            for (auto& so : sigs) {
                if (so.j["kind"].str() != "signal" || so.group != order[gi]) continue;
                if (!have) { h0 = so.heading; have = true; }
                so.j["phase"] = std::fabs(std::cos(so.heading - h0)) > std::cos(deg2rad(45)) ? 0 : 1;
                so.j["group"] = order[gi];
                cen += so.pos; ++n;
            }
            if (n) cen = cen / n;
            Json g = Json::object();
            g["id"] = order[gi]; g["x"] = r3(cen.x); g["y"] = r3(cen.y); g["phases"] = 2;
            g["green_s"] = green; g["amber_s"] = amber; g["all_red_s"] = allRed;
            g["offset_s"] = r3(std::fmod(gi * 11.0, 2 * (green + amber + allRed)));
            groupsJ.push(g);
        }
        for (auto& so : sigs) controls.push(so.j);
    }
    Json lj = Json::array();
    for (auto& l : lanes) {
        Json o = Json::object();
        o["id"] = l.id; o["road"] = l.road; o["lane"] = l.lane;
        o["width"] = r3(l.n ? l.widthSum / l.n : 3.5);
        o["speed_limit_kph"] = r3(l.speed);
        Json pts = Json::array();
        for (auto& p : l.pts) { Json q = Json::array(); q.push(r3(p.x)); q.push(r3(p.y)); q.push(r3(p.z - zoff)); pts.push(q); }
        o["points"] = pts;
        lj.push(o);
    }
    map["lanes"] = lj;
    if (controls.size() > 0) { map["controls"] = controls; map["signal_groups"] = groupsJ; }
    minx -= opt.margin; miny -= opt.margin; maxx += opt.margin; maxy += opt.margin;
    Json b = Json::array(); b.push(r3(minx)); b.push(r3(miny)); b.push(r3(maxx)); b.push(r3(maxy));
    map["bounds"] = b;
    map["extent"] = r3(std::max(std::max(std::fabs(minx), std::fabs(maxx)), std::max(std::fabs(miny), std::fabs(maxy))));
    // Open ground away from roads sits at the median road height (flat imports: 0).
    std::vector<double> zs;
    for (auto& st : strips) for (auto& p : st.pts) zs.push_back(p[2] - zoff);
    std::nth_element(zs.begin(), zs.begin() + static_cast<std::ptrdiff_t>(zs.size() / 2), zs.end());
    map["ground_height"] = r3(zs[zs.size() / 2]);
    Json geo = Json::object();
    geo["geo_reference"] = net.geoReference;
    geo["elevation_offset_m"] = r3(zoff);
    geo["note"] = "World X/Y are metres in the projection above (X east, Y north). Add elevation_offset_m to z for height above the vertical datum.";
    map["geo"] = geo;
    return map;
}

Json loadRoadDefaults(const std::string& dataDir) {
    if (!dataDir.empty()) {
        std::string p = dataDir + "/roads/nigeria_defaults.json";
        std::ifstream f(p);
        if (f) return Json::loadFile(p);
    }
    return Json::object();
}

Json loadMapFile(const std::string& path, const std::string& dataDir) {
    if (endsWith(path, ".xodr")) {
        RoadImportOptions o; o.defaults = loadRoadDefaults(dataDir);
        return roadNetworkToMap(odr::loadFile(path), o);
    }
    if (endsWith(path, ".osm")) {
        auto root = loadXmlFile(path);
        OsmImportOptions oo; oo.defaults = loadRoadDefaults(dataDir);
        RoadImportOptions o; o.defaults = oo.defaults;
        return roadNetworkToMap(osmToOpenDrive(*root, oo), o);
    }
    return Json::loadFile(path);
}

// ---------------------------------------------------------------------------------------------
// Routing over lane centrelines.

namespace {

struct RLane {
    std::string id;
    std::vector<Vec3> pts;
    std::vector<double> acc;  // cumulative length
    double width = 3.5, speed = 50;
    double length() const { return acc.empty() ? 0 : acc.back(); }
    double headingAt(std::size_t seg) const {
        const Vec3& a = pts[seg]; const Vec3& b = pts[seg + 1];
        return std::atan2(b.y - a.y, b.x - a.x);
    }
    double startHeading() const { return headingAt(0); }
    double endHeading() const { return headingAt(pts.size() - 2); }
    // project: returns lateral distance (abs) and along
    double project(const Vec3& p, double& along) const {
        double best = 1e300;
        for (std::size_t i = 1; i < pts.size(); ++i) {
            Vec3 a = pts[i - 1], b = pts[i];
            double dx = b.x - a.x, dy = b.y - a.y, l2 = dx * dx + dy * dy;
            if (l2 < 1e-12) continue;
            double u = clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / l2, 0.0, 1.0);
            double qx = a.x + u * dx - p.x, qy = a.y + u * dy - p.y, d = std::sqrt(qx * qx + qy * qy);
            if (d < best) { best = d; along = acc[i - 1] + u * std::sqrt(l2); }
        }
        return best;
    }
    void appendRange(double a0, double a1, std::vector<Vec3>& out) const {
        auto at = [&](double s) {
            s = clamp(s, 0.0, length());
            auto it = std::upper_bound(acc.begin(), acc.end(), s);
            std::size_t i = static_cast<std::size_t>(std::max<std::ptrdiff_t>(1, it - acc.begin()));
            if (i >= pts.size()) i = pts.size() - 1;
            double seg = acc[i] - acc[i - 1];
            double f = seg > 1e-9 ? (s - acc[i - 1]) / seg : 0;
            return pts[i - 1] + (pts[i] - pts[i - 1]) * f;
        };
        out.push_back(at(a0));
        for (std::size_t i = 0; i < pts.size(); ++i) if (acc[i] > a0 + 1e-6 && acc[i] < a1 - 1e-6) out.push_back(pts[i]);
        out.push_back(at(a1));
    }
};

struct Cand { int lane; double along; double dist; };

std::vector<Cand> candidates(const std::vector<RLane>& L, const Vec3& p) {
    std::vector<Cand> c; Cand nearest{-1, 0, 1e300};
    for (std::size_t i = 0; i < L.size(); ++i) {
        double al = 0, d = L[i].project(p, al);
        if (d <= L[i].width / 2 + 0.5) c.push_back({static_cast<int>(i), al, d});
        if (d < nearest.dist) nearest = {static_cast<int>(i), al, d};
    }
    if (c.empty() && nearest.lane >= 0 && nearest.dist < 15) c.push_back(nearest);
    return c;
}

}  // namespace

RoutePlan planRoute(const Json& map, const std::vector<Vec3>& waypoints, double joinTolerance) {
    RoutePlan plan;
    std::vector<RLane> L;
    for (auto& lj : map["lanes"].items()) {
        RLane l; l.id = lj.get("id", "lane"); l.width = lj.get("width", 3.5); l.speed = lj.get("speed_limit_kph", 50.0);
        for (auto& p : lj["points"].items()) {
            Vec3 v{p[0].num(), p[1].num(), p[2].num()};
            if (!l.pts.empty() && (v - l.pts.back()).length() < 1e-3) continue;
            l.pts.push_back(v);
        }
        if (l.pts.size() < 2) continue;
        l.acc.assign(l.pts.size(), 0);
        for (std::size_t i = 1; i < l.pts.size(); ++i) {
            Vec3 d = l.pts[i] - l.pts[i - 1]; d.z = 0;
            l.acc[i] = l.acc[i - 1] + d.length();
        }
        L.push_back(std::move(l));
    }
    if (L.empty()) { plan.error = "map has no lanes"; return plan; }
    if (waypoints.size() < 2) { plan.error = "need at least a start and an end point"; return plan; }

    // successor graph
    std::vector<std::vector<std::pair<int, double>>> succ(L.size());
    for (std::size_t i = 0; i < L.size(); ++i) {
        Vec3 e = L[i].pts.back(); double he = L[i].endHeading();
        for (std::size_t j = 0; j < L.size(); ++j) {
            if (i == j) continue;
            Vec3 d = L[j].pts.front() - e; d.z = 0;
            double dist = d.length();
            if (dist > joinTolerance) continue;
            double turn = std::fabs(wrapAngle(L[j].startHeading() - he));
            if (turn > deg2rad(120)) continue;
            succ[i].push_back({static_cast<int>(j), dist + 3.0 * turn});
        }
    }

    int curLane = -1; double curAlong = 0;
    struct Piece { const RLane* lane; double a0, a1; };
    std::vector<Piece> pieces;
    for (std::size_t w = 0; w + 1 < waypoints.size(); ++w) {
        std::vector<Cand> A;
        if (curLane >= 0) A.push_back({curLane, curAlong, 0});
        else A = candidates(L, waypoints[w]);
        std::vector<Cand> B = candidates(L, waypoints[w + 1]);
        if (A.empty()) { plan.error = "waypoint " + std::to_string(w) + " is not on a lane"; return plan; }
        if (B.empty()) { plan.error = "waypoint " + std::to_string(w + 1) + " is not on a lane"; return plan; }
        // Dijkstra: dist[lane] = cost to reach the START of that lane.
        const double INF = std::numeric_limits<double>::max();
        std::vector<double> dist(L.size(), INF);
        std::vector<int> prev(L.size(), -1), srcOf(L.size(), -1);
        using QE = std::pair<double, int>;
        std::priority_queue<QE, std::vector<QE>, std::greater<QE>> pq;
        double bestDirect = INF; int bestDirectA = -1, bestDirectB = -1;
        for (std::size_t ai = 0; ai < A.size(); ++ai) {
            const Cand& a = A[ai];
            for (std::size_t bi = 0; bi < B.size(); ++bi)
                if (B[bi].lane == a.lane && B[bi].along > a.along && B[bi].along - a.along < bestDirect) {
                    bestDirect = B[bi].along - a.along; bestDirectA = static_cast<int>(ai); bestDirectB = static_cast<int>(bi);
                }
            double rem = L[static_cast<std::size_t>(a.lane)].length() - a.along;
            for (auto& s : succ[static_cast<std::size_t>(a.lane)]) {
                double c = rem + s.second;
                auto j = static_cast<std::size_t>(s.first);
                if (c < dist[j]) { dist[j] = c; prev[j] = -1; srcOf[j] = static_cast<int>(ai); pq.push({c, s.first}); }
            }
        }
        while (!pq.empty()) {
            auto [c, u] = pq.top(); pq.pop();
            auto uu = static_cast<std::size_t>(u);
            if (c > dist[uu]) continue;
            for (auto& s : succ[uu]) {
                double nc = c + L[uu].length() + s.second;
                auto j = static_cast<std::size_t>(s.first);
                if (nc < dist[j]) { dist[j] = nc; prev[j] = u; srcOf[j] = srcOf[uu]; pq.push({nc, s.first}); }
            }
        }
        double best = bestDirect; int bestB = bestDirectB; bool viaGraph = false;
        for (std::size_t bi = 0; bi < B.size(); ++bi) {
            auto j = static_cast<std::size_t>(B[bi].lane);
            if (dist[j] < INF && dist[j] + B[bi].along < best) { best = dist[j] + B[bi].along; bestB = static_cast<int>(bi); viaGraph = true; }
        }
        if (bestB < 0) { plan.error = "no connected route between waypoint " + std::to_string(w) + " and " + std::to_string(w + 1); return plan; }
        const Cand& b = B[static_cast<std::size_t>(bestB)];
        auto addPiece = [&](const RLane& l, double a0, double a1) {
            if (!pieces.empty() && pieces.back().lane == &l && std::fabs(pieces.back().a1 - a0) < 1e-6) { pieces.back().a1 = a1; return; }
            pieces.push_back({&l, a0, a1});
            if (plan.laneIds.empty() || plan.laneIds.back() != l.id) plan.laneIds.push_back(l.id);
        };
        if (!viaGraph) {
            const Cand& a = A[static_cast<std::size_t>(bestDirectA)];
            addPiece(L[static_cast<std::size_t>(a.lane)], a.along, b.along);
        } else {
            std::vector<int> chain;
            for (int u = b.lane; u >= 0; u = prev[static_cast<std::size_t>(u)]) chain.push_back(u);
            std::reverse(chain.begin(), chain.end());
            const Cand& a = A[static_cast<std::size_t>(srcOf[static_cast<std::size_t>(b.lane)])];
            const RLane& la = L[static_cast<std::size_t>(a.lane)];
            addPiece(la, a.along, la.length());
            for (std::size_t k = 0; k < chain.size(); ++k) {
                const RLane& l = L[static_cast<std::size_t>(chain[k])];
                addPiece(l, 0, k + 1 == chain.size() ? b.along : l.length());
            }
        }
        curLane = b.lane; curAlong = b.along;
    }
    // Assemble the path. Where consecutive lanes meet at an angle or with a gap (junctions), cut
    // back both lanes and join them with a smooth curve, so the path is drivable.
    std::size_t np = pieces.size();
    std::vector<double> cutS(np, 0.0), cutE(np, 0.0);
    std::vector<bool> curve(np, false);  // curve between piece i and i+1
    auto pointAt = [](const RLane& l, double s) { std::vector<Vec3> o; l.appendRange(s, s, o); return o.front(); };
    auto headingAt = [&](const RLane& l, double s) {
        double e = 0.5; Vec3 a = pointAt(l, std::max(0.0, s - e)), b = pointAt(l, std::min(l.length(), s + e));
        return std::atan2(b.y - a.y, b.x - a.x);
    };
    for (std::size_t i = 0; i + 1 < np; ++i) {
        const Piece& P = pieces[i]; const Piece& Q = pieces[i + 1];
        Vec3 pe = pointAt(*P.lane, P.a1), qs = pointAt(*Q.lane, Q.a0);
        double turn = std::fabs(wrapAngle(headingAt(*Q.lane, Q.a0) - headingAt(*P.lane, P.a1)));
        double gap = std::hypot(qs.x - pe.x, qs.y - pe.y);
        if (turn < deg2rad(5) && gap < 0.5) continue;
        double trim = std::min(12.0, 1.0 + gap + 9.0 * turn / (kPi / 2));
        double availP = (P.a1 - P.a0) - cutS[i], availQ = Q.a1 - Q.a0;
        cutE[i] = std::min(trim, 0.45 * std::max(0.0, availP));
        cutS[i + 1] = std::min(trim, 0.45 * std::max(0.0, availQ));
        curve[i] = true;
    }
    std::vector<Vec3> path;
    auto push = [&](const Vec3& p) { if (path.empty() || std::hypot(p.x - path.back().x, p.y - path.back().y) > 0.3) path.push_back(p); };
    for (std::size_t i = 0; i < np; ++i) {
        const Piece& P = pieces[i];
        std::vector<Vec3> seg;
        P.lane->appendRange(P.a0 + cutS[i], P.a1 - cutE[i], seg);
        for (auto& p : seg) push(p);
        if (i + 1 < np && curve[i]) {
            const Piece& Q = pieces[i + 1];
            Vec3 a = pointAt(*P.lane, P.a1 - cutE[i]), b = pointAt(*Q.lane, Q.a0 + cutS[i + 1]);
            double ha = headingAt(*P.lane, P.a1 - cutE[i]), hb = headingAt(*Q.lane, Q.a0 + cutS[i + 1]);
            // cubic Bezier with tangents along both lanes
            double k = 0.4 * std::hypot(b.x - a.x, b.y - a.y);
            Vec3 c1{a.x + k * std::cos(ha), a.y + k * std::sin(ha), a.z}, c2{b.x - k * std::cos(hb), b.y - k * std::sin(hb), b.z};
            const int n = 10;
            for (int j = 1; j < n; ++j) {
                double t = static_cast<double>(j) / n, u = 1 - t;
                push(a * (u * u * u) + c1 * (3 * u * u * t) + c2 * (3 * u * t * t) + b * (t * t * t));
            }
        }
    }
    if (path.size() < 2) { plan.error = "route is too short"; return plan; }
    plan.ok = true;
    plan.path = path;
    for (std::size_t i = 1; i < path.size(); ++i) { Vec3 d = path[i] - path[i - 1]; d.z = 0; plan.length += d.length(); }
    plan.startHeading = std::atan2(path[1].y - path[0].y, path[1].x - path[0].x);
    std::size_t n = path.size();
    plan.endHeading = std::atan2(path[n - 1].y - path[n - 2].y, path[n - 1].x - path[n - 2].x);
    plan.minSpeedKph = 1e9; plan.maxSpeedKph = 0;
    for (auto& id : plan.laneIds)
        for (auto& l : L) if (l.id == id) { plan.minSpeedKph = std::min(plan.minSpeedKph, l.speed); plan.maxSpeedKph = std::max(plan.maxSpeedKph, l.speed); }
    return plan;
}

Json makeRouteLesson(const RoutePlan& plan, const std::string& id, const std::string& title,
                     const std::string& mapRel, const std::string& vehicleRel, double cruiseKph) {
    if (!plan.ok) throw std::runtime_error("makeRouteLesson: " + plan.error);
    double cruise = cruiseKph > 0 ? cruiseKph : clamp(0.7 * plan.minSpeedKph, 20.0, 50.0);
    auto pt = [](const Vec3& p) { Json a = Json::array(); a.push(r3(p.x)); a.push(r3(p.y)); return a; };
    Json L = Json::object();
    L["id"] = id;
    L["title"] = title;
    L["level"] = "intermediate";
    char desc[256];
    std::snprintf(desc, sizeof desc, "Drive the %.1f km route on imported real roads: keep to your lane on the right-hand side, obey the posted limits (%.0f-%.0f km/h), and stop in the finish box with the handbrake applied.",
                  plan.length / 1000.0, plan.minSpeedKph, plan.maxSpeedKph);
    L["description"] = desc;
    L["map"] = mapRel;
    L["vehicle"] = vehicleRel;
    Json start = Json::object();
    start["position"] = pt(plan.path.front());
    start["heading_deg"] = r3(rad2deg(plan.startHeading));
    start["engine_running"] = false;
    L["start"] = start;
    L["time_limit_s"] = std::round(plan.length / (cruise / 3.6) * 2.0 + 180.0);
    L["pass_mark"] = 70.0;
    Json rules = Json::parse(R"([
      { "type": "procedure", "name": "move_off_procedure", "steps": ["seatbelt", "mirror_check", "signal", "handbrake_release"], "penalty": 5, "window_s": 8 },
      { "type": "speed_limit", "name": "posted_speed_limits", "use_lane_limits": true, "kph": 50, "tolerance_kph": 3, "penalty": 5, "critical_margin_kph": 40 },
      { "type": "lane_keeping", "name": "lane_position", "penalty": 3, "tolerance": 0.3, "min_duration_s": 1.0, "ignore_lane_ends_m": 12 },
      { "type": "wrong_way", "name": "keep_right", "penalty": 20, "critical": true },
      { "type": "stall", "name": "stall", "penalty": 5 },
      { "type": "gear_grind", "name": "gear_selection", "penalty": 2 },
      { "type": "harsh_braking", "name": "smooth_braking", "max_decel_g": 0.45, "penalty": 3 },
      { "type": "collision", "name": "collision", "penalty_cone": 5, "penalty_collision": 30, "critical_collision": true }
    ])");
    L["rules"] = rules;
    Vec3 end = plan.path.back();
    Json fin = Json::object();
    Vec3 c{end.x - 3.0 * std::cos(plan.endHeading), end.y - 3.0 * std::sin(plan.endHeading), 0};
    fin["center"] = pt(c);
    fin["length"] = 16.0; fin["width"] = 4.0;
    fin["heading_deg"] = r3(rad2deg(plan.endHeading));
    fin["handbrake"] = true;
    L["finish"] = fin;
    Json leg = Json::object();
    Json path = Json::array();
    for (auto& p : plan.path) path.push(pt(p));
    leg["path"] = path;
    leg["cruise_kph"] = r3(cruise);
    leg["corner_lat_accel"] = 1.5;  // reference driver slows for junction turns and bends
    Json legs = Json::array(); legs.push(leg);
    L["autodriver"] = legs;
    Json lanes = Json::array(); for (auto& s : plan.laneIds) lanes.push(s);
    L["route_lanes"] = lanes;
    L["route_length_m"] = r3(plan.length);
    return L;
}

}  // namespace ids
