// IDS Engine - terrain, surfaces, road network and static obstacles.
#pragma once
#include <string>
#include <unordered_map>
#include <vector>
#include "ids/controls.h"
#include "ids/json.h"
#include "ids/math.h"
#include "ids/seasons.h"

namespace ids {

// Sand was added after Mud so the numeric values of older surfaces (station packets, recordings) do not change.
enum class Surface { Asphalt = 0, Concrete, Gravel, Dirt, Grass, Mud, Sand, Count };
const char* surfaceName(Surface s);
Surface surfaceFromName(const std::string& n);

struct SurfaceProps {
    double mu;          // peak friction scale (dry)
    double muWetScale;  // multiplier when wet
    double rolling;     // rolling resistance coefficient
    double roughness;   // vertical noise amplitude [m] for unsealed surfaces
    double sinkage;     // soft-soil rolling resistance added at a 200 kPa tyre (soft ground only, docs/OFFROAD.md)
};
// Extra rolling resistance coefficient of a tyre at `pressureKpa` on soft ground (sand, mud):
// lower pressure gives a longer, wider footprint and less sinkage. PROVISIONAL, see docs/OFFROAD.md.
double softSoilRolling(Surface s, bool wet, double pressureKpa);
SurfaceProps surfaceProps(Surface s);

// Oriented rectangle on the ground plane.
struct OrientedRect {
    Vec3 center;          // z ignored
    double heading = 0;   // rad, direction of the local +x (length) axis
    double length = 10, width = 10;
    bool contains(double x, double y) const;
    // Local coordinates (s along length from centre, t across).
    void toLocal(double x, double y, double& s, double& t) const;
};

// A road ramp/hill: rises at `grade` over `rise` metres of length, flat top, then descends.
struct Ramp {
    OrientedRect area;      // footprint; length axis is the uphill direction
    double grade = 0.1;     // rise/run
    double upLength = 20;   // run of the uphill section
    double topLength = 10;  // flat plateau
    double downLength = 20; // run of the downhill section (same grade)
    double sideFade = 3.0;  // width over which the ramp blends into the ground at its sides [m]
                            // (long fades make side slopes that can be driven onto from the side)
    double heightAt(double x, double y) const;
};

struct SurfaceZone {
    OrientedRect area;
    Surface surface = Surface::Asphalt;
    bool wet = false;
};

// Water crossing (ford): a basin dug into the ground under `area`, `depth` deep in the middle with
// banks `bank` metres long on every side. The water surface is at the surrounding ground level, so
// the water depth at a point equals how far the ground there is dug down (docs/OFFROAD.md).
struct WaterBody {
    std::string id;
    OrientedRect area;
    double depth = 0.6;        // water depth over the flat bed [m]
    double bank = 4.0;         // length of the entry/exit and side banks [m]
    Surface bed = Surface::Mud;
    double dipAt(double x, double y) const;   // how far the ground is dug down at (x, y) [m], 0 outside
};

// Pothole: a hole in the road surface. Only tyres see it (Terrain::potholeDip), with the dip a
// wheel of radius R can reach into a hole of this size.
struct Pothole {
    std::string id;
    Vec3 center;
    double radius = 0.45;      // [m]
    double depth = 0.12;       // [m]
};

// Lane centreline polyline with a width. Used for rendering markings and lane-position scoring.
struct Lane {
    std::string id;
    std::vector<Vec3> points;  // z ignored
    double width = 3.5;
    double speedLimitKph = 50;
    // Signed lateral offset of (x,y) from the centreline (left positive) and distance along.
    bool project(double x, double y, double& lateral, double& along, double& headingOut) const;
};

// Paved or unpaved strip that follows a polyline (one per lane of an imported road network).
// Points carry their elevation (z) and the full strip width at that point.
struct RoadStrip {
    std::string id;
    Surface surface = Surface::Asphalt;
    bool wet = false;
    bool lit = false;          // street lighting along this road (OSM lit=yes)
    std::vector<Vec3> points;
    std::vector<double> widths;
};

// A street lamp from map data (OSM highway=street_lamp nodes, Road Studio, OpenDRIVE poles).
struct StreetLight {
    Vec3 pos;                  // foot of the pole (z = ground)
    double height = 8.0;       // lamp height [m]
};

struct Obstacle {
    enum class Kind { Cone, Box } kind = Kind::Cone;
    std::string id;
    OrientedRect area;     // footprint; for cones length=width=diameter
    double height = 0.7;
};

class Terrain {
public:
    void load(const Json& map);
    void clear();

    double height(double x, double y) const;
    Vec3 normal(double x, double y) const;
    Surface surface(double x, double y) const;
    bool isWet(double x, double y) const;
    bool mapWet(double x, double y) const;      // wet by the map itself (wet zones and strips), whatever the weather
    double friction(double x, double y) const;  // combined mu scale incl. wetness
    double rolling(double x, double y) const;
    // Standing water on sealed surfaces at (x, y) [mm] (aquaplaning; see vehicle.cpp).
    double waterFilm(double x, double y) const;
    // Water crossings and flood water: depth of water over the ground at (x, y) [m] (0 on dry land).
    // The water surface is at height(x, y) + waterDepth(x, y).
    double waterDepth(double x, double y) const;
    // True when there is any water on the map (fords, or a flood stage over a map with drainage).
    bool hasWater() const { return !water_.empty() || (floodStage_ > 0 && !drainage_.empty()); }

    // ---- seasons (docs/SEASONS.md)
    // Dry season: on sandy soil unsealed roads and open ground are loose sand. Rainy season: the
    // ground is soaked (unsealed surfaces always wet) and on clay or laterite dirt turns to mud.
    void setSeason(Season s) { season_ = s; }
    Season season() const { return season_; }
    Soil soil() const { return soil_; }
    // Flood stage [m] above the drainage water line (HAND model); 0 = no flood.
    void setFloodStage(double m) { floodStage_ = m < 0 ? 0 : m; }
    double floodStage() const { return floodStage_; }
    bool hasDrainage() const { return !drainage_.empty(); }
    // Height above nearest drainage [m] (1e9 when no water feature is within reach).
    double hand(double x, double y) const;
    // Flood water depth at (x, y) for the current stage [m].
    double floodDepth(double x, double y) const;
    // The surface a raw map surface becomes in the current season on this map's soil.
    Surface seasonal(Surface raw) const;
    const std::vector<WaterBody>& water() const { return water_; }
    // Potholes: extra drop of a tyre of radius `wheelRadius` whose contact point is at (x, y) [m].
    double potholeDip(double x, double y, double wheelRadius) const;
    const std::vector<Pothole>& potholes() const { return potholes_; }
    void addPothole(const Pothole& p) { potholes_.push_back(p); }
    // Removes potholes whose id starts with `prefix` (hazards placed by a lesson or the instructor).
    void removePotholes(const std::string& prefix);
    // True near a street lamp or on a road tagged as lit.
    bool lit(double x, double y) const;

    // Road wetness for the whole map, 0 dry .. 1 soaked (driven by Environment each tick).
    // Wet zones and wet road strips of the map are always fully wet.
    void setWetness(double w) { wetness_ = w < 0 ? 0 : (w > 1 ? 1 : w); }
    double wetness() const { return wetness_; }
    void setWaterFilm(double mm) { waterFilm_ = mm < 0 ? 0 : mm; }
    void setGlobalWet(bool w) { wetness_ = w ? 1.0 : 0.0; }
    bool globalWet() const { return wetness_ >= 0.5; }
    const std::vector<StreetLight>& streetLights() const { return lights_; }

    const std::vector<Lane>& lanes() const { return lanes_; }
    const std::vector<Obstacle>& obstacles() const { return obstacles_; }
    const std::vector<SurfaceZone>& zones() const { return zones_; }
    const std::vector<Ramp>& ramps() const { return ramps_; }
    const std::vector<RoadStrip>& roads() const { return roads_; }
    // Traffic signals and signs (map "controls"); mutable for the instructor's signal override.
    const TrafficControls& controls() const { return controls_; }
    TrafficControls& controls() { return controls_; }
    // Map bounds (imported road networks); false if the map does not define them.
    bool bounds(double& x0, double& y0, double& x1, double& y1) const {
        x0 = bounds_[0]; y0 = bounds_[1]; x1 = bounds_[2]; y1 = bounds_[3]; return hasBounds_;
    }
    double extent() const { return extent_; }
    Surface baseSurface() const { return base_; }
    const std::string& name() const { return name_; }
    const Json& raw() const { return raw_; }

private:
    Json raw_;
    std::string name_ = "flat";
    double extent_ = 500;  // half-size of the playable square
    Surface base_ = Surface::Asphalt;
    double wetness_ = 0, waterFilm_ = 0;
    double localWetness(double x, double y) const;   // 1 inside wet zones/strips, else wetness_
    std::vector<StreetLight> lights_;
    std::vector<WaterBody> water_;
    Season season_ = Season::None;
    Soil soil_ = Soil::Laterite;
    double floodStage_ = 0, drainageReach_ = 1500;
    std::vector<Vec3> drainage_;                                   // water-line points (x, y, water level z)
    std::unordered_map<long long, std::vector<int>> drainGrid_;    // 100 m cells -> drainage point indices
    double handExact(double x, double y) const;
    mutable std::unordered_map<long long, std::vector<float>> handTiles_;
    Surface rawSurface(double x, double y) const;
    std::vector<Pothole> potholes_;
    std::vector<Ramp> ramps_;
    std::vector<SurfaceZone> zones_;
    std::vector<Lane> lanes_;
    std::vector<Obstacle> obstacles_;
    TrafficControls controls_;
    // Imported road strips and their spatial index (uniform grid of segment references).
    struct NearRoad { int strip; double dEdge; double z; };
    void indexRoads();
    int nearRoads(double x, double y, double radius, NearRoad* out, int maxOut) const;
    double roadGroundHeight(double x, double y) const;   // exact blend (slow)
    double cachedRoadHeight(double x, double y) const;   // bilinear over a lazily built 2 m grid
    std::vector<RoadStrip> roads_;
    std::unordered_map<long long, std::vector<std::pair<int, int>>> roadGrid_;
    mutable std::unordered_map<long long, std::vector<double>> heightTiles_;
    double groundHeight_ = 0;
    bool hasBounds_ = false;
    double bounds_[4] = {0, 0, 0, 0};
};

}  // namespace ids
