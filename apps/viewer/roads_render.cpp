#include "roads_render.h"
#include <cmath>
#include <set>
#include <string>
#include <vector>

using namespace ids;

namespace {

Vector3 V(const Vec3& p) { return {static_cast<float>(p.x), static_cast<float>(p.z), static_cast<float>(-p.y)}; }

struct MeshBuilder {
    std::vector<float> v, n;
    std::vector<unsigned char> c;
    void vert(const Vector3& p, Color col) {
        v.insert(v.end(), {p.x, p.y, p.z}); n.insert(n.end(), {0.f, 1.f, 0.f});
        c.insert(c.end(), {col.r, col.g, col.b, col.a});
    }
    // quad a-b-c-d counter-clockwise seen from above
    void quad(const Vector3& a, const Vector3& b, const Vector3& cc, const Vector3& d, Color col) {
        vert(a, col); vert(b, col); vert(cc, col);
        vert(a, col); vert(cc, col); vert(d, col);
    }
};

// Ribbon between two lateral offsets (left positive) of a polyline, draped on the terrain.
void ribbon(MeshBuilder& mb, const Terrain& t, const std::vector<Vec3>& pts, double tA, double tB, double lift, Color col,
            double dashOn = 0, double dashOff = 0) {
    double acc = 0;
    for (std::size_t i = 1; i < pts.size(); ++i) {
        Vec3 a = pts[i - 1], b = pts[i];
        Vec3 d{b.x - a.x, b.y - a.y, 0};
        double len = d.length();
        if (len < 1e-6) continue;
        Vec3 dir = d / len, left{-dir.y, dir.x, 0};
        double s0 = 0;
        while (s0 < len) {
            double s1 = len;
            bool on = true;
            if (dashOn > 0) {
                double period = dashOn + dashOff, ph = std::fmod(acc + s0, period);
                on = ph < dashOn;
                s1 = std::min(len, s0 + (on ? dashOn - ph : period - ph));
            }
            if (on) {
                Vec3 p0 = a + dir * s0, p1 = a + dir * s1;
                auto P = [&](const Vec3& p, double off) {
                    Vec3 q = p + left * off;
                    return V({q.x, q.y, t.height(q.x, q.y) + lift});
                };
                // tA is the left edge, tB the right edge
                mb.quad(P(p0, tB), P(p1, tB), P(p1, tA), P(p0, tA), col);
            }
            s0 = s1 + 1e-9;
        }
        acc += len;
    }
}

}  // namespace

void groundMeshRegion(const Terrain& t, double& x0, double& x1, double& y0, double& y1, double& step) {
    if (t.bounds(x0, y0, x1, y1)) {
        double area = (x1 - x0) * (y1 - y0);
        step = std::max(2.0, std::sqrt(area / 200000.0));
        return;
    }
    x0 = -200; x1 = 280; y0 = -90; y1 = 110; step = 2.0;
}

bool buildRoadModel(const Terrain& t, Color (*surfaceColor)(Surface, bool), Model& out) {
    if (t.roads().empty()) return false;
    MeshBuilder mb;
    for (const auto& r : t.roads()) {
        // per-segment widths vary slowly; use the mean width of each segment
        Surface sf = t.seasonal(r.surface);
        bool soaked = t.season() == Season::Rainy && sf != Surface::Asphalt && sf != Surface::Concrete;
        Color col = surfaceColor(sf, r.wet || soaked)   /* weather wetness is drawn by the shader */;
        for (std::size_t i = 1; i < r.points.size(); ++i) {
            std::vector<Vec3> seg{r.points[i - 1], r.points[i]};
            double w = 0.5 * (r.widths[i - 1] + r.widths[i]);
            ribbon(mb, t, seg, w / 2 + 0.02, -w / 2 - 0.02, 0.025, col);
        }
    }
    // Lane markings: centre/lane lines dashed, carriageway edge solid. A lane's right edge is a
    // lane line when the next lane outwards in the same section is also a driving lane.
    std::set<std::string> lanesById;
    for (auto& l : t.raw()["lanes"].items()) lanesById.insert(l.get("id", ""));
    const Json& rawLanes = t.raw()["lanes"];
    const Color white{235, 235, 230, 255};
    for (std::size_t li = 0; li < t.lanes().size() && li < rawLanes.size(); ++li) {
        const Lane& ln = t.lanes()[li];
        const Json& lj = rawLanes[li];
        std::string id = lj.get("id", "");
        int laneNo = static_cast<int>(lj.get("lane", 0.0));
        std::string prefix = id.substr(0, id.find_last_of('_') + 1);
        int outward = laneNo < 0 ? laneNo - 1 : laneNo + 1;
        bool rightIsLaneLine = lanesById.count(prefix + std::to_string(outward)) > 0;
        double hw = ln.width / 2;
        // left edge: dashed (centre line of a two-way road, or lane line), only drawn by the inner lane
        int inward = laneNo < 0 ? laneNo + 1 : laneNo - 1;
        bool innerExists = inward != 0 && lanesById.count(prefix + std::to_string(inward)) > 0;
        if (!innerExists) {
            bool oneway = lanesById.count(prefix + std::to_string(-laneNo)) == 0;
            if (oneway) ribbon(mb, t, ln.points, hw - 0.05, hw - 0.17, 0.035, white);       // solid left edge
            else ribbon(mb, t, ln.points, hw + 0.06, hw - 0.06, 0.035, white, 3.0, 6.0);    // dashed centre line
        }
        if (rightIsLaneLine) ribbon(mb, t, ln.points, -hw + 0.06, -hw - 0.06, 0.035, white, 3.0, 9.0);
        else ribbon(mb, t, ln.points, -hw + 0.17, -hw + 0.05, 0.035, white);               // solid edge line
    }
    if (mb.v.empty()) return false;
    Mesh m{};
    m.vertexCount = static_cast<int>(mb.v.size() / 3);
    m.triangleCount = m.vertexCount / 3;
    m.vertices = static_cast<float*>(MemAlloc(static_cast<unsigned int>(sizeof(float) * mb.v.size())));
    m.normals = static_cast<float*>(MemAlloc(static_cast<unsigned int>(sizeof(float) * mb.n.size())));
    m.colors = static_cast<unsigned char*>(MemAlloc(static_cast<unsigned int>(mb.c.size())));
    std::copy(mb.v.begin(), mb.v.end(), m.vertices);
    std::copy(mb.n.begin(), mb.n.end(), m.normals);
    std::copy(mb.c.begin(), mb.c.end(), m.colors);
    UploadMesh(&m, false);
    out = LoadModelFromMesh(m);
    return true;
}
