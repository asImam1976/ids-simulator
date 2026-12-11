// IDS Engine - road editing for the Road Studio: an editable OpenStreetMap-style working document
// (import, merge, draw new roads with junction snapping, delete, retag), map building with SRTM
// elevation from the data folder, and route-lesson creation. All file formats stay standard
// (.osm for the editable source, .xodr and IDS .json for the built map), so a deployed station can
// add roads and lessons without rebuilding the software.
#pragma once
#include <map>
#include <string>
#include <vector>
#include "ids/roadnet.h"

namespace ids {

struct OsmNode { long long id = 0; double lat = 0, lon = 0; std::map<std::string, std::string> tags; };
struct OsmWay { long long id = 0; std::vector<long long> nd; std::map<std::string, std::string> tags; };

class RoadDoc {
public:
    // Loads an .osm file (only highway ways and their nodes are kept).
    bool load(const std::string& path, std::string* err = nullptr);
    bool loadXml(const XmlNode& root, std::string* err = nullptr);
    // New empty area centred on (lat, lon); halfSizeM sets the nominal bounds.
    void createBlank(double lat, double lon, double halfSizeM = 1000);
    // Adds the highway ways of another .osm file (same-id objects are taken once).
    bool merge(const std::string& path, std::string* err = nullptr);
    bool save(const std::string& path, std::string* err = nullptr) const;
    std::string toXml() const;

    // Projection: transverse Mercator centred on the bounds centre (stable while editing).
    double originLat() const { return 0.5 * (minLat_ + maxLat_); }
    double originLon() const { return 0.5 * (minLon_ + maxLon_); }
    Vec3 toXY(double lat, double lon) const;
    void toLatLon(const Vec3& p, double& lat, double& lon) const;
    Vec3 nodeXY(long long id) const;

    // Adds a road through the given map points. Points within `snap` metres of an existing node
    // reuse it; points within `snap` of an existing road get a new junction node inserted into
    // that road. Returns the new way id (negative, as for unsaved OSM objects) or 0 on failure.
    long long addRoad(const std::vector<Vec3>& pts, const std::map<std::string, std::string>& tags, double snap = 6.0);
    bool deleteWay(long long id);
    bool setTags(long long id, const std::map<std::string, std::string>& tags);
    // Nearest way within tol metres of (x, y), or 0.
    long long wayAt(double x, double y, double tol = 8.0) const;
    // Where a click would snap: existing node, point on a road, or the point itself.
    Vec3 snapPoint(const Vec3& p, double snap, int* kind = nullptr) const;  // kind: 0 none, 1 node, 2 road

    // Traffic signals and signs as standard OSM node tags (highway=traffic_signals, highway=stop,
    // highway=give_way, highway=crossing + crossing=zebra, traffic_sign=no_entry,
    // traffic_sign=maxspeed + maxspeed=N, with direction=forward|backward). The control is put on the
    // nearest road within `snap` metres: on its nearest node within 3 m, else on a new node inserted
    // into the road. A control on a junction node governs every approach to that junction.
    // Returns the node id, or 0 when no road is near.
    long long addControl(const Vec3& p, const std::map<std::string, std::string>& tags, double snap = 10.0);
    bool removeControl(long long nodeId);              // removes the control tags (the node stays)
    std::vector<long long> controlNodes() const;      // nodes that carry a control
    long long controlAt(double x, double y, double tol = 6.0) const;
    // Travel heading of the road through a node (direction of the first way that contains it) and
    // whether the node is a junction (shared by two or more roads, or a road end).
    bool nodeInfo(long long nodeId, double& heading, bool& junction) const;
    static bool isControlTag(const std::string& key);

    const std::vector<OsmWay>& ways() const { return ways_; }
    const OsmWay* way(long long id) const;
    const std::map<long long, OsmNode>& nodes() const { return nodes_; }
    bool empty() const { return ways_.empty(); }
    bool dirty() const { return dirty_; }
    void markSaved() { dirty_ = false; }

    // Builds the OpenDRIVE network (elevation from the given SRTM tiles, if any cover the area).
    odr::Network network(const Json& defaults, const std::vector<std::string>& srtmFiles, bool tracks = true, bool service = true) const;

private:
    long long newId() { return --minId_; }
    std::map<long long, OsmNode> nodes_;
    std::vector<OsmWay> ways_;
    double minLat_ = 0, minLon_ = 0, maxLat_ = 0, maxLon_ = 0;
    long long minId_ = 0;
    bool dirty_ = false;
};

// SRTM tiles in a folder (e.g. data/elevation) that overlap a lat/lon box.
std::vector<std::string> findSrtmTiles(const std::string& dir, double minLat, double minLon, double maxLat, double maxLon);

// A Road Studio project: data/maps/osm/<name>.osm (editable source) -> data/maps/<name>.json and
// data/maps/<name>.xodr, with elevation from data/elevation/*.hgt.
struct StudioBuild {
    bool ok = false;
    std::string error, mapPath, xodrPath;
    Json map;
    int roads = 0, lanes = 0, srtmTiles = 0;
};
StudioBuild buildStudioMap(const RoadDoc& doc, const std::string& dataDir, const std::string& name, bool writeFiles = true);

// Safe file-name stem from free text (letters, digits, '_').
std::string studioName(const std::string& text);

}  // namespace ids
