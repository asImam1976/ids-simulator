// IDS Engine - OpenStreetMap -> OpenDRIVE conversion, transverse Mercator projection, SRTM heights.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <set>
#include <stdexcept>
#include <unordered_map>
#include "ids/roadnet.h"

namespace ids {

// ---------------------------------------------------------------------------------------------
// Transverse Mercator on WGS84 using Krueger's series (4th order, sub-millimetre near the origin).
namespace {
struct TmConst {
    double A, alpha[4], beta[4], delta[4], e;
    TmConst() {
        const double a = 6378137.0, f = 1.0 / 298.257223563;
        double n = f / (2 - f), n2 = n * n, n3 = n2 * n, n4 = n3 * n;
        A = a / (1 + n) * (1 + n2 / 4 + n4 / 64);
        alpha[0] = n / 2 - 2 * n2 / 3 + 5 * n3 / 16 + 41 * n4 / 180;
        alpha[1] = 13 * n2 / 48 - 3 * n3 / 5 + 557 * n4 / 1440;
        alpha[2] = 61 * n3 / 240 - 103 * n4 / 140;
        alpha[3] = 49561 * n4 / 161280;
        beta[0] = n / 2 - 2 * n2 / 3 + 37 * n3 / 96 - n4 / 360;
        beta[1] = n2 / 48 + n3 / 15 - 437 * n4 / 1440;
        beta[2] = 17 * n3 / 480 - 37 * n4 / 840;
        beta[3] = 4397 * n4 / 161280;
        delta[0] = 2 * n - 2 * n2 / 3 - 2 * n3 + 116 * n4 / 45;
        delta[1] = 7 * n2 / 3 - 8 * n3 / 5 - 227 * n4 / 45;
        delta[2] = 56 * n3 / 15 - 136 * n4 / 35;
        delta[3] = 4279 * n4 / 630;
        e = std::sqrt(f * (2 - f));
    }
};
const TmConst& tmc() { static const TmConst c; return c; }

void tmRaw(double lat, double dlon, double& E, double& N) {
    const TmConst& c = tmc();
    double phi = deg2rad(lat), lam = deg2rad(dlon);
    double t = std::sinh(std::atanh(std::sin(phi)) - c.e * std::atanh(c.e * std::sin(phi)));
    double xi = std::atan2(t, std::cos(lam)), eta = std::atanh(std::sin(lam) / std::sqrt(1 + t * t));
    double X = xi, Y = eta;
    for (int j = 1; j <= 4; ++j) {
        X += c.alpha[j - 1] * std::sin(2 * j * xi) * std::cosh(2 * j * eta);
        Y += c.alpha[j - 1] * std::cos(2 * j * xi) * std::sinh(2 * j * eta);
    }
    E = c.A * Y; N = c.A * X;
}
}  // namespace

void tmForward(double lat0, double lon0, double lat, double lon, double& x, double& y) {
    double e0, n0; tmRaw(lat0, 0, e0, n0);
    tmRaw(lat, lon - lon0, x, y);
    y -= n0;
}

void tmInverse(double lat0, double lon0, double x, double y, double& lat, double& lon) {
    const TmConst& c = tmc();
    double e0, n0; tmRaw(lat0, 0, e0, n0);
    double xi = (y + n0) / c.A, eta = x / c.A;
    double xp = xi, ep = eta;
    for (int j = 1; j <= 4; ++j) {
        xp -= c.beta[j - 1] * std::sin(2 * j * xi) * std::cosh(2 * j * eta);
        ep -= c.beta[j - 1] * std::cos(2 * j * xi) * std::sinh(2 * j * eta);
    }
    double chi = std::asin(std::sin(xp) / std::cosh(ep));
    double phi = chi;
    for (int j = 1; j <= 4; ++j) phi += c.delta[j - 1] * std::sin(2 * j * chi);
    lat = rad2deg(phi);
    lon = lon0 + rad2deg(std::atan2(std::sinh(ep), std::cos(xp)));
}

// ---------------------------------------------------------------------------------------------
bool SrtmElevation::addTile(const std::string& path, std::string* err) {
    std::size_t slash = path.find_last_of("/\\");
    std::string base = path.substr(slash == std::string::npos ? 0 : slash + 1);
    if (base.size() < 7) { if (err) *err = "bad SRTM file name " + base; return false; }
    char ns = static_cast<char>(std::toupper(static_cast<unsigned char>(base[0])));
    char ew = static_cast<char>(std::toupper(static_cast<unsigned char>(base[3])));
    if ((ns != 'N' && ns != 'S') || (ew != 'E' && ew != 'W')) { if (err) *err = "SRTM name must look like N10E007.hgt"; return false; }
    Tile t;
    t.lat0 = std::atoi(base.substr(1, 2).c_str()) * (ns == 'S' ? -1 : 1);
    t.lon0 = std::atoi(base.substr(4, 3).c_str()) * (ew == 'W' ? -1 : 1);
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) { if (err) *err = "cannot open " + path; return false; }
    std::streamoff sz = f.tellg();
    if (sz == 3601LL * 3601 * 2) t.n = 3601;
    else if (sz == 1201LL * 1201 * 2) t.n = 1201;
    else { if (err) *err = "unexpected SRTM size for " + path; return false; }
    f.seekg(0);
    std::vector<unsigned char> raw(static_cast<std::size_t>(sz));
    f.read(reinterpret_cast<char*>(raw.data()), sz);
    t.h.resize(static_cast<std::size_t>(t.n) * static_cast<std::size_t>(t.n));
    for (std::size_t i = 0; i < t.h.size(); ++i) t.h[i] = static_cast<short>((raw[2 * i] << 8) | raw[2 * i + 1]);
    tiles_.push_back(std::move(t));
    return true;
}

bool SrtmElevation::sample(double lat, double lon, double& h) const {
    for (auto& t : tiles_) {
        if (lat < t.lat0 || lat > t.lat0 + 1 || lon < t.lon0 || lon > t.lon0 + 1) continue;
        double r = (t.lat0 + 1 - lat) * (t.n - 1), c = (lon - t.lon0) * (t.n - 1);
        int r0 = std::min(t.n - 2, static_cast<int>(r)), c0 = std::min(t.n - 2, static_cast<int>(c));
        double fr = r - r0, fc = c - c0, sum = 0, wsum = 0;
        for (int dr = 0; dr < 2; ++dr)
            for (int dc = 0; dc < 2; ++dc) {
                short v = t.h[static_cast<std::size_t>(r0 + dr) * static_cast<std::size_t>(t.n) + static_cast<std::size_t>(c0 + dc)];
                if (v == -32768) continue;
                double w = (dr ? fr : 1 - fr) * (dc ? fc : 1 - fc);
                sum += w * v; wsum += w;
            }
        if (wsum < 1e-9) return false;
        h = sum / wsum;
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------------------------------
namespace {

struct ClassDef {
    double laneWidth = 3.0, shoulder = 0, fillet = 15, speed = 50;
    int lanesEachWay = 1;
    bool oneway = false;
    std::string roadType = "town", surface = "asphalt", shoulderSurface = "gravel";
};

ClassDef builtinClass(const std::string& hw) {
    ClassDef c;
    std::string base = hw;
    if (base.size() > 5 && base.compare(base.size() - 5, 5, "_link") == 0) base = base.substr(0, base.size() - 5);
    if (base == "motorway") { c.laneWidth = 3.65; c.lanesEachWay = 2; c.oneway = true; c.speed = 100; c.roadType = "motorway"; c.shoulder = 2.5; c.fillet = 150; }
    else if (base == "trunk") { c.laneWidth = 3.65; c.speed = 80; c.roadType = "rural"; c.shoulder = 1.5; c.fillet = 100; }
    else if (base == "primary") { c.laneWidth = 3.65; c.speed = 80; c.roadType = "rural"; c.shoulder = 1.0; c.fillet = 60; }
    else if (base == "secondary") { c.laneWidth = 3.5; c.speed = 80; c.roadType = "rural"; c.shoulder = 0.75; c.fillet = 40; }
    else if (base == "tertiary") { c.laneWidth = 3.25; c.speed = 50; c.roadType = "town"; c.fillet = 25; }
    else if (base == "track") { c.laneWidth = 2.5; c.speed = 30; c.roadType = "rural"; c.surface = "dirt"; c.fillet = 15; }
    else if (base == "service") { c.laneWidth = 2.75; c.speed = 30; c.fillet = 8; }
    else if (base == "living_street") { c.laneWidth = 2.75; c.speed = 20; c.fillet = 8; }
    else { c.laneWidth = 3.0; c.speed = 50; c.fillet = 12; }  // residential, unclassified, road
    if (hw != base) { c.oneway = base == "motorway"; c.fillet = std::min(c.fillet, 40.0); c.shoulder = std::min(c.shoulder, 1.0); }
    return c;
}

ClassDef classFor(const std::string& hw, const Json& defaults) {
    ClassDef c = builtinClass(hw);
    const Json& t = defaults["osm_classes"][hw];
    if (t.isObject()) {
        c.laneWidth = t.get("lane_width_m", c.laneWidth);
        c.shoulder = t.get("shoulder_m", c.shoulder);
        c.fillet = t.get("corner_radius_m", c.fillet);
        c.speed = t.get("speed_kph", c.speed);
        c.lanesEachWay = static_cast<int>(t.get("lanes_each_way", static_cast<double>(c.lanesEachWay)));
        c.oneway = t.getBool("oneway", c.oneway);
        c.roadType = t.get("road_type", c.roadType.c_str());
        c.surface = t.get("surface", c.surface.c_str());
        c.shoulderSurface = t.get("shoulder_surface", c.shoulderSurface.c_str());
    }
    return c;
}

std::string mapSurface(const std::string& tag, const Json& defaults, const std::string& def) {
    if (tag.empty()) return def;
    const Json& m = defaults["osm_surface"];
    if (m.has(tag)) return m[tag].str(def);
    if (tag == "asphalt" || tag == "paved" || tag == "chipseal") return "asphalt";
    if (tag.rfind("concrete", 0) == 0 || tag == "paving_stones" || tag == "sett" || tag == "cobblestone") return "concrete";
    if (tag == "gravel" || tag == "fine_gravel" || tag == "compacted" || tag == "pebblestone" || tag == "unpaved") return "gravel";
    if (tag == "dirt" || tag == "earth" || tag == "ground" || tag == "laterite" || tag == "sand" || tag == "clay") return "dirt";
    if (tag == "mud") return "mud";
    if (tag == "grass") return "grass";
    return def;
}

double parseSpeed(const std::string& v) {
    if (v.empty()) return 0;
    char* end = nullptr;
    double n = std::strtod(v.c_str(), &end);
    if (end == v.c_str() || n <= 0) return 0;
    if (v.find("mph") != std::string::npos) n *= 1.609344;
    return std::min(n, 200.0);  // IDS supports posted limits up to 200 km/h
}

int parseInt(const std::string& v, int def) {
    if (v.empty()) return def;
    char* end = nullptr;
    long n = std::strtol(v.c_str(), &end, 10);
    return end == v.c_str() || n <= 0 ? def : static_cast<int>(n);
}

bool includedClass(const std::string& hw, const OsmImportOptions& o, const Json& defaults) {
    if (defaults["osm_classes"].has(hw)) return defaults["osm_classes"][hw].getBool("import", true);
    static const std::set<std::string> roads = {"motorway", "trunk", "primary", "secondary", "tertiary", "unclassified", "residential",
                                                "living_street", "road", "motorway_link", "trunk_link", "primary_link",
                                                "secondary_link", "tertiary_link"};
    if (roads.count(hw)) return true;
    if (hw == "track") return o.includeTracks;
    if (hw == "service") return o.includeService;
    return false;
}

// Reference-line geometry for a polyline: straight lines joined by circular arcs (fillets).
std::vector<odr::Geometry> filletPolyline(const std::vector<Vec3>& P, double radius, double& total) {
    std::size_t n = P.size();
    std::vector<double> len(n - 1), hd(n - 1);
    for (std::size_t i = 0; i + 1 < n; ++i) { Vec3 d = P[i + 1] - P[i]; len[i] = std::hypot(d.x, d.y); hd[i] = std::atan2(d.y, d.x); }
    std::vector<double> T(n, 0.0), th(n, 0.0);
    for (std::size_t i = 1; i + 1 < n; ++i) {
        double turn = wrapAngle(hd[i] - hd[i - 1]);
        turn = clamp(turn, -deg2rad(170), deg2rad(170));
        if (std::fabs(turn) < 1e-4) continue;
        th[i] = turn;
        double t = radius * std::tan(std::fabs(turn) / 2);
        T[i] = std::min(t, 0.5 * std::min(len[i - 1], len[i]));
    }
    std::vector<odr::Geometry> g;
    double s = 0;
    double x = P[0].x, y = P[0].y;
    for (std::size_t i = 0; i + 1 < n; ++i) {
        double L = std::max(0.0, len[i] - T[i] - T[i + 1]);
        if (L > 1e-6) {
            odr::Geometry ln; ln.kind = odr::Geometry::Kind::Line; ln.s = s; ln.x = x; ln.y = y; ln.hdg = hd[i]; ln.length = L;
            g.push_back(ln);
            s += L; x += L * std::cos(hd[i]); y += L * std::sin(hd[i]);
        }
        std::size_t v = i + 1;
        if (v + 1 < n && T[v] > 1e-6) {
            double R = T[v] / std::tan(std::fabs(th[v]) / 2);
            odr::Geometry a; a.kind = odr::Geometry::Kind::Arc; a.s = s; a.x = x; a.y = y; a.hdg = hd[i];
            a.curvature = (th[v] > 0 ? 1 : -1) / R; a.length = R * std::fabs(th[v]);
            double ex, ey, eh; a.pose(a.length, ex, ey, eh);
            g.push_back(a);
            s += a.length; x = ex; y = ey;
        }
    }
    total = s;
    return g;
}

}  // namespace

odr::Network osmToOpenDrive(const XmlNode& root, const OsmImportOptions& opt) {
    if (root.name != "osm") throw std::runtime_error("not an OpenStreetMap XML document (root <" + root.name + ">)");
    const Json& D = opt.defaults;
    struct Node { double lat, lon; };
    std::unordered_map<long long, Node> nodes;
    for (auto* n : root.all("node")) nodes[n->integer("id")] = {n->num("lat"), n->num("lon")};

    struct Way { long long id; std::vector<long long> nd; std::map<std::string, std::string> tags; };
    std::vector<Way> ways;
    for (auto* w : root.all("way")) {
        Way wy; wy.id = w->integer("id");
        for (auto* t : w->all("tag")) wy.tags[t->attr("k")] = t->attr("v");
        auto hw = wy.tags.find("highway");
        if (hw == wy.tags.end() || !includedClass(hw->second, opt, D)) continue;
        if (wy.tags.count("area") && wy.tags["area"] == "yes") continue;
        for (auto* nd : w->all("nd")) { long long r = nd->integer("ref"); if (nodes.count(r)) wy.nd.push_back(r); }
        if (wy.nd.size() >= 2) ways.push_back(std::move(wy));
    }
    if (ways.empty()) throw std::runtime_error("no drivable highway ways found in the OSM data");

    double lat0 = opt.originLat, lon0 = opt.originLon;
    if (!opt.hasOrigin) {
        if (auto* b = root.child("bounds")) { lat0 = 0.5 * (b->num("minlat") + b->num("maxlat")); lon0 = 0.5 * (b->num("minlon") + b->num("maxlon")); }
        else {
            double a = 1e9, bb = -1e9, c = 1e9, d = -1e9;
            for (auto& w : ways) for (auto r : w.nd) { auto& nn = nodes[r]; a = std::min(a, nn.lat); bb = std::max(bb, nn.lat); c = std::min(c, nn.lon); d = std::max(d, nn.lon); }
            lat0 = 0.5 * (a + bb); lon0 = 0.5 * (c + d);
        }
    }
    std::map<long long, int> use;
    for (auto& w : ways) for (std::size_t i = 0; i < w.nd.size(); ++i) use[w.nd[i]] += (i == 0 || i + 1 == w.nd.size()) ? 2 : 1;

    SrtmElevation srtm;
    for (auto& f : opt.srtmFiles) { std::string err; if (!srtm.addTile(f, &err)) throw std::runtime_error(err); }

    // SRTM is a surface model with ~30 m cells and several metres of noise (trees, roofs). Roads are
    // sampled from a 2D box-filtered height field (window opt.elevationSmooth), so roads meeting at a
    // junction get identical heights and spurious steep grades are removed.
    auto smoothedHeight = [&](double lat, double lon, double& h) {
        const int K = 3;  // (2K+1)^2 samples
        double half = 0.5 * opt.elevationSmooth, sum = 0; int n = 0;
        double mPerDegLat = 110574.0, mPerDegLon = 111320.0 * std::cos(deg2rad(lat));
        for (int i = -K; i <= K; ++i)
            for (int j = -K; j <= K; ++j) {
                double v;
                if (srtm.sample(lat + half * i / K / mPerDegLat, lon + half * j / K / mPerDegLon, v)) { sum += v; ++n; }
            }
        if (!n) return false;
        h = sum / n; return true;
    };

    odr::Network net;
    net.name = "OpenStreetMap import";
    net.source = "OpenStreetMap";
    net.attribution = "Road data (c) OpenStreetMap contributors, available under the Open Database Licence (ODbL) 1.0: https://www.openstreetmap.org/copyright";
    if (!srtm.empty()) net.attribution += ". Elevation: NASA SRTM (public domain).";
    char geo[256];
    std::snprintf(geo, sizeof geo, "+proj=tmerc +lat_0=%.9f +lon_0=%.9f +k=1 +x_0=0 +y_0=0 +ellps=WGS84 +datum=WGS84 +units=m +no_defs", lat0, lon0);
    net.geoReference = geo;

    for (auto& w : ways) {
        const std::string hw = w.tags["highway"];
        ClassDef cd = classFor(hw, D);
        auto tag = [&](const char* k) { auto it = w.tags.find(k); return it == w.tags.end() ? std::string() : it->second; };
        std::string ow = tag("oneway");
        bool oneway = cd.oneway, reverse = false;
        if (ow == "yes" || ow == "1" || ow == "true") oneway = true;
        else if (ow == "-1" || ow == "reverse") { oneway = true; reverse = true; }
        else if (ow == "no" || ow == "false" || ow == "0") oneway = false;
        if (tag("junction") == "roundabout" || tag("junction") == "circular") oneway = ow != "no";
        int total = parseInt(tag("lanes"), 0);
        int nF, nB;
        if (oneway) { nF = total > 0 ? total : cd.lanesEachWay; nB = 0; }
        else {
            nF = parseInt(tag("lanes:forward"), 0); nB = parseInt(tag("lanes:backward"), 0);
            if (nF == 0 && nB == 0) {
                if (total >= 2) { nF = (total + 1) / 2; nB = total - nF; }
                else { nF = cd.lanesEachWay; nB = cd.lanesEachWay; }
            } else if (nF == 0) nF = std::max(1, total - nB);
            else if (nB == 0) nB = std::max(1, total - nF);
        }
        double laneW = cd.laneWidth;
        double widthTag = std::strtod(tag("width").c_str(), nullptr);
        if (widthTag > 2.0) laneW = clamp(widthTag / (nF + nB), 2.2, 4.0);
        double speed = parseSpeed(tag("maxspeed"));
        if (speed <= 0) speed = cd.speed;
        double speedF = parseSpeed(tag("maxspeed:forward")), speedB = parseSpeed(tag("maxspeed:backward"));
        std::string surf = mapSurface(tag("surface"), D, cd.surface);
        std::string name = tag("name"); if (name.empty()) name = tag("ref");

        std::vector<long long> nd = w.nd;
        if (reverse) std::reverse(nd.begin(), nd.end());
        // split at shared nodes
        std::vector<std::vector<long long>> pieces(1);
        for (std::size_t i = 0; i < nd.size(); ++i) {
            pieces.back().push_back(nd[i]);
            if (i > 0 && i + 1 < nd.size() && use[nd[i]] >= 2) pieces.push_back({nd[i]});
        }
        int k = 0;
        for (auto& pc : pieces) {
            std::vector<Vec3> P;
            for (auto r : pc) {
                double x, y; tmForward(lat0, lon0, nodes[r].lat, nodes[r].lon, x, y);
                Vec3 v{x, y, 0};
                if (!P.empty() && (v - P.back()).length() < 0.1) continue;
                P.push_back(v);
            }
            if (P.size() < 2) continue;
            odr::Road road;
            road.id = "osm" + std::to_string(w.id) + "_" + std::to_string(k++);
            road.name = name;
            road.osmHighway = hw;
            { std::string lt = tag("lit"); road.lit = !lt.empty() && lt != "no" && lt != "disused"; }   // yes, 24/7, automatic, sunset-sunrise, limited
            road.plan = filletPolyline(P, cd.fillet, road.length);
            if (road.length < 0.5) continue;
            odr::TypeRecord tr; tr.type = cd.roadType; tr.speedKph = speed; road.types.push_back(tr);
            if (oneway) { odr::Poly3 lo; lo.a = 0.5 * nF * laneW; road.laneOffset.push_back(lo); }
            odr::LaneSection ls;
            auto mkLane = [&](int id, const std::string& type, double w, const std::string& mat, double kph) {
                odr::Lane l; l.id = id; l.type = type; odr::Poly3 p; p.a = w; l.widths.push_back(p); l.material = mat;
                if (kph > 0) l.speeds.push_back({0, kph});
                return l;
            };
            for (int i = 1; i <= nF; ++i) ls.right.push_back(mkLane(-i, "driving", laneW, surf, speedF > 0 ? speedF : speed));
            for (int i = 1; i <= nB; ++i) ls.left.push_back(mkLane(i, "driving", laneW, surf, speedB > 0 ? speedB : speed));
            if (cd.shoulder > 0.05) {
                std::string ss = surf == "asphalt" || surf == "concrete" ? cd.shoulderSurface : surf;
                ls.right.push_back(mkLane(-(nF + 1), "shoulder", cd.shoulder, ss, 0));
                if (!oneway) ls.left.push_back(mkLane(nB + 1, "shoulder", cd.shoulder, ss, 0));
            }
            road.sections.push_back(std::move(ls));
            if (!srtm.empty()) {
                int ns = std::max(1, static_cast<int>(std::ceil(road.length / opt.elevationStep)));
                std::vector<double> hs(static_cast<std::size_t>(ns + 1), 0.0);
                double last = 0; bool any = false;
                for (int i = 0; i <= ns; ++i) {
                    double s = road.length * i / ns, x, y, h, lat, lon, hv;
                    road.refPose(s, x, y, h);
                    tmInverse(lat0, lon0, x, y, lat, lon);
                    if (smoothedHeight(lat, lon, hv)) { last = hv; any = true; }
                    hs[static_cast<std::size_t>(i)] = last;
                }
                if (any) {
                    std::vector<double> sm = hs;
                    for (std::size_t i = 1; i + 1 < hs.size(); ++i) sm[i] = 0.25 * hs[i - 1] + 0.5 * hs[i] + 0.25 * hs[i + 1];
                    for (int i = 0; i < ns; ++i) {
                        double s0 = road.length * i / ns, s1 = road.length * (i + 1) / ns;
                        odr::Poly3 e; e.s = s0; e.a = sm[static_cast<std::size_t>(i)];
                        e.b = (sm[static_cast<std::size_t>(i + 1)] - e.a) / (s1 - s0);
                        road.elevation.push_back(e);
                    }
                }
            }
            net.roads.push_back(std::move(road));
        }
    }
    // Street lamps (highway=street_lamp nodes) inside the area of the imported roads.
    {
        double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
        for (auto& w : ways)
            for (auto r : w.nd) {
                double x, y; tmForward(lat0, lon0, nodes[r].lat, nodes[r].lon, x, y);
                x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, y); y1 = std::max(y1, y);
            }
        for (auto* n : root.all("node")) {
            bool lamp = false; double h = 8.0;
            for (auto* t : n->all("tag")) {
                if (t->attr("k") == "highway" && t->attr("v") == "street_lamp") lamp = true;
                if (t->attr("k") == "height") { double v = std::strtod(t->attr("v").c_str(), nullptr); if (v > 2 && v < 30) h = v; }
            }
            if (!lamp) continue;
            double x, y; tmForward(lat0, lon0, n->num("lat"), n->num("lon"), x, y);
            if (x < x0 - 100 || x > x1 + 100 || y < y0 - 100 || y > y1 + 100) continue;
            net.streetLamps.push_back({x, y, h});
        }
    }
    // Endpoints of shared nodes keep consistent heights: average road-end elevations per node is a
    // refinement left for later; SRTM sampling at identical points already yields identical values.
    return net;
}

}  // namespace ids
