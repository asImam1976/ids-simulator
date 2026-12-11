// IDS viewer - procedural vehicle models.
//
// Every model is generated at start-up from the vehicle profile (length, width, height, body
// sections, axle positions, tyre sizes, driver eye and mirror points), so the drawn body always
// matches the simulated dimensions. Body shells are lofted from cross-sections with wheel-arch
// cut-outs, window glass, panel seams, lamps and dust baked into a material texture; wheels are
// separate meshes that steer, spin and follow the suspension; the cab interior (dashboard,
// pillars, door cards, headliner, seats, steering wheel and gauges) is drawn in the driver view.
// The shell follows the soft-body lattice on the GPU, so crash deformation stays visible.
//
// Shapes are original and generic (no manufacturer logos, badges or copied assets). A vehicle
// JSON may add "render": {"style": "pickup|suv|van|bus|truck|sedan|tractor|flatbed", "colour": [r,g,b],
// "metallic": 0..1} (a flatbed may add "container": true and "container_colour", drawn while laden) to choose the body style and paint; otherwise both come from the id.
#pragma once
#include <map>
#include <memory>
#include <string>
#include "ids/session.h"
#include "render_fx.h"

namespace ids_render {

struct VehicleVisual;

class VehicleArt {
public:
    VehicleArt();
    ~VehicleArt();
    void init(int quality) { quality_ = quality; }
    // A trainee vehicle. interior = driver's seat view (cab interior drawn, own shell seen from inside).
    void drawVehicle(Renderer& r, const ids::Vehicle& v, bool interior, double time);
    // AI traffic and pedestrians of the session within 'range' metres of 'eye' (world coordinates);
    // with a non-zero 'fwd' (horizontal view direction) objects behind the camera are skipped.
    void drawTraffic(Renderer& r, const ids::Session& s, double time, const ids::Vec3& eye, const ids::Vec3& fwd, double range);
    // Traffic signals, road signs and their road markings (stop lines, give-way lines, zebra
    // crossings). Signal aspects at `signalTime` (the simulation time; the host's when joined).
    void drawControls(Renderer& r, const ids::Terrain& t, double signalTime, double time, const ids::Vec3& eye, const ids::Vec3& fwd, double range);
    void clear();
    // Driver's hatch drawn open on this vehicle (hatch-up view); nullptr = all closed.
    void setHatchOpen(const ids::Vehicle* v) { hatchOpenFor_ = v; }

private:
    struct ControlsMeshes;
    std::unique_ptr<ControlsMeshes> ctl_;
    const ids::Terrain* ctlTerrain_ = nullptr;
    std::size_t ctlCount_ = 0;
    VehicleVisual& visualFor(const ids::Vehicle& v);
    void drawBody(Renderer& r, const ids::Vehicle& v, bool interior, double time, const ids::Vehicle& lampsFrom);
    VehicleVisual& trafficVisual(int kind);
    std::map<std::string, std::unique_ptr<VehicleVisual>> cache_;
    std::map<int, std::unique_ptr<VehicleVisual>> traffic_;
    struct PedMesh;
    std::unique_ptr<PedMesh> ped_;
    struct HazardMesh;                 // animals, checkpoint drums and pole, potholes, water (docs/HAZARDS.md)
    std::unique_ptr<HazardMesh> hz_;
    void drawHazards(Renderer& r, const ids::Session& s, const ids::Vec3& eye, const ids::Vec3& fwd, double range);
    int quality_ = 2;
    const ids::Vehicle* hatchOpenFor_ = nullptr;
};

}  // namespace ids_render
