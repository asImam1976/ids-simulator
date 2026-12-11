// ids_roadstudio - Road Studio: add real or new roads and route lessons to a deployed IDS station
// without rebuilding the software.
//
//  * Import: drop an OpenStreetMap export (.osm), an OpenDRIVE file (.xodr) or an SRTM elevation
//    tile (.hgt) onto the window, or start a blank area at a latitude/longitude.
//  * Draw roads: click points on the map; ends and crossings snap onto existing roads and become
//    junctions. Set the class, lanes, one-way, speed limit, surface and name. Delete or retag roads.
//  * Build: the editable source is kept as data/maps/osm/<name>.osm; the drivable map is written to
//    data/maps/<name>.json and data/maps/<name>.xodr, with elevation from data/elevation/*.hgt.
//  * Route lessons: click start, via points and end; the route follows lanes legally (one-way
//    streets, keep right). Save writes data/lessons/<id>.json, which driver stations and the
//    instructor station list straight away.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "raylib.h"
#define RAYGUI_IMPLEMENTATION
#include "raygui.h"

#include "ids/roadedit.h"
#include "ids/roadnet.h"

using namespace ids;
namespace fs = std::filesystem;

// ------------------------------------------------------------------------------------- style
static Font gFont; static bool gHaveFont = false;
static const Color kBg = {24, 27, 33, 255}, kPanel = {33, 37, 45, 255}, kText = {225, 228, 234, 255}, kDim = {150, 156, 168, 255};
static const Color kAccent = {90, 160, 255, 255}, kGood = {70, 200, 110, 255}, kBad = {235, 80, 70, 255}, kWarn = {245, 180, 60, 255};
static const Color kGround = {58, 74, 50, 255};

static void text(const std::string& s, float x, float y, float size, Color c) {
    if (gHaveFont) DrawTextEx(gFont, s.c_str(), {x, y}, size, 0.5f, c); else DrawText(s.c_str(), static_cast<int>(x), static_cast<int>(y), static_cast<int>(size), c);
}
static void applyStyle() {
    const char* fonts[] = {"C:/Windows/Fonts/segoeui.ttf", "C:/Windows/Fonts/arial.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
                           "/usr/share/fonts/TTF/DejaVuSans.ttf", "/System/Library/Fonts/Supplemental/Arial.ttf"};
    for (auto* f : fonts) if (FileExists(f)) { gFont = LoadFontEx(f, 40, nullptr, 0); if (gFont.texture.id) { SetTextureFilter(gFont.texture, TEXTURE_FILTER_BILINEAR); gHaveFont = true; GuiSetFont(gFont); break; } }
    auto hex = [](Color c) { return static_cast<int>((unsigned(c.r) << 24) | (unsigned(c.g) << 16) | (unsigned(c.b) << 8) | unsigned(c.a)); };
    GuiSetStyle(DEFAULT, TEXT_SIZE, 17); GuiSetStyle(DEFAULT, TEXT_SPACING, 0);
    GuiSetStyle(DEFAULT, BACKGROUND_COLOR, hex(kPanel));
    GuiSetStyle(DEFAULT, BASE_COLOR_NORMAL, hex({48, 54, 65, 255})); GuiSetStyle(DEFAULT, BORDER_COLOR_NORMAL, hex({70, 78, 92, 255}));
    GuiSetStyle(DEFAULT, TEXT_COLOR_NORMAL, hex(kText));
    GuiSetStyle(DEFAULT, BASE_COLOR_FOCUSED, hex({58, 72, 92, 255})); GuiSetStyle(DEFAULT, BORDER_COLOR_FOCUSED, hex(kAccent)); GuiSetStyle(DEFAULT, TEXT_COLOR_FOCUSED, hex(kText));
    GuiSetStyle(DEFAULT, BASE_COLOR_PRESSED, hex({40, 90, 160, 255})); GuiSetStyle(DEFAULT, BORDER_COLOR_PRESSED, hex(kAccent)); GuiSetStyle(DEFAULT, TEXT_COLOR_PRESSED, hex(WHITE));
    GuiSetStyle(DEFAULT, BASE_COLOR_DISABLED, hex({38, 42, 50, 255})); GuiSetStyle(DEFAULT, TEXT_COLOR_DISABLED, hex(kDim));
    GuiSetStyle(DEFAULT, LINE_COLOR, hex({70, 78, 92, 255}));
}

static Color surfaceColor(const std::string& s) {
    if (s == "asphalt") return {78, 80, 86, 255};
    if (s == "concrete") return {150, 150, 145, 255};
    if (s == "gravel") return {150, 135, 112, 255};
    if (s == "dirt") return {150, 105, 65, 255};
    if (s == "mud") return {100, 78, 50, 255};
    if (s == "sand") return {196, 170, 120, 255};
    return {90, 130, 60, 255};
}

// ------------------------------------------------------------------------------------- app state
struct TextField { char buf[128] = {0}; bool edit = false; void set(const std::string& s) { std::snprintf(buf, sizeof buf, "%s", s.c_str()); } std::string str() const { return buf; } };

static const char* kClasses[] = {"residential", "tertiary", "secondary", "primary", "trunk", "unclassified", "service", "track"};
static const char* kClassList = "residential;tertiary;secondary;primary;trunk;unclassified;service;track";
static const char* kSurfaces[] = {"asphalt", "concrete", "gravel", "laterite", "dirt"};
static const char* kSurfaceList = "asphalt;concrete;gravel;laterite;dirt";

struct App {
    std::string dataDir = "data";
    std::string name;            // project name (file stem)
    bool editable = false;       // .osm project (xodr projects: view + route only)
    RoadDoc doc;
    Json map;                    // built map (in memory)
    bool haveMap = false;
    int srtmTiles = 0;
    std::string status = "Drop a .osm, .xodr or .hgt file here, open a project, or start a new area.";
    Color statusColor = kDim;

    // view
    double cx = 0, cy = 0, scale = 1.0;
    bool dragging = false; Vector2 dragStart{}; double dragCx = 0, dragCy = 0;

    // modes: 0 view, 1 draw, 2 delete, 3 route, 4 signs
    int mode = 0;
    std::vector<Vec3> draft;
    int cls = 0, surface = 0, lanes = 1; bool oneway = false; TextField speed, roadName;
    bool clsEdit = false, surfEdit = false, lanesEdit = false;
    long long selected = 0;

    // signs mode: traffic signals and signs as OSM node tags
    int ctlKind = 0, ctlDir = 0; bool ctlKindEdit = false;
    TextField ctlSpeed, ctlSource;
    long long ctlSelected = 0;

    std::vector<Vec3> waypoints;
    RoutePlan plan;
    TextField lessonTitle, cruise;
    std::vector<std::string> vehicles; int vehicle = 0; bool vehEdit = false;

    // project panel
    std::vector<std::string> projects; int projScroll = 0, projActive = -1;
    TextField newLat, newLon, newName, importPath;
    bool mergeImport = false;

    void say(const std::string& s, Color c = kText) { status = s; statusColor = c; std::printf("%s\n", s.c_str()); }
};

static std::string osmPath(const App& a, const std::string& n) { return a.dataDir + "/maps/osm/" + n + ".osm"; }

static void scanProjects(App& a) {
    a.projects.clear();
    std::error_code ec;
    for (auto& e : fs::directory_iterator(a.dataDir + "/maps/osm", ec)) if (e.path().extension() == ".osm") a.projects.push_back(e.path().stem().string());
    for (auto& e : fs::directory_iterator(a.dataDir + "/maps", ec)) {
        if (e.path().extension() != ".xodr") continue;
        std::string n = e.path().stem().string();
        if (std::find(a.projects.begin(), a.projects.end(), n) == a.projects.end()) a.projects.push_back(n + " (OpenDRIVE)");
    }
    std::sort(a.projects.begin(), a.projects.end());
    a.vehicles.clear();
    for (auto& e : fs::directory_iterator(a.dataDir + "/vehicles", ec)) if (e.path().extension() == ".json") a.vehicles.push_back(e.path().stem().string());
    std::sort(a.vehicles.begin(), a.vehicles.end());
}

static void fitView(App& a, float w, float h) {
    double x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9;
    if (a.editable) for (auto& n : a.doc.nodes()) { Vec3 p = a.doc.nodeXY(n.first); x0 = std::min(x0, p.x); x1 = std::max(x1, p.x); y0 = std::min(y0, p.y); y1 = std::max(y1, p.y); }
    else if (a.haveMap) for (auto& l : a.map["lanes"].items()) for (auto& p : l["points"].items()) { x0 = std::min(x0, p[0].num()); x1 = std::max(x1, p[0].num()); y0 = std::min(y0, p[1].num()); y1 = std::max(y1, p[1].num()); }
    if (x1 < x0) { x0 = y0 = -300; x1 = y1 = 300; }
    a.cx = 0.5 * (x0 + x1); a.cy = 0.5 * (y0 + y1);
    a.scale = std::min(w / std::max(50.0, (x1 - x0) * 1.1), h / std::max(50.0, (y1 - y0) * 1.1));
}

static void rebuild(App& a, bool write) {
    if (!a.editable) return;
    StudioBuild b = buildStudioMap(a.doc, a.dataDir, a.name, write);
    if (b.ok) {
        a.map = b.map; a.haveMap = true; a.srtmTiles = b.srtmTiles;
        if (write) { std::string err; a.doc.save(osmPath(a, a.name), &err); a.doc.markSaved(); a.say("Saved " + b.mapPath + " (" + std::to_string(b.lanes) + " lanes" + (b.srtmTiles ? ", with elevation" : ", flat: add an .hgt tile for elevation") + ")", kGood); }
    } else { a.haveMap = false; a.map = Json(); if (write) a.say("Cannot build the map: " + b.error, kBad); }
    if (!a.waypoints.empty() && a.haveMap) a.plan = planRoute(a.map, a.waypoints);
}

static void openProject(App& a, const std::string& entry, float w, float h) {
    a.waypoints.clear(); a.plan = RoutePlan(); a.draft.clear(); a.selected = 0;
    std::string err;
    std::string n = entry;
    auto k = n.find(" (OpenDRIVE)");
    if (k != std::string::npos) {
        n = n.substr(0, k);
        try {
            RoadImportOptions ro; ro.defaults = loadRoadDefaults(a.dataDir);
            a.map = roadNetworkToMap(odr::loadFile(a.dataDir + "/maps/" + n + ".xodr"), ro);
            a.map.saveFile(a.dataDir + "/maps/" + n + ".json", 1);
            a.haveMap = true; a.editable = false; a.name = n;
            a.say("Opened OpenDRIVE map '" + n + "' (view and route lessons; roads are edited in the source tool)", kGood);
        } catch (const std::exception& e) { a.say(std::string("Cannot open: ") + e.what(), kBad); return; }
    } else {
        RoadDoc d;
        if (!d.load(osmPath(a, n), &err)) { a.say("Cannot open: " + err, kBad); return; }
        a.doc = d; a.name = n; a.editable = true;
        rebuild(a, false);
        a.say("Opened '" + n + "': " + std::to_string(a.doc.ways().size()) + " roads" + (a.srtmTiles ? ", elevation from SRTM" : ", no elevation tile found"), kGood);
    }
    a.lessonTitle.set("Route drive: " + n);
    fitView(a, w, h);
}

static void importFile(App& a, const std::string& path, float w, float h) {
    std::string ext = fs::path(path).extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::string stem = studioName(fs::path(path).stem().string());
    std::error_code ec;
    if (ext == ".hgt") {
        fs::create_directories(a.dataDir + "/elevation", ec);
        fs::copy_file(path, a.dataDir + "/elevation/" + fs::path(path).filename().string(), fs::copy_options::overwrite_existing, ec);
        if (ec) { a.say("Cannot copy the elevation tile: " + ec.message(), kBad); return; }
        a.say("Elevation tile added to " + a.dataDir + "/elevation. Maps that it covers get heights when built.", kGood);
        if (a.editable) rebuild(a, false);
        return;
    }
    if (ext == ".xodr") {
        fs::copy_file(path, a.dataDir + "/maps/" + stem + ".xodr", fs::copy_options::overwrite_existing, ec);
        if (ec) { a.say("Cannot copy: " + ec.message(), kBad); return; }
        scanProjects(a); openProject(a, stem + " (OpenDRIVE)", w, h);
        return;
    }
    if (ext == ".osm") {
        std::string err;
        if (a.mergeImport && a.editable) {
            if (!a.doc.merge(path, &err)) { a.say("Cannot merge: " + err, kBad); return; }
            rebuild(a, false);
            a.say("Merged " + fs::path(path).filename().string() + " into '" + a.name + "'. Press Save map to keep it.", kGood);
            return;
        }
        RoadDoc d;
        if (!d.load(path, &err)) { a.say("Cannot import: " + err, kBad); return; }
        std::string n = stem; int k = 2;
        while (fs::exists(osmPath(a, n))) n = stem + "_" + std::to_string(k++);
        d.save(osmPath(a, n), &err);
        scanProjects(a); openProject(a, n, w, h);
        rebuild(a, true);
        return;
    }
    a.say("Unsupported file type: " + ext + " (use .osm, .xodr or .hgt)", kBad);
}

// ------------------------------------------------------------------------------------- map drawing
struct View { float ox, oy, w, h; double cx, cy, s; };
static Vector2 W2S(const View& v, double x, double y) { return {static_cast<float>(v.ox + v.w / 2 + (x - v.cx) * v.s), static_cast<float>(v.oy + v.h / 2 - (y - v.cy) * v.s)}; }
static Vec3 S2W(const View& v, Vector2 p) { return {v.cx + (p.x - v.ox - v.w / 2) / v.s, v.cy - (p.y - v.oy - v.h / 2) / v.s, 0}; }

static const char* kControlList = "Traffic signals;STOP sign;GIVE WAY sign;Zebra crossing;NO ENTRY sign;Speed limit sign";

// OSM tags for the control chosen in the Signs panel (standard OpenStreetMap tagging).
static std::map<std::string, std::string> controlTags(const App& a, std::string* err) {
    std::map<std::string, std::string> t;
    switch (a.ctlKind) {
        case 0: t["highway"] = "traffic_signals"; break;
        case 1: t["highway"] = "stop"; break;
        case 2: t["highway"] = "give_way"; break;
        case 3: t["highway"] = "crossing"; t["crossing"] = "zebra"; break;
        case 4: t["traffic_sign"] = "no_entry"; break;
        default: {
            double kph = std::atof(a.ctlSpeed.buf);
            if (kph < 5 || kph > 200) { if (err) *err = "Enter the posted speed limit (5 to 200 km/h)."; return {}; }
            t["traffic_sign"] = "maxspeed"; t["maxspeed"] = std::to_string(static_cast<int>(std::lround(kph)));
        }
    }
    if (a.ctlDir == 1) t["direction"] = "forward";
    else if (a.ctlDir == 2) t["direction"] = "backward";
    t["ids:source"] = a.ctlSource.str().empty() ? "IDS Road Studio" : "IDS Road Studio: " + a.ctlSource.str();
    return t;
}

// Small map icon of a control node in FRSC colours, with an arrow for a one-direction control.
static void drawControlIcon(const App& a, const View& v, long long id) {
    auto it = a.doc.nodes().find(id);
    if (it == a.doc.nodes().end()) return;
    const auto& t = it->second.tags;
    auto tag = [&](const char* k) { auto f = t.find(k); return f == t.end() ? std::string() : f->second; };
    Vec3 p = a.doc.nodeXY(id);
    Vector2 c = W2S(v, p.x, p.y);
    std::string hw = tag("highway"), ts = tag("traffic_sign");
    bool sel = id == a.ctlSelected;
    const float r = 9;
    Color red{200, 16, 30, 255}, white{246, 246, 244, 255};
    if (hw == "traffic_signals" || tag("crossing") == "traffic_signals") {
        DrawRectangleRounded({c.x - 6, c.y - 15, 12, 30}, 0.4f, 4, {20, 20, 20, 255});
        DrawCircleV({c.x, c.y - 9}, 3.5f, {255, 40, 25, 255}); DrawCircleV({c.x, c.y}, 3.5f, {255, 160, 10, 255}); DrawCircleV({c.x, c.y + 9}, 3.5f, {30, 230, 120, 255});
    } else if (hw == "stop" || ts.find("stop") != std::string::npos) {
        DrawPoly(c, 8, r + 1, 22.5f, white); DrawPoly(c, 8, r - 0.5f, 22.5f, red);
    } else if (hw == "give_way" || ts.find("give_way") != std::string::npos) {
        DrawTriangle({c.x - r - 1, c.y - r + 1}, {c.x, c.y + r + 2}, {c.x + r + 1, c.y - r + 1}, red);
        DrawTriangle({c.x - r + 4, c.y - r + 3.5f}, {c.x, c.y + r - 3}, {c.x + r - 4, c.y - r + 3.5f}, white);
    } else if (hw == "crossing" || !tag("crossing").empty()) {
        DrawRectangle(static_cast<int>(c.x - r), static_cast<int>(c.y - r), static_cast<int>(2 * r), static_cast<int>(2 * r), {0, 82, 155, 255});
        for (int i = 0; i < 4; ++i) DrawRectangle(static_cast<int>(c.x - r + 2 + i * 4.5f), static_cast<int>(c.y - r + 3), 2, static_cast<int>(2 * r - 6), white);
    } else if (ts.find("no_entry") != std::string::npos) {
        DrawCircleV(c, r, red); DrawRectangle(static_cast<int>(c.x - r + 2), static_cast<int>(c.y - 2), static_cast<int>(2 * r - 4), 4, white);
    } else {
        DrawCircleV(c, r + 1, red); DrawCircleV(c, r - 2, white);
        std::string n = tag("maxspeed");
        text(n, c.x - MeasureText(n.c_str(), 10) * 0.5f - 1, c.y - 6, 12, BLACK);
    }
    if (sel) DrawCircleLines(static_cast<int>(c.x), static_cast<int>(c.y), r + 6, kWarn);
    std::string dir = tag("direction");
    double hd; bool junction;
    if ((dir == "forward" || dir == "backward") && a.doc.nodeInfo(id, hd, junction)) {
        if (dir == "backward") hd += kPi;
        Vector2 tip = W2S(v, p.x + std::cos(hd) * 22 / v.s, p.y + std::sin(hd) * 22 / v.s);
        Vector2 b = W2S(v, p.x + std::cos(hd) * 12 / v.s, p.y + std::sin(hd) * 12 / v.s);
        DrawLineEx(c, tip, 2.0f, kWarn);
        Vector2 dvec{tip.x - b.x, tip.y - b.y};
        DrawTriangle(tip, {b.x - dvec.y * 0.6f, b.y + dvec.x * 0.6f}, {b.x + dvec.y * 0.6f, b.y - dvec.x * 0.6f}, kWarn);
        DrawTriangle(tip, {b.x + dvec.y * 0.6f, b.y - dvec.x * 0.6f}, {b.x - dvec.y * 0.6f, b.y + dvec.x * 0.6f}, kWarn);
    }
}

static void drawMap(const App& a, const View& v) {
    DrawRectangle(static_cast<int>(v.ox), static_cast<int>(v.oy), static_cast<int>(v.w), static_cast<int>(v.h), kGround);
    // grid every 100 m (or 1 km zoomed out)
    double g = v.s < 0.08 ? 1000 : 100;
    Vec3 tl = S2W(v, {v.ox, v.oy}), br = S2W(v, {v.ox + v.w, v.oy + v.h});
    for (double x = std::floor(tl.x / g) * g; x < br.x; x += g) { Vector2 p = W2S(v, x, 0); DrawLine(static_cast<int>(p.x), static_cast<int>(v.oy), static_cast<int>(p.x), static_cast<int>(v.oy + v.h), {70, 88, 62, 255}); }
    for (double y = std::floor(br.y / g) * g; y < tl.y; y += g) { Vector2 p = W2S(v, 0, y); DrawLine(static_cast<int>(v.ox), static_cast<int>(p.y), static_cast<int>(v.ox + v.w), static_cast<int>(p.y), {70, 88, 62, 255}); }
    if (a.haveMap) {
        for (auto& r : a.map["roads"].items()) {
            Color c = surfaceColor(r["surface"].str());
            const Json& p = r["points"];
            for (std::size_t i = 1; i < p.size(); ++i) {
                float w = static_cast<float>(std::max(1.5, 0.5 * (p[i][3].num() + p[i - 1][3].num()) * v.s));
                DrawLineEx(W2S(v, p[i - 1][0].num(), p[i - 1][1].num()), W2S(v, p[i][0].num(), p[i][1].num()), w + 0.6f, c);
            }
        }
        // direction arrows on driving lanes
        if (v.s > 0.6)
            for (auto& l : a.map["lanes"].items()) {
                const Json& p = l["points"];
                double acc = 0;
                for (std::size_t i = 1; i < p.size(); ++i) {
                    double dx = p[i][0].num() - p[i - 1][0].num(), dy = p[i][1].num() - p[i - 1][1].num(), len = std::hypot(dx, dy);
                    if (len < 1e-6) continue;
                    if (std::fmod(acc, 40.0) + len >= 40.0) {
                        double ux = dx / len, uy = dy / len;
                        double t = 40.0 - std::fmod(acc, 40.0);
                        double x = p[i - 1][0].num() + ux * t, y = p[i - 1][1].num() + uy * t;
                        Vector2 tip = W2S(v, x + ux * 2.0, y + uy * 2.0), b1 = W2S(v, x - ux * 1.2 - uy * 1.0, y - uy * 1.2 + ux * 1.0), b2 = W2S(v, x - ux * 1.2 + uy * 1.0, y - uy * 1.2 - ux * 1.0);
                        DrawTriangle(tip, b2, b1, {235, 235, 230, 220});
                    }
                    acc += len;
                }
            }
    }
    if (a.editable) {
        for (auto& w : a.doc.ways()) {
            bool sel = w.id == a.selected;
            Color c = sel ? kWarn : (w.id < 0 ? Color{120, 200, 255, 200} : Color{255, 255, 255, 60});
            for (std::size_t i = 1; i < w.nd.size(); ++i) {
                Vec3 p0 = a.doc.nodeXY(w.nd[i - 1]), p1 = a.doc.nodeXY(w.nd[i]);
                DrawLineEx(W2S(v, p0.x, p0.y), W2S(v, p1.x, p1.y), sel ? 3.0f : 1.2f, c);
            }
        }
        // street names
        if (v.s > 0.35) {
            std::map<std::string, int> shown;
            for (auto& w : a.doc.ways()) {
                auto it = w.tags.find("name");
                if (it == w.tags.end() || shown[it->second]++ > 0) continue;
                Vec3 p = a.doc.nodeXY(w.nd[w.nd.size() / 2]);
                Vector2 s = W2S(v, p.x, p.y);
                text(it->second, s.x + 4, s.y - 18, 15, {255, 245, 200, 255});
            }
        }
    }
    // stop lines of the built map's traffic controls, then the control icons
    if (a.haveMap && v.s > 0.5)
        for (auto& c : a.map["controls"].items())
            for (auto& ln : c["lines"].items())
                DrawLineEx(W2S(v, ln["a"][0].num(), ln["a"][1].num()), W2S(v, ln["b"][0].num(), ln["b"][1].num()), std::max(1.5f, static_cast<float>(0.3 * v.s)), WHITE);
    if (a.editable) for (long long id : a.doc.controlNodes()) drawControlIcon(a, v, id);
    if (a.plan.ok) {
        for (std::size_t i = 1; i < a.plan.path.size(); ++i)
            DrawLineEx(W2S(v, a.plan.path[i - 1].x, a.plan.path[i - 1].y), W2S(v, a.plan.path[i].x, a.plan.path[i].y), 3.0f, {40, 220, 230, 255});
    }
    for (std::size_t i = 0; i < a.waypoints.size(); ++i) {
        Vector2 s = W2S(v, a.waypoints[i].x, a.waypoints[i].y);
        Color c = i == 0 ? kGood : (i + 1 == a.waypoints.size() && a.waypoints.size() > 1 ? kBad : kWarn);
        DrawCircleV(s, 7, c); DrawCircleLines(static_cast<int>(s.x), static_cast<int>(s.y), 7, BLACK);
        text(i == 0 ? "Start" : (i + 1 == a.waypoints.size() ? "End" : "Via"), s.x + 9, s.y - 9, 15, WHITE);
    }
    for (std::size_t i = 0; i < a.draft.size(); ++i) {
        Vector2 s = W2S(v, a.draft[i].x, a.draft[i].y);
        if (i) DrawLineEx(W2S(v, a.draft[i - 1].x, a.draft[i - 1].y), s, 3.0f, kAccent);
        DrawCircleV(s, 5, kAccent);
    }
    // scale bar
    double bar = v.s < 0.08 ? 1000 : (v.s < 0.8 ? 100 : 20);
    float px = static_cast<float>(bar * v.s);
    DrawRectangle(static_cast<int>(v.ox + 16), static_cast<int>(v.oy + v.h - 26), static_cast<int>(px), 5, WHITE);
    text(std::to_string(static_cast<int>(bar)) + " m", v.ox + 22 + px, v.oy + v.h - 34, 15, WHITE);
}

// ------------------------------------------------------------------------------------- main
int main(int argc, char** argv) {
    App a;
    std::string openName, screenshotPath; double screenshotAt = -1; int width = 1500, height = 900, startMode = 0;
    std::vector<Vec3> demoRoute; std::vector<Vec3> demoDraft; Vec3 viewC; double viewScale = 0;
    for (int i = 1; i < argc; ++i) {
        std::string s = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        auto pt = [&]() { std::string v = next(); auto c = v.find(','); return Vec3{std::atof(v.substr(0, c).c_str()), std::atof(v.substr(c + 1).c_str()), 0}; };
        if (s == "--data") a.dataDir = next();
        else if (s == "--open") openName = next();
        else if (s == "--size") { width = std::atoi(next().c_str()); height = std::atoi(next().c_str()); }
        else if (s == "--screenshot") { screenshotAt = std::atof(next().c_str()); screenshotPath = next(); }
        else if (s == "--mode") { std::string m = next(); startMode = m == "draw" ? 1 : m == "delete" ? 2 : m == "route" ? 3 : m == "signs" ? 4 : 0; }
        else if (s == "--waypoint") demoRoute.push_back(pt());
        else if (s == "--draft") demoDraft.push_back(pt());
        else if (s == "--view") { Vec3 c = pt(); viewC = c; viewScale = std::atof(next().c_str()); }
        else {
            std::printf("usage: ids_roadstudio [--data DIR] [--open NAME] [--mode view|draw|delete|route|signs] [--view X,Y SCALE] [--size W H]\n"
                        "Drop .osm (OpenStreetMap), .xodr (OpenDRIVE) or .hgt (SRTM elevation) files onto the window to import them.\n");
            return s == "--help" || s == "-h" ? 0 : 2;
        }
    }
    std::error_code ec;
    fs::create_directories(a.dataDir + "/maps/osm", ec);
    a.newLat.set("10.5444"); a.newLon.set("7.4407"); a.newName.set("new_area"); a.speed.set(""); a.cruise.set("0"); a.ctlSpeed.set("50");
    scanProjects(a);
    for (std::size_t i = 0; i < a.vehicles.size(); ++i) if (a.vehicles[i] == "toyota_hilux") a.vehicle = static_cast<int>(i);

    SetConfigFlags(FLAG_MSAA_4X_HINT | FLAG_WINDOW_RESIZABLE | FLAG_VSYNC_HINT);
    InitWindow(width, height, "IDS Road Studio");
    SetWindowMinSize(1200, 720);
    SetTargetFPS(60);
    SetExitKey(KEY_NULL);
    applyStyle();
    const float panelW = 360;
    if (!openName.empty()) openProject(a, openName, GetScreenWidth() - panelW, GetScreenHeight() - 40.f);
    a.mode = startMode;
    if (viewScale > 0) { a.cx = viewC.x; a.cy = viewC.y; a.scale = viewScale; }
    a.waypoints = demoRoute; if (a.haveMap && a.waypoints.size() >= 2) a.plan = planRoute(a.map, a.waypoints);
    a.draft = demoDraft;
    double t0 = GetTime();

    while (!WindowShouldClose()) {
        float W = static_cast<float>(GetScreenWidth()), H = static_cast<float>(GetScreenHeight());
        View v{panelW, 0, W - panelW, H - 32, a.cx, a.cy, a.scale};
        Vector2 m = GetMousePosition();
        bool overMap = m.x > v.ox && m.y < v.oy + v.h;
        bool anyEdit = a.speed.edit || a.roadName.edit || a.lessonTitle.edit || a.cruise.edit || a.newLat.edit || a.newLon.edit || a.newName.edit || a.importPath.edit || a.clsEdit || a.surfEdit || a.vehEdit || a.lanesEdit ||
                       a.ctlSpeed.edit || a.ctlSource.edit || a.ctlKindEdit;

        if (IsFileDropped()) {
            FilePathList d = LoadDroppedFiles();
            for (unsigned i = 0; i < d.count; ++i) importFile(a, d.paths[i], v.w, v.h);
            UnloadDroppedFiles(d);
        }
        // view: wheel zoom about the cursor, right/middle drag to pan
        if (overMap) {
            float wh = GetMouseWheelMove();
            if (wh != 0) {
                Vec3 before = S2W(v, m);
                a.scale = clamp(a.scale * std::pow(1.2, wh), 0.01, 40.0);
                v.s = a.scale;
                Vec3 after = S2W(v, m);
                a.cx += before.x - after.x; a.cy += before.y - after.y;
            }
            if (IsMouseButtonPressed(MOUSE_BUTTON_MIDDLE) || (IsMouseButtonPressed(MOUSE_BUTTON_RIGHT) && a.mode != 1)) { a.dragging = true; a.dragStart = m; a.dragCx = a.cx; a.dragCy = a.cy; }
        }
        if (a.dragging) {
            a.cx = a.dragCx - (m.x - a.dragStart.x) / a.scale; a.cy = a.dragCy + (m.y - a.dragStart.y) / a.scale;
            if (IsMouseButtonReleased(MOUSE_BUTTON_MIDDLE) || IsMouseButtonReleased(MOUSE_BUTTON_RIGHT)) a.dragging = false;
        }
        v.cx = a.cx; v.cy = a.cy; v.s = a.scale;
        Vec3 mw = S2W(v, m);
        int snapKind = 0;
        Vec3 snapped = a.editable ? a.doc.snapPoint(mw, std::max(6.0, 8.0 / a.scale), &snapKind) : mw;

        // map clicks
        if (overMap && !anyEdit && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            if (a.mode == 0 && a.editable) a.selected = a.doc.wayAt(mw.x, mw.y, std::max(6.0, 8.0 / a.scale));
            else if (a.mode == 1 && a.editable) a.draft.push_back(snapped);
            else if (a.mode == 2 && a.editable) {
                long long id = a.doc.wayAt(mw.x, mw.y, std::max(6.0, 8.0 / a.scale));
                if (id) { a.doc.deleteWay(id); rebuild(a, false); a.say("Road deleted. Press Save map to keep the change.", kWarn); }
            } else if (a.mode == 4 && a.editable) {
                double tol = std::max(4.0, 10.0 / a.scale);
                long long hit = a.doc.controlAt(mw.x, mw.y, tol);
                if (hit) { a.ctlSelected = hit; a.say("Control selected. Delete removes it.", kText); }
                else {
                    std::string err;
                    auto tags = controlTags(a, &err);
                    if (tags.empty()) a.say(err, kBad);
                    else {
                        long long id = a.doc.addControl(mw, tags, std::max(8.0, 12.0 / a.scale));
                        if (!id) a.say("Click on a road to place the sign or signal.", kBad);
                        else {
                            a.ctlSelected = id;
                            double hd; bool junction = false; a.doc.nodeInfo(id, hd, junction);
                            rebuild(a, false);
                            a.say(junction ? "Placed on a junction: it governs every approach (STOP / GIVE WAY: the minor roads). Save map to keep it."
                                           : "Placed. Save map to keep it.", kGood);
                        }
                    }
                }
            } else if (a.mode == 3 && a.haveMap) {
                a.waypoints.push_back(mw);
                if (a.waypoints.size() >= 2) {
                    a.plan = planRoute(a.map, a.waypoints);
                    if (!a.plan.ok) { a.say("No legal route: " + a.plan.error + ". Click on a lane, in the direction of travel.", kBad); a.waypoints.pop_back(); a.plan = planRoute(a.map, a.waypoints); }
                    else a.say("Route " + std::to_string(static_cast<int>(a.plan.length)) + " m. Add more points or save the lesson.", kGood);
                }
            }
        }
        auto finishRoad = [&]() {
            if (a.draft.size() < 2) { a.draft.clear(); return; }
            std::map<std::string, std::string> tags{{"highway", kClasses[a.cls]}, {"surface", kSurfaces[a.surface]}};
            if (a.oneway) tags["oneway"] = "yes";
            int total = a.oneway ? a.lanes : 2 * a.lanes;
            if (total > 2 || a.oneway) tags["lanes"] = std::to_string(total);
            double kph = std::atof(a.speed.buf);
            if (kph > 200) { a.say("Speed limit must be 200 km/h or less.", kBad); return; }
            if (kph > 0) tags["maxspeed"] = std::to_string(static_cast<int>(std::lround(kph)));
            if (!a.roadName.str().empty()) tags["name"] = a.roadName.str();
            long long id = a.doc.addRoad(a.draft, tags, std::max(6.0, 8.0 / a.scale));
            a.draft.clear();
            if (id) { a.selected = id; rebuild(a, false); a.say("Road added. Keep drawing, or press Save map.", kGood); }
        };
        if (a.mode == 1 && !anyEdit) {
            if (IsKeyPressed(KEY_ENTER) || (overMap && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT))) finishRoad();
            if (IsKeyPressed(KEY_BACKSPACE) && !a.draft.empty()) a.draft.pop_back();
        }
        if (!anyEdit && IsKeyPressed(KEY_ESCAPE)) { a.draft.clear(); a.selected = 0; }
        if (!anyEdit && a.mode == 3 && IsKeyPressed(KEY_BACKSPACE) && !a.waypoints.empty()) { a.waypoints.pop_back(); a.plan = a.waypoints.size() >= 2 ? planRoute(a.map, a.waypoints) : RoutePlan(); }
        if (!anyEdit && IsKeyDown(KEY_LEFT_CONTROL) && IsKeyPressed(KEY_S) && a.editable) rebuild(a, true);
        if (!anyEdit && a.mode != 4 && a.selected && IsKeyPressed(KEY_DELETE) && a.editable) { a.doc.deleteWay(a.selected); a.selected = 0; rebuild(a, false); }
        if (!anyEdit && a.mode == 4 && a.ctlSelected && (IsKeyPressed(KEY_DELETE) || IsKeyPressed(KEY_BACKSPACE)) && a.editable) {
            a.doc.removeControl(a.ctlSelected); a.ctlSelected = 0; rebuild(a, false); a.say("Control removed. Save map to keep the change.", kWarn);
        }

        BeginDrawing();
        ClearBackground(kBg);
        drawMap(a, v);
        if (overMap && a.mode == 1 && a.editable) {
            Vector2 s = W2S(v, snapped.x, snapped.y);
            if (!a.draft.empty()) DrawLineEx(W2S(v, a.draft.back().x, a.draft.back().y), s, 2.0f, {90, 160, 255, 140});
            DrawCircleLines(static_cast<int>(s.x), static_cast<int>(s.y), snapKind ? 9 : 5, snapKind ? kWarn : kAccent);
            if (snapKind) text(snapKind == 1 ? "join at node" : "junction on road", s.x + 12, s.y + 4, 15, kWarn);
        }

        // ---------------------------------------------------------------- left panel
        DrawRectangle(0, 0, static_cast<int>(panelW), static_cast<int>(H), kPanel);
        float x = 14, y = 12, w = panelW - 28;
        text("IDS Road Studio", x, y, 26, kText); y += 34;
        text(a.name.empty() ? "No project open" : ("Project: " + a.name + (a.editable ? (a.doc.dirty() ? "  (unsaved)" : "") : "  (OpenDRIVE)")), x, y, 17, a.doc.dirty() ? kWarn : kDim); y += 26;
        GuiToggleGroup({x, y, (w - 8) / 5, 30}, "View;Draw;Delete;Route;Signs", &a.mode); y += 42;

        if (a.mode == 0 || a.mode == 2) {
            GuiLabel({x, y, w, 20}, "Projects (data/maps/osm, data/maps/*.xodr)"); y += 24;
            std::string list; for (std::size_t i = 0; i < a.projects.size(); ++i) list += (i ? ";" : "") + a.projects[i];
            int prev = a.projActive;
            GuiListView({x, y, w, 150}, list.c_str(), &a.projScroll, &a.projActive); y += 158;
            if (a.projActive != prev && a.projActive >= 0 && a.projActive < static_cast<int>(a.projects.size())) openProject(a, a.projects[static_cast<std::size_t>(a.projActive)], v.w, v.h);
            GuiLabel({x, y, w, 20}, "New blank area: name, latitude, longitude"); y += 24;
            if (GuiTextBox({x, y, w, 28}, a.newName.buf, 64, a.newName.edit)) a.newName.edit = !a.newName.edit;
            y += 32;
            if (GuiTextBox({x, y, w / 2 - 3, 28}, a.newLat.buf, 32, a.newLat.edit)) a.newLat.edit = !a.newLat.edit;
            if (GuiTextBox({x + w / 2 + 3, y, w / 2 - 3, 28}, a.newLon.buf, 32, a.newLon.edit)) a.newLon.edit = !a.newLon.edit;
            y += 34;
            if (GuiButton({x, y, w, 30}, "Create blank area")) {
                std::string n = studioName(a.newName.str());
                if (fs::exists(osmPath(a, n))) a.say("A project called '" + n + "' already exists.", kBad);
                else {
                    a.doc.createBlank(std::atof(a.newLat.buf), std::atof(a.newLon.buf));
                    a.name = n; a.editable = true; a.haveMap = false; a.map = Json(); a.waypoints.clear(); a.plan = RoutePlan();
                    std::string err; a.doc.save(osmPath(a, n), &err); scanProjects(a);
                    a.cx = a.cy = 0; a.scale = 0.8; a.mode = 1;
                    a.say("Blank area '" + n + "' created. Click on the map to draw the first road.", kGood);
                }
            }
            y += 42;
            GuiLabel({x, y, w, 20}, "Import a file (or drop it on the window)"); y += 24;
            if (GuiTextBox({x, y, w, 28}, a.importPath.buf, 120, a.importPath.edit)) a.importPath.edit = !a.importPath.edit;
            y += 32;
            GuiCheckBox({x, y + 5, 18, 18}, "Merge .osm into this project", &a.mergeImport);
            y += 30;
            if (GuiButton({x, y, w, 30}, "Import .osm / .xodr / .hgt")) importFile(a, a.importPath.str(), v.w, v.h);
            y += 42;
            if (a.mode == 0 && a.selected && a.editable) {
                const OsmWay* sw = a.doc.way(a.selected);
                if (sw) {
                    std::string d = "Selected road " + std::to_string(sw->id) + ":";
                    text(d, x, y, 16, kWarn); y += 22;
                    for (auto& t : sw->tags) { text("  " + t.first + " = " + t.second, x, y, 15, kText); y += 19; if (y > H - 120) break; }
                    if (GuiButton({x, y + 4, w, 28}, "Delete this road")) { a.doc.deleteWay(a.selected); a.selected = 0; rebuild(a, false); }
                    y += 40;
                }
            }
            if (a.mode == 2) { text("Click a road on the map to delete it.", x, y, 16, kWarn); y += 24; }
        } else if (a.mode == 1) {
            text(a.editable ? "Click to add points. Right-click or Enter to finish," : "Open or create an .osm project to draw roads.", x, y, 15, a.editable ? kDim : kBad); y += 19;
            text("Backspace removes a point, Esc cancels. Ends and", x, y, 15, kDim); y += 19;
            text("crossings snap onto roads and become junctions.", x, y, 15, kDim); y += 28;
            float yRoadClass = y;
            y += 36;
            GuiLabel({x, y, 140, 28}, "Lanes each way"); if (GuiSpinner({x + 150, y, w - 150, 28}, nullptr, &a.lanes, 1, 4, a.lanesEdit)) a.lanesEdit = !a.lanesEdit;
            y += 36;
            GuiCheckBox({x, y + 5, 18, 18}, "One-way (in drawing direction)", &a.oneway); y += 34;
            GuiLabel({x, y, 140, 28}, "Speed (max 200)"); if (GuiTextBox({x + 150, y, w - 150, 28}, a.speed.buf, 8, a.speed.edit)) a.speed.edit = !a.speed.edit;
            y += 36;
            GuiLabel({x, y, 140, 28}, "Name"); if (GuiTextBox({x + 150, y, w - 150, 28}, a.roadName.buf, 64, a.roadName.edit)) a.roadName.edit = !a.roadName.edit;
            y += 36;
            float ySurf = y; y += 44;
            if (GuiButton({x, y, w, 30}, "Finish road (Enter)")) finishRoad();
            y += 38;
            text("Empty speed = class default from", x, y, 15, kDim); y += 19;
            text("data/roads/nigeria_defaults.json", x, y, 15, kDim); y += 26;
            // dropdowns last so their open lists draw on top
            GuiLabel({x, ySurf, 140, 28}, "Surface");
            if (GuiDropdownBox({x + 150, ySurf, w - 150, 28}, kSurfaceList, &a.surface, a.surfEdit)) a.surfEdit = !a.surfEdit;
            GuiLabel({x, yRoadClass, 140, 28}, "Road class");
            if (GuiDropdownBox({x + 150, yRoadClass, w - 150, 28}, kClassList, &a.cls, a.clsEdit)) a.clsEdit = !a.clsEdit;
            y = std::max(y, yRoadClass + 260);
        } else if (a.mode == 4) {
            text(a.editable ? "Place only signals and signs that exist on the" : "Open or create an .osm project to place signs.", x, y, 15, a.editable ? kDim : kBad); y += 19;
            text("road. Click a road to place, click an icon to", x, y, 15, kDim); y += 19;
            text("select it, Delete removes it.", x, y, 15, kDim); y += 28;
            float yKind = y; y += 38;
            GuiLabel({x, y, w, 20}, "Applies to traffic (arrows: road direction)"); y += 24;
            GuiToggleGroup({x, y, (w - 4) / 3, 28}, "Both ways;Along road;Against", &a.ctlDir); y += 38;
            text("On a junction node a control governs every", x, y, 15, kDim); y += 19;
            text("approach; STOP / GIVE WAY only the minor roads.", x, y, 15, kDim); y += 26;
            GuiLabel({x, y, 140, 28}, "Speed limit (km/h)"); if (GuiTextBox({x + 150, y, w - 150, 28}, a.ctlSpeed.buf, 8, a.ctlSpeed.edit)) a.ctlSpeed.edit = !a.ctlSpeed.edit;
            y += 36;
            GuiLabel({x, y, w, 20}, "Source (survey date, photo ref, name)"); y += 22;
            if (GuiTextBox({x, y, w, 28}, a.ctlSource.buf, 120, a.ctlSource.edit)) a.ctlSource.edit = !a.ctlSource.edit;
            y += 40;
            if (a.ctlSelected) {
                auto it = a.doc.nodes().find(a.ctlSelected);
                if (it != a.doc.nodes().end()) {
                    text("Selected control (OSM node " + std::to_string(a.ctlSelected) + "):", x, y, 16, kWarn); y += 22;
                    for (auto& t : it->second.tags) { text("  " + t.first + " = " + t.second, x, y, 15, kText); y += 19; if (y > H - 170) break; }
                    if (GuiButton({x, y + 4, w, 28}, "Remove this control")) { a.doc.removeControl(a.ctlSelected); a.ctlSelected = 0; rebuild(a, false); }
                    y += 40;
                }
            }
            if (a.haveMap) {
                std::map<std::string, int> n;
                for (auto& c : a.map["controls"].items()) n[c.get("kind", "")]++;
                char b[200];
                std::snprintf(b, sizeof b, "Built map: %d signal heads, %d STOP, %d GIVE WAY,", n["signal"], n["stop"], n["give_way"]);
                text(b, x, y, 15, kDim); y += 19;
                std::snprintf(b, sizeof b, "%d crossings, %d NO ENTRY, %d speed-limit signs", n["ped_crossing"], n["no_entry"], n["speed_limit"]);
                text(b, x, y, 15, kDim); y += 19;
            }
            GuiLabel({x, yKind, 110, 28}, "Sign / signal");
            if (GuiDropdownBox({x + 120, yKind, w - 120, 28}, kControlList, &a.ctlKind, a.ctlKindEdit)) a.ctlKindEdit = !a.ctlKindEdit;
        } else if (a.mode == 3) {
            text(a.haveMap ? "Click the start, any via points, then the end," : "Open a project with roads first.", x, y, 15, a.haveMap ? kDim : kBad); y += 19;
            text("on the lane you drive in (keep right).", x, y, 15, kDim); y += 19;
            text("Backspace removes the last point.", x, y, 15, kDim); y += 28;
            if (a.plan.ok) {
                char b[160];
                std::snprintf(b, sizeof b, "Route: %.2f km, %zu lanes, limits %.0f-%.0f km/h", a.plan.length / 1000, a.plan.laneIds.size(), a.plan.minSpeedKph, a.plan.maxSpeedKph);
                text(b, x, y, 16, kGood);
            } else text(a.waypoints.size() < 2 ? "Route: need a start and an end" : "No route", x, y, 16, kDim);
            y += 28;
            GuiLabel({x, y, w, 20}, "Lesson title"); y += 22;
            if (GuiTextBox({x, y, w, 28}, a.lessonTitle.buf, 120, a.lessonTitle.edit)) a.lessonTitle.edit = !a.lessonTitle.edit;
            y += 36;
            float yVeh = y; y += 36;
            GuiLabel({x, y, 170, 28}, "Demo speed (0 = auto)"); if (GuiTextBox({x + 180, y, w - 180, 28}, a.cruise.buf, 8, a.cruise.edit)) a.cruise.edit = !a.cruise.edit;
            y += 40;
            if (GuiButton({x, y, w / 2 - 3, 30}, "Clear route")) { a.waypoints.clear(); a.plan = RoutePlan(); }
            bool canSave = a.plan.ok && !a.name.empty();
            if (!canSave) GuiDisable();
            if (GuiButton({x + w / 2 + 3, y, w / 2 - 3, 30}, "Save lesson")) {
                if (a.editable && a.doc.dirty()) rebuild(a, true);
                else if (a.editable) rebuild(a, true);
                std::string id = "route_" + studioName(a.lessonTitle.str());
                std::string veh = a.vehicles.empty() ? "toyota_hilux" : a.vehicles[static_cast<std::size_t>(a.vehicle)];
                try {
                    Json L = makeRouteLesson(a.plan, id, a.lessonTitle.str(), "maps/" + a.name + ".json", "vehicles/" + veh + ".json", std::atof(a.cruise.buf));
                    fs::create_directories(a.dataDir + "/lessons", ec);
                    std::string p = a.dataDir + "/lessons/" + id + ".json";
                    L.saveFile(p, 2);
                    a.say("Saved lesson " + p + ". Driver and instructor stations list it now.", kGood);
                } catch (const std::exception& e) { a.say(std::string("Cannot save the lesson: ") + e.what(), kBad); }
            }
            GuiEnable();
            y += 40;
            std::string vl; for (std::size_t i = 0; i < a.vehicles.size(); ++i) vl += (i ? ";" : "") + a.vehicles[i];
            GuiLabel({x, yVeh, 80, 28}, "Vehicle");
            if (!a.vehicles.empty() && GuiDropdownBox({x + 90, yVeh, w - 90, 28}, vl.c_str(), &a.vehicle, a.vehEdit)) a.vehEdit = !a.vehEdit;
        }

        // bottom of panel: save + info
        if (a.editable) {
            if (GuiButton({x, H - 118, w, 34}, a.doc.dirty() ? "Save map (Ctrl+S) *" : "Save map (Ctrl+S)")) rebuild(a, true);
        }
        if (a.haveMap) {
            char b[160];
            std::snprintf(b, sizeof b, "%zu lanes, elevation: %s", a.map["lanes"].size(), a.srtmTiles || a.map["geo"].get("elevation_offset_m", 0.0) != 0 ? "SRTM" : "flat");
            text(b, x, H - 76, 15, kDim);
        }
        text("Map data (c) OpenStreetMap contributors, ODbL", x, H - 56, 14, kDim);

        // status bar
        DrawRectangle(static_cast<int>(panelW), static_cast<int>(H - 32), static_cast<int>(W - panelW), 32, {18, 20, 25, 255});
        text(a.status, panelW + 12, H - 25, 16, a.statusColor);
        if (overMap && a.editable) {
            double lat, lon; a.doc.toLatLon(mw, lat, lon);
            char b[96]; std::snprintf(b, sizeof b, "%.5f, %.5f   (%.0f, %.0f m)", lat, lon, mw.x, mw.y);
            text(b, W - 300, H - 25, 15, kDim);
        }
        EndDrawing();
        if (screenshotAt >= 0 && GetTime() - t0 >= screenshotAt) { TakeScreenshot(screenshotPath.c_str()); break; }
    }
    CloseWindow();
    return 0;
}
