// IDS Engine - real road networks: ASAM OpenDRIVE import/export, OpenStreetMap conversion, and
// conversion of a road network into an IDS map (road surfaces with elevation, lane centrelines
// with direction and speed limits), plus a lane-graph route planner used to generate lessons.
//
// Supported OpenDRIVE subset (1.4 to 1.8): planView line/arc/spiral/poly3/paramPoly3,
// elevationProfile, laneOffset, laneSection with left/right lanes, lane width (and border as an
// approximation), lane speed, lane material, road type speed, header offset and geoReference,
// road rule RHT/LHT, signals (traffic lights and the signs IDS knows: stop, give way, no entry,
// speed limit, pedestrian crossing) with controllers. Not used: superelevation/shape, objects,
// junction priorities.
#pragma once
#include <array>
#include <string>
#include <vector>
#include "ids/json.h"
#include "ids/math.h"
#include "ids/xml.h"

namespace ids {
namespace odr {

struct Poly3 {
    double s = 0, a = 0, b = 0, c = 0, d = 0;  // s is the start (absolute or sOffset)
    double eval(double ds) const { return a + ds * (b + ds * (c + ds * d)); }
};

struct Geometry {
    enum class Kind { Line, Arc, Spiral, Poly3, ParamPoly3 } kind = Kind::Line;
    double s = 0, x = 0, y = 0, hdg = 0, length = 0;
    double curvature = 0;                 // arc
    double curvStart = 0, curvEnd = 0;    // spiral
    double a = 0, b = 0, c = 0, d = 0;    // poly3: v(u)
    double aU = 0, bU = 0, cU = 0, dU = 0, aV = 0, bV = 0, cV = 0, dV = 0;  // paramPoly3
    bool normalized = false;              // paramPoly3 pRange="normalized"
    // Pose at distance ds from the geometry start (local heading included).
    void pose(double ds, double& px, double& py, double& phdg) const;
    double curvatureAt(double ds) const;
    // Arc-length table for poly3/paramPoly3 (parameter vs length), built on demand.
    mutable std::vector<double> lenTable;
};

struct LaneSpeed { double sOffset = 0, kph = 0; };

struct Lane {
    int id = 0;
    std::string type = "driving";
    std::vector<Poly3> widths;   // s = sOffset within the section
    bool border = false;         // widths hold <border> records (outer edge t from the centre lane)
    std::vector<LaneSpeed> speeds;
    std::string material;        // surface name if given
};

struct LaneSection {
    double s = 0;
    std::vector<Lane> left;   // ids 1..n, sorted ascending (inner first)
    std::vector<Lane> right;  // ids -1..-n, sorted by |id| ascending (inner first)
};

// A road signal (traffic light or sign). Type codes follow the OpenDRIVE/German catalogue that
// most tools read: 1000001 traffic light, 206 stop, 205 give way, 267 no entry, 274 speed limit
// (value = km/h), 350 pedestrian crossing. Use signalKind() for the IDS control kind.
struct Signal {
    std::string id, name;
    double s = 0, t = 0, zOffset = 0, height = 0;
    std::string orientation = "+";   // "+" governs traffic along +s, "-" against, "none" both ways
    bool dynamic = false;
    std::string country = "OpenDRIVE", type = "-1", subtype = "-1";
    double value = 0;
    std::string unit;
    std::string source;              // provenance, e.g. "OSM node 123" (exported as userData)
};
// IDS control kind of a signal ("signal", "stop", "give_way", "no_entry", "speed_limit",
// "ped_crossing"), or "" for signals IDS does not model.
std::string signalKind(const Signal& s);
// OpenDRIVE type code for an IDS control kind (see Signal).
std::string signalTypeFor(const std::string& kind);

struct Controller {
    std::string id, name;
    std::vector<std::string> signalIds;
};

struct TypeRecord { double s = 0; std::string type = "town"; double speedKph = 0; };

struct Road {
    std::string id, name, junction = "-1";
    double length = 0;
    std::string rule = "RHT";
    std::vector<Geometry> plan;
    std::vector<Poly3> elevation, laneOffset;
    std::vector<LaneSection> sections;
    std::vector<TypeRecord> types;
    std::string osmHighway;  // provenance (OSM import only, informational)
    bool lit = false;        // street lighting along the road (OSM lit=yes)
    std::vector<Signal> signals;

    void refPose(double s, double& x, double& y, double& hdg) const;
    double curvatureAt(double s) const;
    double elevationAt(double s) const;
    double laneOffsetAt(double s) const;
    double sectionEnd(std::size_t i) const { return i + 1 < sections.size() ? sections[i + 1].s : length; }
    // Lateral position (t, left positive) of the outer edge of each lane of a section at road s.
    // Returns pairs (inner t, outer t) in the same order as section.left / section.right.
    void laneEdges(std::size_t sec, double s, std::vector<std::pair<double, double>>& left,
                   std::vector<std::pair<double, double>>& right) const;
};

struct Network {
    std::string name = "road network";
    std::string geoReference;  // PROJ string, if any
    double offX = 0, offY = 0, offZ = 0, offHdg = 0;  // header <offset>
    std::string source;        // free text: where the data came from
    std::string attribution;   // licence attribution that must travel with the data
    std::vector<Road> roads;
    std::vector<std::array<double, 3>> streetLamps;   // x, y (network coordinates), lamp height [m] (OSM highway=street_lamp)
    std::vector<Controller> controllers;   // signal groups (one per signalised junction)
};

Network parse(const XmlNode& root);
Network loadFile(const std::string& path);
std::string toXodr(const Network& net);
void saveXodr(const Network& net, const std::string& path);

}  // namespace odr

struct RoadImportOptions {
    double maxStep = 5.0;          // max sample spacing along a road [m]
    double chordTolerance = 0.02;  // max deviation of the sampled polyline from the curve [m]
    std::string baseSurface = "grass";
    double margin = 60.0;          // ground margin around the network [m]
    bool rebaseElevation = true;   // shift elevations so the lowest road point is z = 0
    Json defaults;                 // speed/surface defaults table (see data/roads/nigeria_defaults.json)
                                   // "signals": { "green_s", "amber_s", "all_red_s" } sets signal timing
};

// Converts a road network into an IDS map JSON (keys: roads, lanes, bounds, extent, geo, ...).
Json roadNetworkToMap(const odr::Network& net, const RoadImportOptions& opt = {});

struct OsmImportOptions {
    bool hasOrigin = false;
    double originLat = 0, originLon = 0;   // projection origin; default: centre of the data
    bool includeTracks = true;             // highway=track (unpaved tracks, ranges, rural access)
    bool includeService = true;            // highway=service (base roads, parking aisles)
    std::vector<std::string> srtmFiles;    // optional SRTM .hgt tiles for elevation
    double elevationStep = 20.0;           // elevation sample spacing along roads [m]
    double elevationSmooth = 150.0;        // width of the square averaging window on SRTM heights [m]
    Json defaults;                         // lane widths, speeds, surfaces by highway class
};

// Converts OpenStreetMap XML (.osm) into an OpenDRIVE network (right-hand traffic).
odr::Network osmToOpenDrive(const XmlNode& osmRoot, const OsmImportOptions& opt = {});

// Transverse Mercator (WGS84) forward/inverse around (lat0, lon0), k0 = 1.
void tmForward(double lat0, double lon0, double lat, double lon, double& x, double& y);
void tmInverse(double lat0, double lon0, double x, double y, double& lat, double& lon);

// SRTM .hgt elevation lookup (1 or 3 arc-second tiles, file names like N10E007.hgt).
class SrtmElevation {
public:
    bool addTile(const std::string& path, std::string* err = nullptr);
    bool empty() const { return tiles_.empty(); }
    bool sample(double lat, double lon, double& h) const;  // bilinear, voids skipped
private:
    struct Tile { int lat0 = 0, lon0 = 0, n = 0; std::vector<short> h; };
    std::vector<Tile> tiles_;
};

// Loads a map for a lesson: .json is read as is; .xodr and .osm are imported with defaults
// (dataDir/roads/nigeria_defaults.json when present).
Json loadMapFile(const std::string& path, const std::string& dataDir = "");
Json loadRoadDefaults(const std::string& dataDir);

// Shortest legal route along the map's lanes through the given waypoints (world XY).
struct RoutePlan {
    bool ok = false;
    std::string error;
    std::vector<Vec3> path;            // densified centreline points to follow
    std::vector<std::string> laneIds;  // lanes used, in order
    double length = 0;
    double minSpeedKph = 0, maxSpeedKph = 0;
    double startHeading = 0, endHeading = 0;
};
RoutePlan planRoute(const Json& map, const std::vector<Vec3>& waypoints, double joinTolerance = 12.0);

// Builds a route-driving lesson JSON from a plan (start pose, autodriver leg, finish box, rules).
Json makeRouteLesson(const RoutePlan& plan, const std::string& id, const std::string& title,
                     const std::string& mapRel, const std::string& vehicleRel, double cruiseKph = 0);

}  // namespace ids
