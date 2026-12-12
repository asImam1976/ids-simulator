// IDS Engine - seasons: Sahel dry season (loose sand), rainy season (mud, soaked ground) and river
// flooding. See docs/SEASONS.md.
//
// Nothing here is drawn by hand. Where water lies in a flood comes from the map's real data:
//  * the rivers, streams, drains, lakes and wetlands of the OpenStreetMap export, and
//  * SRTM elevation (the same smoothed heights the roads use).
// At import, every water feature is sampled every 25 m and given the height of its water line (the
// lowest ground within 100 m). In the simulator, a point's "height above nearest drainage" (HAND,
// a standard flood-mapping index; Renno et al. 2008, Nobre et al. 2011) is its ground height minus
// the water line of the nearest water feature. A flood stage of S metres puts S - HAND metres of
// water on every point whose HAND is below S. This is a model, not an observed flood extent:
// calibrate the stage against real flood reports for the place before using it for assessment.
#pragma once
#include <string>
#include <vector>
#include "ids/json.h"
#include "ids/xml.h"

namespace ids {

enum class Season { None = 0, Dry, Rainy };
const char* seasonName(Season s);
bool seasonFromName(const std::string& n, Season& out);   // "none"/"", "dry", "rainy" (also "wet")

// What the ground of a map is made of (map key "soil"). It decides what unsealed roads and open
// ground turn into with the seasons:
//   sand      (Sahel, Chad Basin)      dirt/gravel/grass -> loose sand all year (firmer when wet)
//   clay      (Niger Delta alluvium)   dirt/grass -> mud in the rainy season
//   laterite  (most of Nigeria)        dirt -> mud in the rainy season (default)
enum class Soil { Laterite = 0, Sand, Clay };
const char* soilName(Soil s);
Soil soilFromName(const std::string& n);

// Builds the map's "drainage" block from the water features of an OpenStreetMap file:
//   {"source", "reach_m", "lines": [{"id", "kind", "name", "points": [[x, y, z], ...]}]}
// x/y use the map's own transverse Mercator projection (map.geo.geo_reference) and z its elevation
// offset, so z is directly comparable with road heights. Needs SRTM tiles; returns an empty object
// when the map has no geo reference, no tiles were given or the file has no water features.
// `smoothM` must match the import's elevation smoothing (OsmImportOptions::elevationSmooth).
Json osmDrainageLayer(const XmlNode& osmRoot, const Json& map, const std::vector<std::string>& srtmFiles,
                      double smoothM = 150.0, double reachM = 1500.0);

// Statistics for a map with drainage: share of driving-lane length whose HAND is below each stage.
// Used by ids_roadimport info and the tests to choose and check flood stages.
struct FloodStats { double stage; double laneShare; };
std::vector<FloodStats> floodExposure(const Json& map, const std::vector<double>& stages);

}  // namespace ids
