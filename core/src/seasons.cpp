// IDS Engine - seasons and the HAND flood model (see ids/seasons.h, docs/SEASONS.md).
#include "ids/seasons.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <set>
#include "ids/math.h"
#include "ids/roadnet.h"
#include "ids/terrain.h"

namespace ids {

const char* seasonName(Season s) {
    switch (s) { case Season::Dry: return "dry"; case Season::Rainy: return "rainy"; default: return "none"; }
}
bool seasonFromName(const std::string& n, Season& out) {
    if (n.empty() || n == "none" || n == "off") { out = Season::None; return true; }
    if (n == "dry" || n == "dry_season") { out = Season::Dry; return true; }
    if (n == "rainy" || n == "wet" || n == "rainy_season" || n == "wet_season") { out = Season::Rainy; return true; }
    return false;
}
const char* soilName(Soil s) {
    switch (s) { case Soil::Sand: return "sand"; case Soil::Clay: return "clay"; default: return "laterite"; }
}
Soil soilFromName(const std::string& n) {
    if (n == "sand" || n == "sandy") return Soil::Sand;
    if (n == "clay" || n == "alluvium" || n == "silt") return Soil::Clay;
    return Soil::Laterite;
}

static bool mapOrigin(const Json& map, double& lat0, double& lon0) {
    std::string g = map["geo"]["geo_reference"].str();
    auto get = [&](const char* k, double& v) {
        auto p = g.find(k); if (p == std::string::npos) return false;
        v = std::atof(g.c_str() + p + std::char_traits<char>::length(k)); return true;
    };
    return g.find("+proj=tmerc") != std::string::npos && get("+lat_0=", lat0) && get("+lon_0=", lon0);
}

Json osmDrainageLayer(const XmlNode& root, const Json& map, const std::vector<std::string>& srtmFiles, double smoothM, double reachM) {
    double lat0, lon0;
    if (srtmFiles.empty() || !mapOrigin(map, lat0, lon0)) return Json::object();
    SrtmElevation srtm;
    for (auto& f : srtmFiles) { std::string err; if (!srtm.addTile(f, &err)) return Json::object(); }
    const double zOff = map["geo"].get("elevation_offset_m", 0.0);

    std::map<long long, std::pair<double, double>> nodes;
    for (auto* n : root.all("node")) nodes[n->integer("id")] = {n->num("lat"), n->num("lon")};

    // same box filter as the road import (osm.cpp), so heights are comparable
    auto smoothed = [&](double lat, double lon, double& h) {
        const int K = 3;
        double half = 0.5 * smoothM, sum = 0; int n = 0;
        double mLat = 110574.0, mLon = 111320.0 * std::cos(deg2rad(lat));
        for (int i = -K; i <= K; ++i)
            for (int j = -K; j <= K; ++j) {
                double v;
                if (srtm.sample(lat + half * i / K / mLat, lon + half * j / K / mLon, v)) { sum += v; ++n; }
            }
        if (!n) return false;
        h = sum / n; return true;
    };
    // water line: lowest smoothed ground within 100 m (a river runs at the bottom of its valley)
    auto waterLine = [&](double x, double y, double& z) {
        bool any = false; double lo = 1e9;
        for (int i = -2; i <= 2; ++i)
            for (int j = -2; j <= 2; ++j) {
                if (i * i + j * j > 4) continue;
                double lat, lon, h;
                tmInverse(lat0, lon0, x + 50.0 * i, y + 50.0 * j, lat, lon);
                if (smoothed(lat, lon, h)) { lo = std::min(lo, h); any = true; }
            }
        z = lo - zOff; return any;
    };

    static const std::set<std::string> kLines = {"river", "stream", "canal", "drain", "ditch", "riverbank"};
    Json lines = Json::array();
    for (auto* w : root.all("way")) {
        std::map<std::string, std::string> tags;
        for (auto* t : w->all("tag")) tags[t->attr("k")] = t->attr("v");
        std::string kind;
        if (kLines.count(tags["waterway"])) kind = tags["waterway"];
        else if (tags["natural"] == "water") kind = tags.count("water") ? tags["water"] : "water";
        else if (tags["natural"] == "wetland") kind = "wetland";
        else continue;
        std::vector<Vec3> pts;
        for (auto* nd : w->all("nd")) {
            auto it = nodes.find(nd->integer("ref"));
            if (it == nodes.end()) continue;
            double x, y; tmForward(lat0, lon0, it->second.first, it->second.second, x, y);
            pts.push_back({x, y, 0});
        }
        if (pts.size() < 2) continue;
        // resample every 25 m
        std::vector<Vec3> rs{pts[0]};
        for (std::size_t i = 1; i < pts.size(); ++i) {
            Vec3 a = pts[i - 1], b = pts[i];
            double len = std::hypot(b.x - a.x, b.y - a.y);
            int n = std::max(1, static_cast<int>(std::ceil(len / 25.0)));
            for (int k = 1; k <= n; ++k) rs.push_back(a + (b - a) * (static_cast<double>(k) / n));
        }
        Json P = Json::array();
        for (auto& p : rs) {
            double z;
            if (!waterLine(p.x, p.y, z)) continue;
            Json q = Json::array();
            q.push(std::round(p.x * 10) / 10); q.push(std::round(p.y * 10) / 10); q.push(std::round(z * 100) / 100);
            P.push(q);
        }
        if (P.size() == 0) continue;
        Json L = Json::object();
        L["id"] = "osm" + w->attr("id");
        L["kind"] = kind;
        if (tags.count("name")) L["name"] = tags["name"];
        if (tags["intermittent"] == "yes") L["intermittent"] = true;
        L["points"] = P;
        lines.push(L);
    }
    if (lines.size() == 0) return Json::object();
    Json d = Json::object();
    d["source"] = "Water features from OpenStreetMap (ODbL); water-line heights from NASA SRTM, lowest smoothed ground within 100 m. Used by the HAND flood model, docs/SEASONS.md.";
    d["reach_m"] = reachM;
    d["lines"] = lines;
    return d;
}

std::vector<FloodStats> floodExposure(const Json& map, const std::vector<double>& stages) {
    Terrain t; t.load(map);
    std::vector<double> len(stages.size(), 0.0);
    double total = 0;
    for (auto& l : map["lanes"].items()) {
        const Json& p = l["points"];
        for (std::size_t i = 1; i < p.size(); ++i) {
            double x = 0.5 * (p[i][0].num() + p[i - 1][0].num()), y = 0.5 * (p[i][1].num() + p[i - 1][1].num());
            double seg = std::hypot(p[i][0].num() - p[i - 1][0].num(), p[i][1].num() - p[i - 1][1].num());
            double h = t.hand(x, y);
            total += seg;
            for (std::size_t k = 0; k < stages.size(); ++k) if (h < stages[k]) len[k] += seg;
        }
    }
    std::vector<FloodStats> out;
    for (std::size_t k = 0; k < stages.size(); ++k) out.push_back({stages[k], total > 0 ? len[k] / total : 0.0});
    return out;
}

}  // namespace ids
