#include "ids/roadedit.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>

namespace ids {

namespace fs = std::filesystem;

bool RoadDoc::loadXml(const XmlNode& root, std::string* err) {
    if (root.name != "osm") { if (err) *err = "not an OpenStreetMap file"; return false; }
    nodes_.clear(); ways_.clear(); minId_ = 0; dirty_ = false;
    std::map<long long, OsmNode> all;
    for (auto* n : root.all("node")) { OsmNode o{n->integer("id"), n->num("lat"), n->num("lon")}; all[o.id] = o; minId_ = std::min(minId_, o.id); }
    for (auto* w : root.all("way")) {
        OsmWay wy; wy.id = w->integer("id");
        minId_ = std::min(minId_, wy.id);
        for (auto* t : w->all("tag")) wy.tags[t->attr("k")] = t->attr("v");
        if (!wy.tags.count("highway")) continue;
        for (auto* nd : w->all("nd")) { long long r = nd->integer("ref"); if (all.count(r)) wy.nd.push_back(r); }
        if (wy.nd.size() < 2) continue;
        for (auto r : wy.nd) nodes_[r] = all[r];
        ways_.push_back(std::move(wy));
    }
    if (auto* b = root.child("bounds")) {
        minLat_ = b->num("minlat"); minLon_ = b->num("minlon"); maxLat_ = b->num("maxlat"); maxLon_ = b->num("maxlon");
    } else if (!nodes_.empty()) {
        minLat_ = minLon_ = 1e9; maxLat_ = maxLon_ = -1e9;
        for (auto& n : nodes_) { minLat_ = std::min(minLat_, n.second.lat); maxLat_ = std::max(maxLat_, n.second.lat); minLon_ = std::min(minLon_, n.second.lon); maxLon_ = std::max(maxLon_, n.second.lon); }
    } else { if (err) *err = "file has no roads and no bounds"; return false; }
    return true;
}

bool RoadDoc::load(const std::string& path, std::string* err) {
    try { auto r = loadXmlFile(path); return loadXml(*r, err); }
    catch (const std::exception& e) { if (err) *err = e.what(); return false; }
}

void RoadDoc::createBlank(double lat, double lon, double halfSizeM) {
    nodes_.clear(); ways_.clear(); minId_ = 0; dirty_ = true;
    double dlat = halfSizeM / 110574.0, dlon = halfSizeM / (111320.0 * std::cos(deg2rad(lat)));
    minLat_ = lat - dlat; maxLat_ = lat + dlat; minLon_ = lon - dlon; maxLon_ = lon + dlon;
}

bool RoadDoc::merge(const std::string& path, std::string* err) {
    RoadDoc o;
    if (!o.load(path, err)) return false;
    std::set<long long> have;
    for (auto& w : ways_) have.insert(w.id);
    int added = 0;
    for (auto& w : o.ways_) {
        if (have.count(w.id)) continue;
        for (auto r : w.nd) if (!nodes_.count(r)) nodes_[r] = o.nodes_.at(r);
        ways_.push_back(w); ++added;
    }
    minId_ = std::min(minId_, o.minId_);
    if (empty() && added == 0) { if (err) *err = "no roads to merge"; return false; }
    if (ways_.size() == static_cast<std::size_t>(added)) {  // merged into a blank doc: adopt its bounds
        minLat_ = o.minLat_; maxLat_ = o.maxLat_; minLon_ = o.minLon_; maxLon_ = o.maxLon_;
    }
    dirty_ = dirty_ || added > 0;
    return true;
}

std::string RoadDoc::toXml() const {
    std::string o = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                    "<osm version=\"0.6\" generator=\"IDS Road Studio\" copyright=\"OpenStreetMap and contributors\" "
                    "attribution=\"http://www.openstreetmap.org/copyright\" license=\"http://opendatacommons.org/licenses/odbl/1-0/\">\n";
    char b[256];
    std::snprintf(b, sizeof b, " <bounds minlat=\"%.7f\" minlon=\"%.7f\" maxlat=\"%.7f\" maxlon=\"%.7f\"/>\n", minLat_, minLon_, maxLat_, maxLon_);
    o += b;
    for (auto& n : nodes_) { std::snprintf(b, sizeof b, " <node id=\"%lld\" lat=\"%.8f\" lon=\"%.8f\"/>\n", n.second.id, n.second.lat, n.second.lon); o += b; }
    for (auto& w : ways_) {
        o += " <way id=\"" + std::to_string(w.id) + "\">\n";
        for (auto r : w.nd) o += "  <nd ref=\"" + std::to_string(r) + "\"/>\n";
        for (auto& t : w.tags) o += "  <tag k=\"" + xmlEscape(t.first) + "\" v=\"" + xmlEscape(t.second) + "\"/>\n";
        o += " </way>\n";
    }
    o += "</osm>\n";
    return o;
}

bool RoadDoc::save(const std::string& path, std::string* err) const {
    std::error_code ec;
    fs::create_directories(fs::path(path).parent_path(), ec);
    std::string tmp = path + ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary);
        if (!f) { if (err) *err = "cannot write " + path; return false; }
        f << toXml();
    }
    fs::rename(tmp, path, ec);
    if (ec) {  // MinGW's std::filesystem cannot rename over an existing file on Windows
        fs::remove(path, ec); ec.clear();
        fs::rename(tmp, path, ec);
    }
    if (ec) { if (err) *err = ec.message(); return false; }
    return true;
}

Vec3 RoadDoc::toXY(double lat, double lon) const {
    double x, y; tmForward(originLat(), originLon(), lat, lon, x, y); return {x, y, 0};
}
void RoadDoc::toLatLon(const Vec3& p, double& lat, double& lon) const { tmInverse(originLat(), originLon(), p.x, p.y, lat, lon); }
Vec3 RoadDoc::nodeXY(long long id) const {
    auto it = nodes_.find(id);
    return it == nodes_.end() ? Vec3{} : toXY(it->second.lat, it->second.lon);
}
const OsmWay* RoadDoc::way(long long id) const {
    for (auto& w : ways_) if (w.id == id) return &w;
    return nullptr;
}

namespace {
struct SegHit { std::size_t way = 0, seg = 0; double u = 0, d = 1e300; Vec3 p; };
}

Vec3 RoadDoc::snapPoint(const Vec3& p, double snap, int* kind) const {
    if (kind) *kind = 0;
    double bestN = snap; long long nid = 0;
    std::set<long long> used;
    for (auto& w : ways_) for (auto r : w.nd) used.insert(r);
    for (auto r : used) { Vec3 q = nodeXY(r); double d = std::hypot(q.x - p.x, q.y - p.y); if (d < bestN) { bestN = d; nid = r; } }
    if (nid) { if (kind) *kind = 1; return nodeXY(nid); }
    SegHit h;
    for (std::size_t wi = 0; wi < ways_.size(); ++wi)
        for (std::size_t i = 1; i < ways_[wi].nd.size(); ++i) {
            Vec3 a = nodeXY(ways_[wi].nd[i - 1]), b = nodeXY(ways_[wi].nd[i]);
            double dx = b.x - a.x, dy = b.y - a.y, l2 = dx * dx + dy * dy;
            double u = l2 > 1e-9 ? clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / l2, 0.0, 1.0) : 0;
            Vec3 q{a.x + u * dx, a.y + u * dy, 0};
            double d = std::hypot(q.x - p.x, q.y - p.y);
            if (d < h.d) { h.d = d; h.p = q; }
        }
    if (h.d < snap) { if (kind) *kind = 2; return h.p; }
    return p;
}

long long RoadDoc::addRoad(const std::vector<Vec3>& pts, const std::map<std::string, std::string>& tags, double snap) {
    if (pts.size() < 2 || !tags.count("highway")) return 0;
    OsmWay w; w.tags = tags;
    for (const Vec3& p : pts) {
        // 1) existing node
        long long nid = 0; double bestN = snap;
        for (auto& wy : ways_) for (auto r : wy.nd) {
            Vec3 q = nodeXY(r); double d = std::hypot(q.x - p.x, q.y - p.y);
            if (d < bestN) { bestN = d; nid = r; }
        }
        if (!nid) {
            // 2) point on an existing road: insert a junction node
            SegHit h;
            for (std::size_t wi = 0; wi < ways_.size(); ++wi)
                for (std::size_t i = 1; i < ways_[wi].nd.size(); ++i) {
                    Vec3 a = nodeXY(ways_[wi].nd[i - 1]), b = nodeXY(ways_[wi].nd[i]);
                    double dx = b.x - a.x, dy = b.y - a.y, l2 = dx * dx + dy * dy;
                    double u = l2 > 1e-9 ? clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / l2, 0.0, 1.0) : 0;
                    Vec3 q{a.x + u * dx, a.y + u * dy, 0};
                    double d = std::hypot(q.x - p.x, q.y - p.y);
                    if (d < h.d) { h.d = d; h.way = wi; h.seg = i; h.u = u; h.p = q; }
                }
            OsmNode n; n.id = newId();
            if (h.d < snap) {
                toLatLon(h.p, n.lat, n.lon);
                auto& nd = ways_[h.way].nd;
                nd.insert(nd.begin() + static_cast<std::ptrdiff_t>(h.seg), n.id);
            } else toLatLon(p, n.lat, n.lon);
            nodes_[n.id] = n; nid = n.id;
        }
        if (w.nd.empty() || w.nd.back() != nid) w.nd.push_back(nid);
    }
    if (w.nd.size() < 2) return 0;
    w.id = newId();
    ways_.push_back(w);
    dirty_ = true;
    return w.id;
}

bool RoadDoc::deleteWay(long long id) {
    auto it = std::find_if(ways_.begin(), ways_.end(), [&](const OsmWay& w) { return w.id == id; });
    if (it == ways_.end()) return false;
    ways_.erase(it);
    std::set<long long> used;
    for (auto& w : ways_) for (auto r : w.nd) used.insert(r);
    for (auto n = nodes_.begin(); n != nodes_.end();) n = used.count(n->first) ? std::next(n) : nodes_.erase(n);
    dirty_ = true;
    return true;
}

bool RoadDoc::setTags(long long id, const std::map<std::string, std::string>& tags) {
    for (auto& w : ways_) if (w.id == id) { w.tags = tags; dirty_ = true; return true; }
    return false;
}

long long RoadDoc::wayAt(double x, double y, double tol) const {
    double best = tol; long long id = 0;
    for (auto& w : ways_)
        for (std::size_t i = 1; i < w.nd.size(); ++i) {
            Vec3 a = nodeXY(w.nd[i - 1]), b = nodeXY(w.nd[i]);
            double dx = b.x - a.x, dy = b.y - a.y, l2 = dx * dx + dy * dy;
            double u = l2 > 1e-9 ? clamp(((x - a.x) * dx + (y - a.y) * dy) / l2, 0.0, 1.0) : 0;
            double d = std::hypot(a.x + u * dx - x, a.y + u * dy - y);
            if (d < best) { best = d; id = w.id; }
        }
    return id;
}

odr::Network RoadDoc::network(const Json& defaults, const std::vector<std::string>& srtmFiles, bool tracks, bool service) const {
    auto root = parseXml(toXml());
    OsmImportOptions o;
    o.defaults = defaults; o.srtmFiles = srtmFiles; o.includeTracks = tracks; o.includeService = service;
    o.hasOrigin = true; o.originLat = originLat(); o.originLon = originLon();
    return osmToOpenDrive(*root, o);
}

std::vector<std::string> findSrtmTiles(const std::string& dir, double minLat, double minLon, double maxLat, double maxLon) {
    std::vector<std::string> out;
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return out;
    for (auto& e : fs::directory_iterator(dir, ec)) {
        std::string n = e.path().filename().string();
        if (n.size() < 11) continue;
        std::string ext = e.path().extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (ext != ".hgt") continue;
        char ns = static_cast<char>(std::toupper(static_cast<unsigned char>(n[0]))), ew = static_cast<char>(std::toupper(static_cast<unsigned char>(n[3])));
        if ((ns != 'N' && ns != 'S') || (ew != 'E' && ew != 'W')) continue;
        int la = std::atoi(n.substr(1, 2).c_str()) * (ns == 'S' ? -1 : 1), lo = std::atoi(n.substr(4, 3).c_str()) * (ew == 'W' ? -1 : 1);
        if (la + 1 < minLat || la > maxLat || lo + 1 < minLon || lo > maxLon) continue;
        out.push_back(e.path().string());
    }
    std::sort(out.begin(), out.end());
    return out;
}

StudioBuild buildStudioMap(const RoadDoc& doc, const std::string& dataDir, const std::string& name, bool writeFiles) {
    StudioBuild b;
    try {
        if (doc.empty()) { b.error = "no roads yet"; return b; }
        double minLat = 1e9, minLon = 1e9, maxLat = -1e9, maxLon = -1e9;
        for (auto& n : doc.nodes()) { minLat = std::min(minLat, n.second.lat); maxLat = std::max(maxLat, n.second.lat); minLon = std::min(minLon, n.second.lon); maxLon = std::max(maxLon, n.second.lon); }
        auto tiles = findSrtmTiles(dataDir + "/elevation", minLat, minLon, maxLat, maxLon);
        b.srtmTiles = static_cast<int>(tiles.size());
        Json defaults = loadRoadDefaults(dataDir);
        odr::Network net = doc.network(defaults, tiles);
        net.name = name;
        RoadImportOptions ro; ro.defaults = defaults;
        b.map = roadNetworkToMap(net, ro);
        b.roads = static_cast<int>(net.roads.size());
        b.lanes = static_cast<int>(b.map["lanes"].size());
        if (writeFiles) {
            std::error_code ec;
            fs::create_directories(dataDir + "/maps", ec);
            b.mapPath = dataDir + "/maps/" + name + ".json";
            b.xodrPath = dataDir + "/maps/" + name + ".xodr";
            b.map.saveFile(b.mapPath, 1);
            odr::saveXodr(net, b.xodrPath);
        }
        b.ok = true;
    } catch (const std::exception& e) { b.error = e.what(); }
    return b;
}

std::string studioName(const std::string& text) {
    std::string o;
    for (char c : text) {
        unsigned char u = static_cast<unsigned char>(c);
        if (std::isalnum(u)) o += static_cast<char>(std::tolower(u));
        else if (!o.empty() && o.back() != '_') o += '_';
    }
    while (!o.empty() && o.back() == '_') o.pop_back();
    return o.empty() ? "my_roads" : o;
}

}  // namespace ids
