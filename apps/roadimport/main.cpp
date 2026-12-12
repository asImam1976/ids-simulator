// ids_roadimport - bring real roads into IDS: OpenStreetMap/OpenDRIVE -> IDS map, OSM -> OpenDRIVE,
// and route lessons generated along the lanes of an imported map.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>
#include "ids/roadnet.h"
#include "ids/seasons.h"

using namespace ids;

static void usage() {
    std::printf(
        "ids_roadimport - real road networks for IDS\n\n"
        "  ids_roadimport map   IN.osm|IN.xodr OUT.json [options]   convert to an IDS map\n"
        "  ids_roadimport xodr  IN.osm OUT.xodr [options]           convert OpenStreetMap to OpenDRIVE\n"
        "  ids_roadimport info  MAP                                 summary of a map (.json/.xodr/.osm)\n"
        "  ids_roadimport drainage MAP.json WATER.osm --srtm F.hgt  add/replace the flood-model water layer of a map\n"
        "  ids_roadimport soil  MAP.json sand|clay|laterite         set the ground type used by the seasons\n"
        "  ids_roadimport route MAP --from X,Y --to X,Y [--via X,Y]... --lesson OUT.json [options]\n\n"
        "Import options:\n"
        "  --data DIR            data directory (defaults table at DIR/roads/nigeria_defaults.json; default ./data)\n"
        "  --defaults FILE       use another defaults table\n"
        "  --origin LAT,LON      projection origin for OSM (default: centre of the data)\n"
        "  --srtm FILE.hgt       SRTM elevation tile (repeatable), e.g. N10E007.hgt\n"
        "  --no-tracks           skip highway=track      --no-service   skip highway=service\n"
        "  --xodr FILE           (map) also write the intermediate OpenDRIVE file\n"
        "  --base-surface NAME   ground surface away from roads (default grass)\n"
        "  --name TEXT           map name\n"
        "  --soil NAME           ground type for the seasons: sand, clay or laterite (default; docs/SEASONS.md)\n"
        "  --no-drainage         (OSM + SRTM) skip the rivers/streams layer of the flood model\n"
        "Route options:\n"
        "  --from/--to/--via X,Y      waypoints in map metres;  --from-geo/--to-geo/--via-geo LAT,LON in degrees\n"
        "  --lesson FILE              lesson JSON to write\n"
        "  --id ID  --title TEXT      lesson id and title\n"
        "  --map-ref PATH             map path as the lesson should reference it (relative to the data dir)\n"
        "  --vehicle PATH             vehicle profile (default vehicles/toyota_hilux.json)\n"
        "  --cruise KPH               auto-driver cruise speed (default: 70%% of the lowest limit, 20-50)\n"
        "  --join M                   max gap when joining lane ends at junctions (default 12)\n");
}

static bool parsePair(const std::string& s, double& a, double& b) {
    auto c = s.find(',');
    if (c == std::string::npos) return false;
    a = std::atof(s.substr(0, c).c_str()); b = std::atof(s.substr(c + 1).c_str());
    return true;
}

static bool geoOrigin(const Json& map, double& lat0, double& lon0) {
    std::string g = map["geo"]["geo_reference"].str();
    auto get = [&](const char* k, double& v) {
        auto p = g.find(k); if (p == std::string::npos) return false;
        v = std::atof(g.c_str() + p + std::char_traits<char>::length(k)); return true;
    };
    return g.find("+proj=tmerc") != std::string::npos && get("+lat_0=", lat0) && get("+lon_0=", lon0);
}

int main(int argc, char** argv) {
    if (argc < 3) { usage(); return argc == 2 && (std::string(argv[1]) == "--help" || std::string(argv[1]) == "-h") ? 0 : 2; }
    std::string cmd = argv[1];
    std::vector<std::string> pos;
    std::string dataDir = "data", defaultsPath, xodrOut, lessonPath, id = "route_lesson", title, mapRef, vehicle = "vehicles/toyota_hilux.json";
    std::string baseSurface = "grass", name, soil;
    bool drainage = true;
    double cruise = 0, join = 12;
    OsmImportOptions oo;
    struct WP { bool geo; double a, b; };
    std::vector<WP> from, to, via;
    for (int i = 2; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> std::string { if (i + 1 >= argc) { std::fprintf(stderr, "missing value for %s\n", a.c_str()); std::exit(2); } return argv[++i]; };
        auto wp = [&](std::vector<WP>& v, bool geo) { WP w{geo, 0, 0}; if (!parsePair(next(), w.a, w.b)) { std::fprintf(stderr, "bad coordinate for %s\n", a.c_str()); std::exit(2); } v.push_back(w); };
        if (a == "--data") dataDir = next();
        else if (a == "--defaults") defaultsPath = next();
        else if (a == "--origin") { if (!parsePair(next(), oo.originLat, oo.originLon)) { std::fprintf(stderr, "bad --origin\n"); return 2; } oo.hasOrigin = true; }
        else if (a == "--srtm") oo.srtmFiles.push_back(next());
        else if (a == "--no-tracks") oo.includeTracks = false;
        else if (a == "--no-service") oo.includeService = false;
        else if (a == "--xodr") xodrOut = next();
        else if (a == "--base-surface") baseSurface = next();
        else if (a == "--name") name = next();
        else if (a == "--soil") soil = next();
        else if (a == "--no-drainage") drainage = false;
        else if (a == "--lesson") lessonPath = next();
        else if (a == "--id") id = next();
        else if (a == "--title") title = next();
        else if (a == "--map-ref") mapRef = next();
        else if (a == "--vehicle") vehicle = next();
        else if (a == "--cruise") cruise = std::atof(next().c_str());
        else if (a == "--join") join = std::atof(next().c_str());
        else if (a == "--from") wp(from, false);
        else if (a == "--to") wp(to, false);
        else if (a == "--via") wp(via, false);
        else if (a == "--from-geo") wp(from, true);
        else if (a == "--to-geo") wp(to, true);
        else if (a == "--via-geo") wp(via, true);
        else if (a == "--help" || a == "-h") { usage(); return 0; }
        else if (!a.empty() && a[0] == '-') { std::fprintf(stderr, "unknown option %s\n", a.c_str()); usage(); return 2; }
        else pos.push_back(a);
    }
    try {
        Json defaults = defaultsPath.empty() ? loadRoadDefaults(dataDir) : Json::loadFile(defaultsPath);
        oo.defaults = defaults;
        RoadImportOptions ro; ro.defaults = defaults; ro.baseSurface = baseSurface;
        auto isExt = [](const std::string& p, const char* e) { std::size_t n = std::char_traits<char>::length(e); return p.size() >= n && p.compare(p.size() - n, n, e) == 0; };
        auto loadNet = [&](const std::string& in) {
            if (isExt(in, ".osm")) { auto root = loadXmlFile(in); return osmToOpenDrive(*root, oo); }
            return odr::loadFile(in);
        };
        auto loadAnyMap = [&](const std::string& in) {
            if (isExt(in, ".json")) return Json::loadFile(in);
            return roadNetworkToMap(loadNet(in), ro);
        };

        if (cmd == "map" || cmd == "xodr") {
            if (pos.size() != 2) { usage(); return 2; }
            odr::Network net = loadNet(pos[0]);
            if (!name.empty()) net.name = name;
            if (cmd == "xodr") { odr::saveXodr(net, pos[1]); std::printf("wrote %s (%zu roads)\n", pos[1].c_str(), net.roads.size()); return 0; }
            if (!xodrOut.empty()) { odr::saveXodr(net, xodrOut); std::printf("wrote %s\n", xodrOut.c_str()); }
            Json map = roadNetworkToMap(net, ro);
            if (!soil.empty()) map["soil"] = soilName(soilFromName(soil));
            if (drainage && isExt(pos[0], ".osm") && !oo.srtmFiles.empty()) {
                auto root = loadXmlFile(pos[0]);
                Json d = osmDrainageLayer(*root, map, oo.srtmFiles, oo.elevationSmooth);
                if (d.isObject() && d.has("lines")) {
                    map["drainage"] = d;
                    std::size_t pts = 0; for (auto& l : d["lines"].items()) pts += l["points"].size();
                    std::printf("drainage: %zu water features, %zu water-line points (flood model)\n", d["lines"].size(), pts);
                }
            }
            map.saveFile(pos[1], 1);
            std::printf("wrote %s: %zu roads, %zu lane strips, %zu driving lanes\n", pos[1].c_str(), net.roads.size(), map["roads"].size(), map["lanes"].size());
            if (map.has("attribution")) std::printf("attribution: %s\n", map["attribution"].str().c_str());
            return 0;
        }
        if (cmd == "drainage") {
            if (pos.size() != 2 || oo.srtmFiles.empty()) { usage(); return 2; }
            Json map = Json::loadFile(pos[0]);
            auto root = loadXmlFile(pos[1]);
            Json d = osmDrainageLayer(*root, map, oo.srtmFiles, oo.elevationSmooth);
            if (!d.isObject() || !d.has("lines")) { std::fprintf(stderr, "no water features found (or the map has no geo reference)\n"); return 1; }
            map["drainage"] = d;
            map.saveFile(pos[0], 1);
            std::printf("%s: drainage with %zu water features\n", pos[0].c_str(), d["lines"].size());
            return 0;
        }
        if (cmd == "soil") {
            if (pos.size() != 2) { usage(); return 2; }
            Json map = Json::loadFile(pos[0]);
            map["soil"] = soilName(soilFromName(pos[1]));
            map.saveFile(pos[0], 1);
            std::printf("%s: soil %s\n", pos[0].c_str(), map["soil"].str().c_str());
            return 0;
        }
        if (cmd == "info") {
            if (pos.size() != 1) { usage(); return 2; }
            Json map = loadAnyMap(pos[0]);
            double km = 0, z0 = 1e9, z1 = -1e9;
            std::map<double, int> speeds;
            for (auto& l : map["lanes"].items()) {
                const Json& p = l["points"];
                for (std::size_t i = 1; i < p.size(); ++i) km += std::hypot(p[i][0].num() - p[i - 1][0].num(), p[i][1].num() - p[i - 1][1].num()) / 1000.0;
                speeds[l.get("speed_limit_kph", 0.0)]++;
            }
            for (auto& r : map["roads"].items()) for (auto& p : r["points"].items()) { z0 = std::min(z0, p[2].num()); z1 = std::max(z1, p[2].num()); }
            std::printf("name: %s\nlane strips: %zu\ndriving lanes: %zu (%.2f lane-km)\n", map["name"].str().c_str(), map["roads"].size(), map["lanes"].size(), km);
            const Json& b = map["bounds"];
            if (b.size() == 4) std::printf("bounds: x %.0f..%.0f m, y %.0f..%.0f m\n", b[0].num(), b[2].num(), b[1].num(), b[3].num());
            if (z1 >= z0) std::printf("road elevation range: %.1f m (offset %.1f m)\n", z1 - z0, map["geo"].get("elevation_offset_m", 0.0));
            for (auto& s : speeds) std::printf("speed limit %.0f km/h: %d lanes\n", s.first, s.second);
            if (map.has("soil")) std::printf("soil: %s\n", map["soil"].str().c_str());
            if (map.has("drainage")) {
                std::printf("drainage: %zu water features; share of lane length flooded at stage:", map["drainage"]["lines"].size());
                for (auto& f : floodExposure(map, {0.25, 0.5, 1.0, 1.5, 2.0, 3.0})) std::printf("  %.2g m %.0f%%", f.stage, f.laneShare * 100);
                std::printf("\n");
            }
            if (map["geo"].has("geo_reference")) std::printf("geo reference: %s\n", map["geo"]["geo_reference"].str().c_str());
            if (map.has("attribution")) std::printf("attribution: %s\n", map["attribution"].str().c_str());
            return 0;
        }
        if (cmd == "route") {
            if (pos.size() != 1 || from.empty() || to.empty()) { usage(); return 2; }
            Json map = loadAnyMap(pos[0]);
            double lat0 = 0, lon0 = 0;
            bool hasGeo = geoOrigin(map, lat0, lon0);
            auto toXY = [&](const WP& w) {
                if (!w.geo) return Vec3{w.a, w.b, 0};
                if (!hasGeo) { std::fprintf(stderr, "map has no transverse Mercator geo reference; use X,Y\n"); std::exit(2); }
                double x, y; tmForward(lat0, lon0, w.a, w.b, x, y); return Vec3{x, y, 0};
            };
            std::vector<Vec3> wps{toXY(from[0])};
            for (auto& v : via) wps.push_back(toXY(v));
            wps.push_back(toXY(to[0]));
            RoutePlan plan = planRoute(map, wps, join);
            if (!plan.ok) { std::fprintf(stderr, "route failed: %s\n", plan.error.c_str()); return 1; }
            std::printf("route: %.0f m over %zu lanes, limits %.0f-%.0f km/h, start heading %.1f deg\n",
                        plan.length, plan.laneIds.size(), plan.minSpeedKph, plan.maxSpeedKph, rad2deg(plan.startHeading));
            if (!lessonPath.empty()) {
                if (mapRef.empty()) mapRef = pos[0];
                if (title.empty()) title = "Route drive: " + id;
                Json L = makeRouteLesson(plan, id, title, mapRef, vehicle, cruise);
                L.saveFile(lessonPath, 2);
                std::printf("wrote %s\n", lessonPath.c_str());
            }
            return 0;
        }
        usage();
        return 2;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}
