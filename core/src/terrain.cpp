#include "ids/terrain.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace ids {

static const char* kSurfNames[] = {"asphalt", "concrete", "gravel", "dirt", "grass", "mud", "sand"};

const char* surfaceName(Surface s) { return kSurfNames[static_cast<int>(s)]; }
Surface surfaceFromName(const std::string& n) {
    for (int i = 0; i < static_cast<int>(Surface::Count); ++i) if (n == kSurfNames[i]) return static_cast<Surface>(i);
    return Surface::Asphalt;
}

SurfaceProps surfaceProps(Surface s) {
    switch (s) {
        case Surface::Asphalt:  return {1.00, 0.70, 0.012, 0.000, 0.000};
        case Surface::Concrete: return {1.00, 0.75, 0.011, 0.000, 0.000};
        case Surface::Gravel:   return {0.65, 0.85, 0.030, 0.010, 0.000};
        case Surface::Dirt:     return {0.60, 0.65, 0.040, 0.015, 0.010};
        case Surface::Grass:    return {0.50, 0.70, 0.060, 0.010, 0.010};
        case Surface::Mud:      return {0.35, 0.90, 0.100, 0.020, 0.060};
        // Loose dry sand: modest grip, high rolling resistance from sinkage; wet sand is firmer
        // (muWetScale > 1, and softSoilRolling() halves the sinkage). PROVISIONAL generic values.
        case Surface::Sand:     return {0.55, 1.10, 0.080, 0.012, 0.100};
        default:                return {1.0, 0.7, 0.012, 0.0, 0.0};
    }
}

double softSoilRolling(Surface s, bool wet, double pressureKpa) {
    double k = surfaceProps(s).sinkage;
    if (k <= 0) return 0;
    if (wet) k *= (s == Surface::Sand) ? 0.5 : (s == Surface::Dirt ? 3.0 : 1.3);   // wet sand firms up, wet earth turns soft
    double p = pressureKpa > 0 ? pressureKpa : 250;
    return k * clamp(std::sqrt(p / 200.0), 0.6, 1.9);
}

static OrientedRect rectFrom(const Json& j) {
    OrientedRect r;
    r.center = {j["center"][0].num(), j["center"][1].num(), 0};
    r.heading = deg2rad(j.get("heading_deg", 0.0));
    r.length = j.get("length", 10.0);
    r.width = j.get("width", 10.0);
    return r;
}

void OrientedRect::toLocal(double x, double y, double& s, double& t) const {
    double dx = x - center.x, dy = y - center.y;
    double c = std::cos(heading), sn = std::sin(heading);
    s = dx * c + dy * sn;
    t = -dx * sn + dy * c;
}
bool OrientedRect::contains(double x, double y) const {
    double s, t; toLocal(x, y, s, t);
    return std::fabs(s) <= length * 0.5 && std::fabs(t) <= width * 0.5;
}

static double smoothRamp(double s, double run, double grade, double blend) {
    // Height of a ramp starting at s=0 with rounded transitions of length `blend`.
    if (s <= -blend) return 0;
    if (s < blend) { double u = s + blend; return grade * u * u / (4 * blend); }
    if (s <= run - blend) return grade * s;
    if (s < run + blend) { double u = run + blend - s; return grade * run - grade * u * u / (4 * blend); }
    return grade * run;
}

double Ramp::heightAt(double x, double y) const {
    double s, t; area.toLocal(x, y, s, t);
    if (std::fabs(t) > area.width * 0.5 + sideFade) return 0;
    double side = 1.0;  // fade out at the sides
    if (std::fabs(t) > area.width * 0.5) {
        double u = (std::fabs(t) - area.width * 0.5) / sideFade;
        side = 1.0 - u * u * (3 - 2 * u);
    }
    double s0 = s + area.length * 0.5;  // from start of footprint
    const double blend = 2.0;
    double up = smoothRamp(s0, upLength, grade, blend);
    double down = smoothRamp(s0 - upLength - topLength, downLength, grade, blend);
    return std::max(0.0, up - down) * side;
}

bool Lane::project(double x, double y, double& lateral, double& along, double& headingOut) const {
    double best = 1e300; bool found = false; double acc = 0;
    for (std::size_t i = 1; i < points.size(); ++i) {
        Vec3 a = points[i - 1], b = points[i];
        double dx = b.x - a.x, dy = b.y - a.y, len2 = dx * dx + dy * dy;
        double len = std::sqrt(len2);
        if (len < 1e-9) continue;
        double u = clamp(((x - a.x) * dx + (y - a.y) * dy) / len2, 0.0, 1.0);
        double px = a.x + u * dx, py = a.y + u * dy;
        double d2 = (x - px) * (x - px) + (y - py) * (y - py);
        if (d2 < best) {
            best = d2; found = true;
            double cross = dx * (y - a.y) - dy * (x - a.x);
            lateral = (cross >= 0 ? 1 : -1) * std::sqrt(d2);
            along = acc + u * len;
            headingOut = std::atan2(dy, dx);
        }
        acc += len;
    }
    return found;
}

void Terrain::clear() {
    ramps_.clear(); zones_.clear(); water_.clear(); potholes_.clear(); lanes_.clear(); obstacles_.clear(); lights_.clear();
    roads_.clear(); controls_.clear(); roadGrid_.clear(); heightTiles_.clear(); groundHeight_ = 0; hasBounds_ = false;
    drainage_.clear(); drainGrid_.clear(); handTiles_.clear(); soil_ = Soil::Laterite; drainageReach_ = 1500;
}

// --- imported road strips ----------------------------------------------------------------------
static constexpr double kRoadCell = 50.0;     // grid cell size [m]
static constexpr double kRoadRadius = 100.0;  // influence radius of a road on the ground height [m]

static long long cellKey(long long cx, long long cy) { return (cx << 32) ^ (cy & 0xffffffffLL); }

void Terrain::indexRoads() {
    roadGrid_.clear();
    for (std::size_t si = 0; si < roads_.size(); ++si) {
        const RoadStrip& r = roads_[si];
        for (std::size_t i = 1; i < r.points.size(); ++i) {
            double hw = 0.5 * std::max(r.widths[i - 1], r.widths[i]);
            double x0 = std::min(r.points[i - 1].x, r.points[i].x) - hw, x1 = std::max(r.points[i - 1].x, r.points[i].x) + hw;
            double y0 = std::min(r.points[i - 1].y, r.points[i].y) - hw, y1 = std::max(r.points[i - 1].y, r.points[i].y) + hw;
            for (long long cx = static_cast<long long>(std::floor(x0 / kRoadCell)); cx <= static_cast<long long>(std::floor(x1 / kRoadCell)); ++cx)
                for (long long cy = static_cast<long long>(std::floor(y0 / kRoadCell)); cy <= static_cast<long long>(std::floor(y1 / kRoadCell)); ++cy)
                    roadGrid_[cellKey(cx, cy)].push_back({static_cast<int>(si), static_cast<int>(i)});
        }
    }
}

// Nearest point of each road strip within kRoadRadius: distance outside the strip edge (0 inside) and its z.
int Terrain::nearRoads(double x, double y, double radius, NearRoad* out, int maxOut) const {
    int n = 0;
    long long cx0 = static_cast<long long>(std::floor((x - radius) / kRoadCell)), cx1 = static_cast<long long>(std::floor((x + radius) / kRoadCell));
    long long cy0 = static_cast<long long>(std::floor((y - radius) / kRoadCell)), cy1 = static_cast<long long>(std::floor((y + radius) / kRoadCell));
    for (long long cx = cx0; cx <= cx1; ++cx)
        for (long long cy = cy0; cy <= cy1; ++cy) {
            auto it = roadGrid_.find(cellKey(cx, cy));
            if (it == roadGrid_.end()) continue;
            for (const auto& ref : it->second) {
                const RoadStrip& r = roads_[static_cast<std::size_t>(ref.first)];
                std::size_t i = static_cast<std::size_t>(ref.second);
                const Vec3& a = r.points[i - 1]; const Vec3& b = r.points[i];
                double dx = b.x - a.x, dy = b.y - a.y, l2 = dx * dx + dy * dy;
                double u = l2 > 1e-12 ? clamp(((x - a.x) * dx + (y - a.y) * dy) / l2, 0.0, 1.0) : 0.0;
                double px = a.x + u * dx - x, py = a.y + u * dy - y;
                double d = std::sqrt(px * px + py * py) - 0.5 * lerp(r.widths[i - 1], r.widths[i], u);
                if (d > radius) continue;
                double z = lerp(a.z, b.z, u);
                int k = 0;
                for (; k < n; ++k) if (out[k].strip == ref.first) break;
                if (k < n) { if (d < out[k].dEdge) { out[k].dEdge = d; out[k].z = z; } }
                else if (n < maxOut) { out[n++] = {ref.first, d, z}; }
            }
        }
    return n;
}

double Terrain::roadGroundHeight(double x, double y) const {
    NearRoad nr[32];
    int n = nearRoads(x, y, kRoadRadius, nr, 32);
    // Inverse-distance blend of nearby road heights; the open-ground height takes over with
    // distance from the nearest road edge (exactly zero weight on a road, full weight beyond R).
    double dmin = kRoadRadius;
    for (int i = 0; i < n; ++i) dmin = std::min(dmin, std::max(0.0, nr[i].dEdge));
    double g = dmin / kRoadRadius;
    double wsum = g * g / (kRoadRadius * kRoadRadius), hsum = wsum * groundHeight_;
    for (int i = 0; i < n; ++i) {
        double d = std::max(0.0, nr[i].dEdge);
        double f = 1.0 - d / kRoadRadius;
        double w = f * f / (d * d + 1.0);
        wsum += w; hsum += w * nr[i].z;
    }
    return wsum > 0 ? hsum / wsum : groundHeight_;
}

// The blend is smooth, so it is sampled once on a 2 m grid (64 m tiles, built on first use) and
// interpolated bilinearly. Values depend only on the map, so caching keeps runs deterministic.
static constexpr int kTileCells = 32;
static constexpr double kTileStep = 2.0;
double Terrain::cachedRoadHeight(double x, double y) const {
    double gx = x / kTileStep, gy = y / kTileStep;
    long long ix = static_cast<long long>(std::floor(gx)), iy = static_cast<long long>(std::floor(gy));
    long long tx = ix >= 0 ? ix / kTileCells : -((-ix - 1) / kTileCells) - 1;
    long long ty = iy >= 0 ? iy / kTileCells : -((-iy - 1) / kTileCells) - 1;
    long long key = cellKey(tx, ty);
    auto it = heightTiles_.find(key);
    if (it == heightTiles_.end()) {
        if (heightTiles_.size() > 8192) heightTiles_.clear();  // bound memory (~70 MB); values are recomputed identically
        std::vector<double> tile(static_cast<std::size_t>((kTileCells + 1) * (kTileCells + 1)));
        for (int j = 0; j <= kTileCells; ++j)
            for (int i = 0; i <= kTileCells; ++i)
                tile[static_cast<std::size_t>(j * (kTileCells + 1) + i)] =
                    roadGroundHeight((tx * kTileCells + i) * kTileStep, (ty * kTileCells + j) * kTileStep);
        it = heightTiles_.emplace(key, std::move(tile)).first;
    }
    const std::vector<double>& t = it->second;
    int i = static_cast<int>(ix - tx * kTileCells), j = static_cast<int>(iy - ty * kTileCells);
    double fx = gx - static_cast<double>(ix), fy = gy - static_cast<double>(iy);
    auto at = [&](int a, int b) { return t[static_cast<std::size_t>(b * (kTileCells + 1) + a)]; };
    return lerp(lerp(at(i, j), at(i + 1, j), fx), lerp(at(i, j + 1), at(i + 1, j + 1), fx), fy);
}

void Terrain::load(const Json& map) {
    clear();
    raw_ = map;
    name_ = map.get("name", "unnamed");
    extent_ = map.get("extent", 500.0);
    base_ = surfaceFromName(map.get("base_surface", "asphalt"));
    wetness_ = map.getBool("wet", false) ? 1.0 : 0.0;
    waterFilm_ = 0;
    // Street lamps: {"street_lights": [[x, y] or [x, y, height], ...]} (real map data only)
    for (auto& l : map["street_lights"].items()) {
        StreetLight sl; sl.pos = {l[0].num(), l[1].num(), 0};
        sl.height = l.size() > 2 ? l[2].num(8.0) : 8.0;
        lights_.push_back(sl);
    }
    // Water crossings: {"water": [{"id", "center", "heading_deg", "length", "width", "depth_m", "bank_m", "bed"}]}
    for (auto& w : map["water"].items()) {
        WaterBody wb; wb.id = w.get("id", "ford"); wb.area = rectFrom(w);
        wb.depth = std::max(0.0, w.get("depth_m", 0.6));
        wb.bank = std::max(0.5, w.get("bank_m", 4.0));
        wb.bed = surfaceFromName(w.get("bed", "mud"));
        water_.push_back(wb);
    }
    // Seasons: ground type and the water features of the flood model (docs/SEASONS.md)
    soil_ = soilFromName(map.get("soil", "laterite"));
    drainageReach_ = std::max(50.0, map["drainage"].get("reach_m", 1500.0));
    for (auto& l : map["drainage"]["lines"].items())
        for (auto& p : l["points"].items()) {
            int idx = static_cast<int>(drainage_.size());
            drainage_.push_back({p[0].num(), p[1].num(), p[2].num()});
            drainGrid_[cellKey(static_cast<long long>(std::floor(p[0].num() / 100.0)), static_cast<long long>(std::floor(p[1].num() / 100.0)))].push_back(idx);
        }
    // Potholes: {"potholes": [{"id", "center": [x, y], "radius_m", "depth_m"}]}
    for (auto& ph : map["potholes"].items()) {
        Pothole p; p.id = ph.get("id", "pothole");
        p.center = {ph["center"][0].num(), ph["center"][1].num(), 0};
        p.radius = std::max(0.05, ph.get("radius_m", 0.45));
        p.depth = std::max(0.0, ph.get("depth_m", 0.12));
        potholes_.push_back(p);
    }
    for (auto& r : map["ramps"].items()) {
        Ramp rp; rp.area = rectFrom(r);
        rp.grade = r.get("grade_percent", 10.0) / 100.0;
        rp.upLength = r.get("up_length", 20.0);
        rp.topLength = r.get("top_length", 10.0);
        rp.downLength = r.get("down_length", 20.0);
        rp.sideFade = std::max(0.5, r.get("side_fade_m", 3.0));
        rp.area.length = rp.upLength + rp.topLength + rp.downLength;
        ramps_.push_back(rp);
    }
    for (auto& z : map["surface_zones"].items()) {
        SurfaceZone sz; sz.area = rectFrom(z);
        sz.surface = surfaceFromName(z.get("surface", "asphalt"));
        sz.wet = z.getBool("wet", false);
        zones_.push_back(sz);
    }
    for (auto& l : map["lanes"].items()) {
        Lane ln; ln.id = l.get("id", "lane");
        ln.width = l.get("width", 3.5);
        ln.speedLimitKph = l.get("speed_limit_kph", 50.0);
        for (auto& p : l["points"].items()) ln.points.push_back({p[0].num(), p[1].num(), 0});
        lanes_.push_back(ln);
    }
    controls_.load(map, lanes_);
    for (auto& o : map["obstacles"].items()) {
        Obstacle ob; ob.id = o.get("id", "obj");
        std::string kind = o.get("kind", "cone");
        ob.kind = kind == "box" ? Obstacle::Kind::Box : Obstacle::Kind::Cone;
        ob.area = rectFrom(o);
        if (ob.kind == Obstacle::Kind::Cone) { ob.area.length = ob.area.width = o.get("diameter", 0.35); ob.height = 0.7; }
        else ob.height = o.get("height", 1.5);
        obstacles_.push_back(ob);
    }
    // Imported road strips: {"roads": [{"id", "surface", "wet", "points": [[x, y, z, width], ...]}]}
    groundHeight_ = map.get("ground_height", 0.0);
    for (auto& r : map["roads"].items()) {
        RoadStrip rs; rs.id = r.get("id", "road");
        rs.surface = surfaceFromName(r.get("surface", "asphalt"));
        rs.wet = r.getBool("wet", false);
        rs.lit = r.getBool("lit", false);
        for (auto& p : r["points"].items()) { rs.points.push_back({p[0].num(), p[1].num(), p[2].num()}); rs.widths.push_back(p[3].num(3.5)); }
        if (rs.points.size() >= 2) roads_.push_back(std::move(rs));
    }
    if (!roads_.empty()) indexRoads();
    if (map["bounds"].size() == 4) {
        hasBounds_ = true;
        for (int i = 0; i < 4; ++i) bounds_[i] = map["bounds"][i].num();
    }
    // Rows of cones: {"cone_row": {"from":[x,y], "to":[x,y], "spacing":2}}
    for (auto& row : map["cone_rows"].items()) {
        Vec3 a{row["from"][0].num(), row["from"][1].num(), 0}, b{row["to"][0].num(), row["to"][1].num(), 0};
        double sp = row.get("spacing", 2.0);
        double len = (b - a).length();
        int n = std::max(1, static_cast<int>(std::floor(len / sp)));
        for (int i = 0; i <= n; ++i) {
            Obstacle ob; ob.kind = Obstacle::Kind::Cone; ob.id = row.get("id", "cones") + std::string("_") + std::to_string(i);
            ob.area.center = a + (b - a) * (static_cast<double>(i) / n);
            ob.area.length = ob.area.width = 0.35;
            obstacles_.push_back(ob);
        }
    }
}

double Terrain::height(double x, double y) const {
    double h = roads_.empty() ? 0.0 : cachedRoadHeight(x, y);
    for (auto& r : ramps_) h = std::max(h, r.heightAt(x, y));
    Surface s = surface(x, y);
    double rough = surfaceProps(s).roughness;
    if (rough > 0) h += rough * (std::sin(x * 2.1) * std::sin(y * 1.7) + 0.5 * std::sin(x * 5.3 + y * 4.1));
    for (auto& w : water_) h -= w.dipAt(x, y);
    return h;
}

double WaterBody::dipAt(double x, double y) const {
    if (!area.contains(x, y)) return 0;
    double s, t; area.toLocal(x, y, s, t);
    // entry/exit banks `bank` long; the sides are steeper on a narrow crossing so the bed keeps its full depth
    double sideBank = std::min(bank, area.width * 0.25);
    double k = std::min(clamp((area.length * 0.5 - std::fabs(s)) / bank, 0.0, 1.0), clamp((area.width * 0.5 - std::fabs(t)) / sideBank, 0.0, 1.0));
    return depth * k * k * (3 - 2 * k);
}

double Terrain::waterDepth(double x, double y) const {
    double d = 0;
    for (auto& w : water_) d = std::max(d, w.dipAt(x, y));
    if (floodStage_ > 0 && !drainage_.empty()) d = std::max(d, floodDepth(x, y));
    return d;
}

// ---- HAND flood model ---------------------------------------------------------------------------
double Terrain::handExact(double x, double y) const {
    // nearest water-line point within reach (search the 100 m grid ring by ring)
    long long cx = static_cast<long long>(std::floor(x / 100.0)), cy = static_cast<long long>(std::floor(y / 100.0));
    int rings = static_cast<int>(std::ceil(drainageReach_ / 100.0)) + 1;
    double best = drainageReach_ * drainageReach_; int bi = -1;
    for (int r = 0; r <= rings; ++r) {
        if (bi >= 0 && (r - 1) * 100.0 > std::sqrt(best)) break;
        for (long long i = cx - r; i <= cx + r; ++i)
            for (long long j = cy - r; j <= cy + r; ++j) {
                if (std::max(std::llabs(i - cx), std::llabs(j - cy)) != static_cast<long long>(r)) continue;
                auto it = drainGrid_.find(cellKey(i, j));
                if (it == drainGrid_.end()) continue;
                for (int k : it->second) {
                    const Vec3& p = drainage_[static_cast<std::size_t>(k)];
                    double d2 = (p.x - x) * (p.x - x) + (p.y - y) * (p.y - y);
                    if (d2 < best) { best = d2; bi = k; }
                }
            }
    }
    if (bi < 0) return 1e9;
    // Only the roads and their verges carry real (SRTM) heights; the open ground between them is a
    // flat stand-in, so the flood is modelled along the road corridors only (15 m from the edge).
    if (!roads_.empty()) {
        NearRoad nr[8];
        int n = nearRoads(x, y, 15.0, nr, 8);
        bool near = false;
        for (int i = 0; i < n; ++i) if (nr[i].dEdge <= 15.0) near = true;
        if (!near) return 1e9;
    }
    double ground = roads_.empty() ? groundHeight_ : cachedRoadHeight(x, y);
    return ground - drainage_[static_cast<std::size_t>(bi)].z;
}

// HAND depends only on the map, so it is cached on a 4 m grid (64-cell tiles) like the road heights.
double Terrain::hand(double x, double y) const {
    if (drainage_.empty()) return 1e9;
    const int N = 64; const double step = 4.0;
    double gx = x / step, gy = y / step;
    long long ix = static_cast<long long>(std::floor(gx)), iy = static_cast<long long>(std::floor(gy));
    long long tx = ix >= 0 ? ix / N : -((-ix - 1) / N) - 1, ty = iy >= 0 ? iy / N : -((-iy - 1) / N) - 1;
    long long key = cellKey(tx, ty);
    auto it = handTiles_.find(key);
    if (it == handTiles_.end()) {
        if (handTiles_.size() > 4096) handTiles_.clear();
        std::vector<float> tile(static_cast<std::size_t>((N + 1) * (N + 1)));
        for (int j = 0; j <= N; ++j)
            for (int i = 0; i <= N; ++i)
                tile[static_cast<std::size_t>(j * (N + 1) + i)] = static_cast<float>(handExact((tx * N + i) * step, (ty * N + j) * step));
        it = handTiles_.emplace(key, std::move(tile)).first;
    }
    const std::vector<float>& t = it->second;
    int i = static_cast<int>(ix - tx * N), j = static_cast<int>(iy - ty * N);
    double fx = gx - static_cast<double>(ix), fy = gy - static_cast<double>(iy);
    auto at = [&](int a, int b) { return static_cast<double>(t[static_cast<std::size_t>(b * (N + 1) + a)]); };
    double v00 = at(i, j), v10 = at(i + 1, j), v01 = at(i, j + 1), v11 = at(i + 1, j + 1);
    if (std::max(std::max(v00, v10), std::max(v01, v11)) > 1e8) return 1e9;   // edge of the reach
    return lerp(lerp(v00, v10, fx), lerp(v01, v11, fx), fy);
}

double Terrain::floodDepth(double x, double y) const {
    if (floodStage_ <= 0 || drainage_.empty()) return 0;
    double h = hand(x, y);
    if (h >= floodStage_) return 0;
    return std::min(floodStage_, floodStage_ - h);
}

Surface Terrain::seasonal(Surface raw) const {
    if (season_ == Season::None) return raw;
    switch (soil_) {
        case Soil::Sand:
            if (raw == Surface::Dirt || raw == Surface::Gravel || raw == Surface::Grass) return Surface::Sand;
            return raw;
        case Soil::Clay:
            if (season_ == Season::Rainy && (raw == Surface::Dirt || raw == Surface::Grass)) return Surface::Mud;
            return raw;
        default:
            if (season_ == Season::Rainy && raw == Surface::Dirt) return Surface::Mud;
            return raw;
    }
}

double Terrain::potholeDip(double x, double y, double R) const {
    double dip = 0;
    for (auto& p : potholes_) {
        double dx = x - p.center.x, dy = y - p.center.y;
        double r2 = dx * dx + dy * dy;
        if (r2 >= p.radius * p.radius) continue;
        // the tyre rests on the nearest rim: it reaches down R - sqrt(R^2 - a^2), a = distance to the rim
        double a = std::min(p.radius - std::sqrt(r2), R * 0.999);
        dip = std::max(dip, std::min(p.depth, R - std::sqrt(R * R - a * a)));
    }
    return dip;
}

void Terrain::removePotholes(const std::string& prefix) {
    potholes_.erase(std::remove_if(potholes_.begin(), potholes_.end(), [&](const Pothole& p) { return p.id.rfind(prefix, 0) == 0; }), potholes_.end());
}

Vec3 Terrain::normal(double x, double y) const {
    const double e = 0.05;
    double hx = (height(x + e, y) - height(x - e, y)) / (2 * e);
    double hy = (height(x, y + e) - height(x, y - e)) / (2 * e);
    return Vec3{-hx, -hy, 1}.normalized();
}

Surface Terrain::surface(double x, double y) const { return seasonal(rawSurface(x, y)); }

Surface Terrain::rawSurface(double x, double y) const {
    for (auto& w : water_) if (w.area.contains(x, y)) return w.bed;
    for (auto it = zones_.rbegin(); it != zones_.rend(); ++it) if (it->area.contains(x, y)) return it->surface;
    if (!roads_.empty()) {
        NearRoad nr[32];
        int n = nearRoads(x, y, 0.0, nr, 32), best = -1;
        for (int i = 0; i < n; ++i) if (nr[i].dEdge <= 0 && (best < 0 || nr[i].dEdge < nr[best].dEdge)) best = i;
        if (best >= 0) return roads_[static_cast<std::size_t>(nr[best].strip)].surface;
    }
    return base_;
}

double Terrain::localWetness(double x, double y) const {
    for (auto& w : water_) if (w.area.contains(x, y)) return 1.0;
    if (floodStage_ > 0 && floodDepth(x, y) > 0) return 1.0;
    if (season_ == Season::Rainy) {   // soaked ground: unsealed surfaces stay wet between the storms
        Surface s = surface(x, y);
        if (s != Surface::Asphalt && s != Surface::Concrete) return 1.0;
    }
    for (auto it = zones_.rbegin(); it != zones_.rend(); ++it) if (it->area.contains(x, y)) return it->wet ? 1.0 : wetness_;
    if (!roads_.empty()) {
        NearRoad nr[32];
        int n = nearRoads(x, y, 0.0, nr, 32);
        for (int i = 0; i < n; ++i) if (nr[i].dEdge <= 0 && roads_[static_cast<std::size_t>(nr[i].strip)].wet) return 1.0;
    }
    return wetness_;
}

bool Terrain::mapWet(double x, double y) const {
    for (auto& w : water_) if (w.area.contains(x, y)) return true;
    if (season_ == Season::Rainy) {
        Surface s = surface(x, y);
        if (s != Surface::Asphalt && s != Surface::Concrete) return true;
    }
    for (auto it = zones_.rbegin(); it != zones_.rend(); ++it) if (it->area.contains(x, y)) return it->wet;
    if (!roads_.empty()) {
        NearRoad nr[32];
        int n = nearRoads(x, y, 0.0, nr, 32);
        for (int i = 0; i < n; ++i) if (nr[i].dEdge <= 0 && roads_[static_cast<std::size_t>(nr[i].strip)].wet) return true;
    }
    return false;
}

bool Terrain::isWet(double x, double y) const { return wetness_ >= 0.5 || localWetness(x, y) >= 0.5; }

double Terrain::friction(double x, double y) const {
    SurfaceProps p = surfaceProps(surface(x, y));
    // grip falls from dry to the surface's wet value as the water film builds up
    double w = localWetness(x, y);
    if (w <= 0) return p.mu;
    if (w >= 1) return p.mu * p.muWetScale;
    return p.mu * (1.0 - w * (1.0 - p.muWetScale));
}

double Terrain::waterFilm(double x, double y) const {
    if (waterFilm_ <= 0) return 0;
    Surface s = surface(x, y);
    // unsealed ground soaks the water up; standing water lies on asphalt and concrete
    return (s == Surface::Asphalt || s == Surface::Concrete) ? waterFilm_ : 0.0;
}

bool Terrain::lit(double x, double y) const {
    for (const auto& l : lights_) {
        double dx = l.pos.x - x, dy = l.pos.y - y;
        if (dx * dx + dy * dy < 30.0 * 30.0) return true;
    }
    if (!roads_.empty()) {
        NearRoad nr[32];
        int n = nearRoads(x, y, 0.0, nr, 32);
        for (int i = 0; i < n; ++i) if (nr[i].dEdge <= 2.0 && roads_[static_cast<std::size_t>(nr[i].strip)].lit) return true;
    }
    return false;
}

double Terrain::rolling(double x, double y) const { return surfaceProps(surface(x, y)).rolling; }

}  // namespace ids
