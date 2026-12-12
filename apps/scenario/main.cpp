// ids_scenario - Scenario Editor: instructors build training scenarios on any map without code.
//
//  * Lesson: name, map, vehicle and load, where the trainee starts, an optional route (with a finish
//    box at its end) or a free drive with an optional finish box, time limit and pass mark.
//  * Conditions: weather and time of day, AI traffic and pedestrians.
//  * Place: obstacles, ground (mud, water ...), hazards, faults and events from the catalogue
//    (data/scenario/catalog.json). Items that fire (faults, weather changes ...) get a trigger:
//    a box the trainee drives into, a time, or the start.
//  * Save writes data/lessons/scenario_<name>.json, an ordinary lesson that driver stations and the
//    instructor station list straight away. "Drive it" opens it in ids_viewer on this PC.
//
// Mouse: left click selects and drags (items, their end handles and trigger boxes, the start, the
// finish box and route points); wheel zooms; right or middle drag pans. Keys: Q / E turn the
// selected item 15 degrees, Delete removes it, Ctrl+Z undoes, Ctrl+S saves, Esc cancels a tool.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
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
#include "ids/scenario.h"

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
static float textW(const std::string& s, float size) {
    return gHaveFont ? MeasureTextEx(gFont, s.c_str(), size, 0.5f).x : static_cast<float>(MeasureText(s.c_str(), static_cast<int>(size)));
}
// Word-wrapped text; returns the height used.
static float wrapped(const std::string& s, float x, float y, float w, float size, Color c) {
    std::string line, word; float yy = y;
    auto flush = [&]() { if (!line.empty()) { text(line, x, yy, size, c); yy += size + 3; line.clear(); } };
    for (std::size_t i = 0; i <= s.size(); ++i) {
        char ch = i < s.size() ? s[i] : ' ';
        if (ch == ' ' || ch == '\n') {
            std::string cand = line.empty() ? word : line + " " + word;
            if (!word.empty() && textW(cand, size) > w) { flush(); line = word; } else line = cand;
            word.clear();
            if (ch == '\n') flush();
        } else word += ch;
    }
    flush();
    return yy - y;
}
static void applyStyle() {
    const char* fonts[] = {"C:/Windows/Fonts/segoeui.ttf", "C:/Windows/Fonts/arial.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
                           "/usr/share/fonts/TTF/DejaVuSans.ttf", "/System/Library/Fonts/Supplemental/Arial.ttf"};
    for (auto* f : fonts) if (FileExists(f)) { gFont = LoadFontEx(f, 40, nullptr, 0); if (gFont.texture.id) { SetTextureFilter(gFont.texture, TEXTURE_FILTER_BILINEAR); gHaveFont = true; GuiSetFont(gFont); break; } }
    auto hex = [](Color c) { return static_cast<int>((unsigned(c.r) << 24) | (unsigned(c.g) << 16) | (unsigned(c.b) << 8) | unsigned(c.a)); };
    GuiSetStyle(DEFAULT, TEXT_SIZE, 16); GuiSetStyle(DEFAULT, TEXT_SPACING, 0);
    GuiSetStyle(DEFAULT, BACKGROUND_COLOR, hex(kPanel));
    GuiSetStyle(DEFAULT, BASE_COLOR_NORMAL, hex({48, 54, 65, 255})); GuiSetStyle(DEFAULT, BORDER_COLOR_NORMAL, hex({70, 78, 92, 255}));
    GuiSetStyle(DEFAULT, TEXT_COLOR_NORMAL, hex(kText));
    GuiSetStyle(DEFAULT, BASE_COLOR_FOCUSED, hex({58, 72, 92, 255})); GuiSetStyle(DEFAULT, BORDER_COLOR_FOCUSED, hex(kAccent)); GuiSetStyle(DEFAULT, TEXT_COLOR_FOCUSED, hex(kText));
    GuiSetStyle(DEFAULT, BASE_COLOR_PRESSED, hex({40, 90, 160, 255})); GuiSetStyle(DEFAULT, BORDER_COLOR_PRESSED, hex(kAccent)); GuiSetStyle(DEFAULT, TEXT_COLOR_PRESSED, hex(WHITE));
    GuiSetStyle(DEFAULT, BASE_COLOR_DISABLED, hex({38, 42, 50, 255})); GuiSetStyle(DEFAULT, TEXT_COLOR_DISABLED, hex(kDim));
    GuiSetStyle(DEFAULT, LINE_COLOR, hex({70, 78, 92, 255}));
    GuiSetStyle(LISTVIEW, LIST_ITEMS_HEIGHT, 24);
}

static Color surfaceColor(const std::string& s) {
    if (s == "asphalt") return {78, 80, 86, 255};
    if (s == "concrete") return {150, 150, 145, 255};
    if (s == "gravel") return {150, 135, 112, 255};
    if (s == "dirt" || s == "laterite") return {150, 105, 65, 255};
    if (s == "mud") return {100, 78, 50, 255};
    if (s == "sand") return {205, 185, 130, 255};
    return {90, 130, 60, 255};
}
static Color categoryColor(const std::string& c) {
    if (c == "Obstacles") return {245, 150, 40, 255};
    if (c == "Ground") return {175, 125, 70, 255};
    if (c == "Hazards") return {250, 215, 50, 255};
    if (c == "Faults") return {240, 85, 75, 255};
    if (c == "Weather and events") return {100, 170, 255, 255};
    return {190, 190, 200, 255};
}

// ------------------------------------------------------------------------------------- view
struct View { float ox, oy, w, h; double cx, cy, s; };
static Vector2 W2S(const View& v, double x, double y) { return {static_cast<float>(v.ox + v.w / 2 + (x - v.cx) * v.s), static_cast<float>(v.oy + v.h / 2 - (y - v.cy) * v.s)}; }
static Vec3 S2W(const View& v, Vector2 p) { return {v.cx + (p.x - v.ox - v.w / 2) / v.s, v.cy - (p.y - v.oy - v.h / 2) / v.s, 0}; }
static void rectCorners(double cx, double cy, double len, double wid, double hd, Vec3 out[4]) {
    double c = std::cos(hd), s = std::sin(hd), hl = len / 2, hw = wid / 2;
    const double sx[4] = {hl, hl, -hl, -hl}, sy[4] = {hw, -hw, -hw, hw};
    for (int i = 0; i < 4; ++i) out[i] = {cx + sx[i] * c - sy[i] * s, cy + sx[i] * s + sy[i] * c, 0};
}
static void drawRectW(const View& v, double cx, double cy, double len, double wid, double hd, Color fill, Color line, float thick = 1.5f) {
    Vec3 q[4]; rectCorners(cx, cy, len, wid, hd, q);
    Vector2 p[4]; for (int i = 0; i < 4; ++i) p[i] = W2S(v, q[i].x, q[i].y);
    if (fill.a) { DrawTriangle(p[0], p[2], p[1], fill); DrawTriangle(p[0], p[3], p[2], fill); DrawTriangle(p[0], p[1], p[2], fill); DrawTriangle(p[0], p[2], p[3], fill); }
    if (line.a) for (int i = 0; i < 4; ++i) DrawLineEx(p[i], p[(i + 1) % 4], thick, line);
}
static void dashedRectW(const View& v, const OrientedRect& r, Color c) {
    Vec3 q[4]; rectCorners(r.center.x, r.center.y, r.length, r.width, r.heading, q);
    for (int i = 0; i < 4; ++i) {
        Vector2 a = W2S(v, q[i].x, q[i].y), b = W2S(v, q[(i + 1) % 4].x, q[(i + 1) % 4].y);
        float len = std::hypot(b.x - a.x, b.y - a.y); int n = std::max(1, static_cast<int>(len / 8));
        for (int k = 0; k < n; k += 2) {
            float t0 = static_cast<float>(k) / n, t1 = std::min(1.f, static_cast<float>(k + 1) / n);
            DrawLineEx({a.x + (b.x - a.x) * t0, a.y + (b.y - a.y) * t0}, {a.x + (b.x - a.x) * t1, a.y + (b.y - a.y) * t1}, 2.f, c);
        }
    }
}
static void arrow(const View& v, double x, double y, double hd, float px, Color c, float thick = 2.5f) {
    Vector2 a = W2S(v, x, y);
    Vector2 tip = {a.x + static_cast<float>(std::cos(hd)) * px, a.y - static_cast<float>(std::sin(hd)) * px};
    DrawLineEx(a, tip, thick, c);
    float bx = static_cast<float>(std::cos(hd)), by = -static_cast<float>(std::sin(hd));
    Vector2 l = {tip.x - bx * 8 - by * 5, tip.y - by * 8 + bx * 5}, r = {tip.x - bx * 8 + by * 5, tip.y - by * 8 - bx * 5};
    DrawTriangle(tip, l, r, c); DrawTriangle(tip, r, l, c);
}

// ------------------------------------------------------------------------------------- editor state
struct Editor {
    std::string dataDir = "data";
    ScenarioCatalog cat; std::string catError;
    Scenario s;
    std::string openedPath;            // lesson file this scenario was opened from / saved to
    bool dirty = false;
    Json map; std::string loadedMap; std::string mapError;
    ScenarioCompile comp; RoutePlan plan; bool needCompile = true;
    std::vector<std::string> maps, vehicles, scenarios;
    int mapScroll = 0, vehScroll = 0, scnScroll = 0, catScroll = 0, itemScroll = 0;
    int tab = 0;                       // 0 lesson, 1 conditions, 2 place, 3 items
    int tool = 0;                      // 0 select, 1 place item, 2 start, 3 route, 4 finish
    int category = 0; std::string placeType;
    int sel = -1;                      // selected item
    int dragKind = 0, dragIdx = -1;    // 1 item, 2 item end, 3 trigger box, 4 start, 5 finish, 6 route point
    Vec3 dragOff; bool dragMoved = false;
    double cx = 0, cy = 0, scale = 1; bool panning = false; Vector2 panStart{}; double panCx = 0, panCy = 0;
    std::vector<Scenario> undo;
    std::map<std::string, std::string> bufs; std::string editing;
    float panelScroll = 0;
    bool confirmReplace = false;
    std::string status = "New scenario. Pick a map and a vehicle, then place items from the Place tab.";
    Color statusColor = kDim;
    void say(const std::string& m, Color c = kText) { status = m; statusColor = c; std::printf("%s\n", m.c_str()); }
    void changed() { dirty = true; needCompile = true; confirmReplace = false; }
    void snapshot() { undo.push_back(s); if (undo.size() > 100) undo.erase(undo.begin()); }
};

static void scanFiles(Editor& e) {
    e.maps.clear(); e.vehicles.clear(); e.scenarios.clear();
    std::error_code ec;
    for (auto& f : fs::directory_iterator(e.dataDir + "/maps", ec)) if (f.path().extension() == ".json") e.maps.push_back("maps/" + f.path().filename().string());
    for (auto& f : fs::directory_iterator(e.dataDir + "/vehicles", ec)) if (f.path().extension() == ".json") e.vehicles.push_back("vehicles/" + f.path().filename().string());
    for (auto& f : fs::directory_iterator(e.dataDir + "/lessons", ec)) {
        if (f.path().extension() != ".json") continue;
        std::string n = f.path().stem().string();
        if (n.rfind("scenario_", 0) == 0) e.scenarios.push_back(n);
    }
    std::sort(e.maps.begin(), e.maps.end()); std::sort(e.vehicles.begin(), e.vehicles.end()); std::sort(e.scenarios.begin(), e.scenarios.end());
}

// Nearest lane point within maxD metres: its position and travel heading.
static bool laneAt(const Json& map, double x, double y, double maxD, Vec3& proj, double& heading) {
    double best = maxD * maxD; bool found = false;
    for (auto& l : map["lanes"].items()) {
        const Json& p = l["points"];
        for (std::size_t i = 1; i < p.size(); ++i) {
            double ax = p[i - 1][0].num(), ay = p[i - 1][1].num(), bx = p[i][0].num(), by = p[i][1].num();
            double dx = bx - ax, dy = by - ay, L2 = dx * dx + dy * dy;
            if (L2 < 1e-9) continue;
            double t = clamp(((x - ax) * dx + (y - ay) * dy) / L2, 0.0, 1.0);
            double px = ax + dx * t, py = ay + dy * t, d2 = (x - px) * (x - px) + (y - py) * (y - py);
            if (d2 < best) { best = d2; proj = {px, py, 0}; heading = std::atan2(dy, dx); found = true; }
        }
    }
    return found;
}

static void fitView(Editor& e, float w, float h) {
    double x0 = 1e18, y0 = 1e18, x1 = -1e18, y1 = -1e18;
    auto add = [&](double x, double y) { x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, y); y1 = std::max(y1, y); };
    for (auto& l : e.map["lanes"].items()) for (auto& p : l["points"].items()) add(p[0].num(), p[1].num());
    for (auto& z : e.map["surface_zones"].items()) add(z["center"][0].num(), z["center"][1].num());
    for (auto& o : e.map["obstacles"].items()) add(o["center"][0].num(), o["center"][1].num());
    if (x1 < x0) { x0 = y0 = -200; x1 = y1 = 200; }
    e.cx = 0.5 * (x0 + x1); e.cy = 0.5 * (y0 + y1);
    e.scale = std::min(w / std::max(60.0, (x1 - x0) * 1.1), h / std::max(60.0, (y1 - y0) * 1.1));
}

// Fits the view to the scenario itself (start, route, finish, items) rather than the whole map.
static void fitScenario(Editor& e, float w, float h) {
    double x0 = e.s.startX, y0 = e.s.startY, x1 = x0, y1 = y0;
    auto add = [&](double x, double y) { x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, y); y1 = std::max(y1, y); };
    for (auto& p : e.s.route) add(p.x, p.y);
    if (e.s.hasFinish) add(e.s.finish.center.x, e.s.finish.center.y);
    for (auto& it : e.s.items) { add(it.x, it.y); if (it.trigger.kind == "area") add(it.trigger.area.center.x, it.trigger.area.center.y); }
    double span = std::max({x1 - x0, y1 - y0, 200.0}) * 1.25;
    e.cx = 0.5 * (x0 + x1); e.cy = 0.5 * (y0 + y1);
    e.scale = std::min(w, h) / span;
}

static void placeStartOnMap(Editor& e) {
    for (auto& l : e.map["lanes"].items()) {
        const Json& p = l["points"];
        if (p.size() < 2) continue;
        e.s.startX = p[0][0].num(); e.s.startY = p[0][1].num();
        e.s.startHeading = std::atan2(p[1][1].num() - p[0][1].num(), p[1][0].num() - p[0][0].num());
        return;
    }
    e.s.startX = e.s.startY = 0; e.s.startHeading = 0;
}

static bool loadMap(Editor& e) {
    if (e.loadedMap == e.s.map && !e.map.isNull()) return true;
    try {
        e.map = loadMapFile(e.dataDir + "/" + e.s.map, e.dataDir);
        e.loadedMap = e.s.map; e.mapError.clear();
        return true;
    } catch (const std::exception& ex) {
        e.map = Json::object(); e.loadedMap = e.s.map; e.mapError = ex.what();
        e.say("Cannot load the map " + e.s.map + ": " + ex.what(), kBad);
        return false;
    }
}

static void recompile(Editor& e) {
    loadMap(e);
    try { e.comp = compileScenario(e.s, e.cat, e.map, e.dataDir); }
    catch (const std::exception& ex) { e.comp = ScenarioCompile(); e.comp.errors.push_back(ex.what()); }
    e.plan = e.s.route.size() >= 2 && e.map["lanes"].size() ? planRoute(e.map, e.s.route) : RoutePlan();
    e.needCompile = false;
}

static std::string lessonPathFor(const Editor& e) { return e.dataDir + "/lessons/scenario_" + studioName(e.s.id) + ".json"; }

static bool saveScenario(Editor& e) {
    recompile(e);
    if (!e.comp.ok) { e.say("Cannot save: " + (e.comp.errors.empty() ? std::string("unknown error") : e.comp.errors[0]), kBad); return false; }
    std::string p = lessonPathFor(e);
    std::error_code ec;
    if (fs::exists(p, ec) && fs::path(p) != fs::path(e.openedPath) && !e.confirmReplace) {
        e.confirmReplace = true;
        e.say("A scenario called " + fs::path(p).stem().string() + " already exists. Press Save again to replace it, or change the name.", kWarn);
        return false;
    }
    fs::create_directories(e.dataDir + "/lessons", ec);
    try { e.comp.lesson.saveFile(p, 2); }
    catch (const std::exception& ex) { e.say(std::string("Cannot save: ") + ex.what(), kBad); return false; }
    e.openedPath = p; e.dirty = false; e.confirmReplace = false;
    scanFiles(e);
    e.say("Saved " + p + (e.comp.warnings.empty() ? "" : " (" + std::to_string(e.comp.warnings.size()) + " warnings, see Check)") + ". Stations list it now.", e.comp.warnings.empty() ? kGood : kWarn);
    return true;
}

static void newScenario(Editor& e, float w, float h) {
    e.snapshot();
    std::string m = e.s.map;
    e.s = Scenario(); e.s.map = m;
    e.openedPath.clear(); e.sel = -1; e.tool = 0;
    loadMap(e); placeStartOnMap(e); fitView(e, w, h);
    e.changed(); e.dirty = false;
    e.say("New scenario on " + e.s.map + ".", kText);
}

static void openScenario(Editor& e, const std::string& name, float w, float h) {
    Scenario s; std::string err;
    if (!loadScenarioFromLesson(e.dataDir + "/lessons/" + name + ".json", s, &err)) { e.say("Cannot open " + name + ": " + err, kBad); return; }
    e.snapshot();
    e.s = s; e.openedPath = e.dataDir + "/lessons/" + name + ".json"; e.sel = -1; e.tool = 0;
    loadMap(e); fitScenario(e, w, h);
    e.changed(); e.dirty = false;
    e.say("Opened " + name + " (" + std::to_string(s.items.size()) + " items).", kGood);
}

static void launchViewer(Editor& e, bool demo) {
    if (e.dirty || e.openedPath.empty()) { if (!saveScenario(e)) return; }
    std::string dir = GetApplicationDirectory();
#ifdef _WIN32
    std::string exe = dir + "ids_viewer.exe";
#else
    std::string exe = dir + "ids_viewer";
#endif
    if (!FileExists(exe.c_str())) { e.say("ids_viewer is not installed on this PC. Run the lesson from the instructor station or a driver station.", kBad); return; }
    std::string args = " --data \"" + e.dataDir + "\" --lesson \"" + e.openedPath + "\"" + (demo ? " --auto" : "");
#ifdef _WIN32
    std::string cmd = "start \"\" \"" + exe + "\"" + args;
#else
    std::string cmd = "\"" + exe + "\"" + args + " > /dev/null 2>&1 &";
#endif
    int rc = std::system(cmd.c_str());
    e.say(rc == 0 ? (demo ? "Opened the lesson in ids_viewer with the demo driver." : "Opened the lesson in ids_viewer: drive it with the wheel or keyboard.") : "Could not start ids_viewer.", rc == 0 ? kGood : kBad);
}

// ------------------------------------------------------------------------------------- fields
// Text box bound to a std::string; returns true when the value changed.
static bool textField(Editor& e, const std::string& key, Rectangle r, std::string& value, int maxLen = 120) {
    bool editing = e.editing == key;
    std::string& b = e.bufs[key];
    if (!editing) b = value;
    char buf[256]; std::snprintf(buf, sizeof buf, "%s", b.c_str());
    if (GuiTextBox(r, buf, std::min(maxLen, 250), editing)) e.editing = editing ? std::string() : key;
    b = buf;
    if (editing && b != value) { value = b; return true; }
    return false;
}
// Labelled number with - / + buttons; the value is committed when editing ends (Enter or click away).
static bool numberField(Editor& e, const std::string& key, float x, float y, float w, const std::string& label, double& v, double lo, double hi, double step, float labelW = 0.56f) {
    bool changedV = false;
    float lw = w * labelW;
    text(label, x, y + 6, 15, kText);
    float bx = x + lw, bw = w - lw - 52;
    bool editing = e.editing == key;
    std::string& b = e.bufs[key];
    char fmt[32]; double st = step > 0 ? step : 0.1;
    int dec = st >= 1 ? 0 : (st >= 0.1 ? 1 : (st >= 0.01 ? 2 : 3));
    std::snprintf(fmt, sizeof fmt, "%%.%df", dec);
    if (!editing) { char t[64]; std::snprintf(t, sizeof t, fmt, v); b = t; }
    char buf[64]; std::snprintf(buf, sizeof buf, "%s", b.c_str());
    if (GuiTextBox({bx, y, bw, 28}, buf, 30, editing)) {
        if (editing) {
            e.editing.clear();
            char* end = nullptr; double nv = std::strtod(buf, &end);
            if (end != buf) { nv = clamp(nv, lo, hi); if (nv != v) { v = nv; changedV = true; } }
        } else e.editing = key;
    }
    b = buf;
    if (GuiButton({bx + bw + 4, y, 22, 28}, "-")) { double nv = clamp(v - st, lo, hi); if (nv != v) { v = nv; changedV = true; } }
    if (GuiButton({bx + bw + 28, y, 22, 28}, "+")) { double nv = clamp(v + st, lo, hi); if (nv != v) { v = nv; changedV = true; } }
    return changedV;
}
// [<] value [>] cycler over a list of strings.
static bool cycler(float x, float y, float w, const std::string& label, const std::vector<std::string>& opts, std::string& v, float labelW = 0.42f) {
    float lw = w * labelW;
    text(label, x, y + 6, 15, kText);
    int idx = 0; for (std::size_t i = 0; i < opts.size(); ++i) if (opts[i] == v) idx = static_cast<int>(i);
    bool ch = false;
    if (GuiButton({x + lw, y, 26, 28}, "<") && !opts.empty()) { idx = (idx + static_cast<int>(opts.size()) - 1) % static_cast<int>(opts.size()); ch = true; }
    if (GuiButton({x + w - 26, y, 26, 28}, ">") && !opts.empty()) { idx = (idx + 1) % static_cast<int>(opts.size()); ch = true; }
    DrawRectangle(static_cast<int>(x + lw + 28), static_cast<int>(y), static_cast<int>(w - lw - 56), 28, {40, 45, 54, 255});
    std::string shown = opts.empty() ? v : opts[static_cast<std::size_t>(idx)];
    std::replace(shown.begin(), shown.end(), '_', ' ');
    text(shown, x + lw + 34, y + 6, 15, kText);
    if (ch) v = opts[static_cast<std::size_t>(idx)];
    return ch;
}

// ------------------------------------------------------------------------------------- map drawing
static void drawMap(const Editor& e, const View& v) {
    DrawRectangle(static_cast<int>(v.ox), static_cast<int>(v.oy), static_cast<int>(v.w), static_cast<int>(v.h), kGround);
    double g = v.s < 0.08 ? 1000 : (v.s < 1.5 ? 100 : 10);
    Vec3 tl = S2W(v, {v.ox, v.oy}), br = S2W(v, {v.ox + v.w, v.oy + v.h});
    for (double x = std::floor(tl.x / g) * g; x < br.x; x += g) { Vector2 p = W2S(v, x, 0); DrawLine(static_cast<int>(p.x), static_cast<int>(v.oy), static_cast<int>(p.x), static_cast<int>(v.oy + v.h), {70, 88, 62, 255}); }
    for (double y = std::floor(br.y / g) * g; y < tl.y; y += g) { Vector2 p = W2S(v, 0, y); DrawLine(static_cast<int>(v.ox), static_cast<int>(p.y), static_cast<int>(v.ox + v.w), static_cast<int>(p.y), {70, 88, 62, 255}); }
    const Json& m = e.map;
    for (auto& z : m["surface_zones"].items()) {
        Color c = surfaceColor(z.get("surface", "asphalt")); if (z.getBool("wet", false)) c = {60, 80, 110, 255};
        drawRectW(v, z["center"][0].num(), z["center"][1].num(), z.get("length", 5.0), z.get("width", 5.0), deg2rad(z.get("heading_deg", 0.0)), c, {0, 0, 0, 0});
    }
    for (auto& r : m["roads"].items()) {
        Color c = surfaceColor(r.get("surface", "asphalt"));
        const Json& p = r["points"];
        for (std::size_t i = 1; i < p.size(); ++i) {
            float w = static_cast<float>(std::max(1.5, 0.5 * (p[i][3].num(3.5) + p[i - 1][3].num(3.5)) * v.s));
            DrawLineEx(W2S(v, p[i - 1][0].num(), p[i - 1][1].num()), W2S(v, p[i][0].num(), p[i][1].num()), w + 0.6f, c);
        }
    }
    for (auto& rp : m["ramps"].items()) {
        double len = rp.get("up_length", 10.0) + rp.get("top_length", 0.0) + rp.get("down_length", 10.0);
        drawRectW(v, rp["center"][0].num(), rp["center"][1].num(), len, rp.get("width", 8.0), deg2rad(rp.get("heading_deg", 0.0)), {120, 110, 90, 255}, {200, 190, 160, 255});
    }
    bool roads = m["roads"].size() > 0;
    for (auto& l : m["lanes"].items()) {
        const Json& p = l["points"];
        float w = static_cast<float>(l.get("width", 3.5) * v.s);
        double acc = 0;
        for (std::size_t i = 1; i < p.size(); ++i) {
            Vector2 a = W2S(v, p[i - 1][0].num(), p[i - 1][1].num()), b = W2S(v, p[i][0].num(), p[i][1].num());
            if (!roads) DrawLineEx(a, b, std::max(2.f, w), {78, 80, 86, 255});
            double dx = p[i][0].num() - p[i - 1][0].num(), dy = p[i][1].num() - p[i - 1][1].num(), len = std::hypot(dx, dy);
            if (len < 1e-6 || v.s < 0.6) { acc += len; continue; }
            double every = v.s > 3 ? 15 : 40;
            if (std::fmod(acc, every) + len >= every) {
                double ux = dx / len, uy = dy / len, t = every - std::fmod(acc, every);
                double x = p[i - 1][0].num() + ux * t, y = p[i - 1][1].num() + uy * t;
                Vector2 tip = W2S(v, x + ux * 2.0, y + uy * 2.0), b1 = W2S(v, x - ux * 1.2 - uy * 1.0, y - uy * 1.2 + ux * 1.0), b2 = W2S(v, x - ux * 1.2 + uy * 1.0, y - uy * 1.2 - ux * 1.0);
                DrawTriangle(tip, b2, b1, {235, 235, 230, 200});
            }
            acc += len;
        }
    }
    for (auto& mk : m["markings"].items())
        drawRectW(v, mk["center"][0].num(), mk["center"][1].num(), mk.get("length", 1.0), mk.get("width", 1.0), deg2rad(mk.get("heading_deg", 0.0)), {0, 0, 0, 0}, {240, 240, 240, 200}, 1.2f);
    for (auto& c : m["controls"].items())
        for (auto& ln : c["lines"].items())
            if (v.s > 0.5) DrawLineEx(W2S(v, ln["a"][0].num(), ln["a"][1].num()), W2S(v, ln["b"][0].num(), ln["b"][1].num()), std::max(1.5f, static_cast<float>(0.3 * v.s)), WHITE);
    for (auto& o : m["obstacles"].items()) {
        if (o.get("kind", "cone") == "box") drawRectW(v, o["center"][0].num(), o["center"][1].num(), o.get("length", 1.0), o.get("width", 1.0), deg2rad(o.get("heading_deg", 0.0)), {120, 120, 125, 255}, {200, 200, 205, 255});
        else DrawCircleV(W2S(v, o["center"][0].num(), o["center"][1].num()), std::max(2.f, static_cast<float>(0.3 * v.s)), {250, 120, 30, 255});
    }
    for (auto& row : m["cone_rows"].items()) {
        double ax = row["from"][0].num(), ay = row["from"][1].num(), bx = row["to"][0].num(), by = row["to"][1].num();
        double len = std::hypot(bx - ax, by - ay), sp = row.get("spacing", 2.0);
        int n = std::max(1, static_cast<int>(std::floor(len / sp)));
        for (int i = 0; i <= n; ++i) DrawCircleV(W2S(v, ax + (bx - ax) * i / n, ay + (by - ay) * i / n), std::max(2.f, static_cast<float>(0.3 * v.s)), {250, 120, 30, 255});
    }
}

// Variables of a placed item, as the compiler fills its templates (for drawing its footprint).
static Json itemVars(const ScenarioItem& it, const ScenarioItemType& t) {
    Json vars = Json::object();
    vars["id"] = it.id; vars["event"] = it.id; vars["x"] = it.x; vars["y"] = it.y; vars["heading"] = rad2deg(it.heading);
    vars["x2"] = it.x2; vars["y2"] = it.y2; vars["length"] = std::hypot(it.x2 - it.x, it.y2 - it.y);
    for (auto& p : t.params) {
        const Json& pv = it.params[p.name];
        if (p.kind == "number") vars[p.name] = pv.isNumber() ? pv.num() : p.def; else vars[p.name] = pv.isString() ? pv.str() : p.defText;
    }
    return vars;
}
static Json firstTemplateObject(const ScenarioItemType& t) {
    for (const Json* tpl : {&t.mapTpl, &t.lessonTpl}) {
        if (!tpl->isObject()) continue;
        for (auto& kv : tpl->members()) {
            if (kv.first == "rules") continue;
            if (kv.second.isObject()) return kv.second;
            if (kv.second.isArray() && kv.second.size()) return kv.second.items()[0];
        }
    }
    return Json();
}

static void drawItems(const Editor& e, const View& v) {
    for (std::size_t i = 0; i < e.s.items.size(); ++i) {
        const ScenarioItem& it = e.s.items[i];
        const ScenarioItemType* t = e.cat.find(it.type);
        Color c = t ? categoryColor(t->category) : Color{200, 200, 200, 255};
        bool sel = static_cast<int>(i) == e.sel;
        // trigger box
        if (t && !t->commands.empty() && it.trigger.kind == "area") {
            Color tc = c; tc.a = sel ? 255 : 170;
            dashedRectW(v, it.trigger.area, tc);
            if (t->shape != "none") DrawLineEx(W2S(v, it.trigger.area.center.x, it.trigger.area.center.y), W2S(v, it.x, it.y), 1.f, {tc.r, tc.g, tc.b, 120});
            Vector2 tcp = W2S(v, it.trigger.area.center.x, it.trigger.area.center.y);
            if (sel) DrawCircleV(tcp, 6, tc);
            if (v.s > 0.8) text("trigger", tcp.x + 8, tcp.y - 8, 13, tc);
        }
        if (!t || t->shape == "none") {
            if (t && it.trigger.kind == "area" && v.s > 0.5) text(t->label, W2S(v, it.trigger.area.center.x, it.trigger.area.center.y).x + 8, W2S(v, it.trigger.area.center.x, it.trigger.area.center.y).y + 6, 14, c);
            continue;
        }
        Json o = fillScenarioTemplate(firstTemplateObject(*t), itemVars(it, *t));
        Color fill = c; fill.a = t->category == "Ground" ? 120 : 200;
        Vector2 sp = W2S(v, it.x, it.y);
        if (t->shape == "line") {
            double len = std::hypot(it.x2 - it.x, it.y2 - it.y), spc = std::max(0.5, o.get("spacing", 2.0));
            int n = std::max(1, static_cast<int>(std::floor(len / spc)));
            DrawLineEx(sp, W2S(v, it.x2, it.y2), 1.f, {c.r, c.g, c.b, 140});
            for (int k = 0; k <= n; ++k) DrawCircleV(W2S(v, it.x + (it.x2 - it.x) * k / n, it.y + (it.y2 - it.y) * k / n), std::max(3.f, static_cast<float>(0.35 * v.s)), c);
            DrawCircleLines(static_cast<int>(W2S(v, it.x2, it.y2).x), static_cast<int>(W2S(v, it.x2, it.y2).y), 7, sel ? WHITE : c);
        } else if (o.has("length") && o["length"].isNumber()) {
            drawRectW(v, it.x, it.y, o["length"].num(), o.get("width", 0.6), it.heading, fill, sel ? WHITE : Color{c.r, c.g, c.b, 255}, sel ? 2.5f : 1.5f);
        } else if (o.has("radius_m")) {
            DrawCircleV(sp, std::max(4.f, static_cast<float>(o["radius_m"].num() * v.s)), fill);
        }
        // marker with the item's initial
        float r = 9;
        DrawCircleV(sp, r, c);
        DrawCircleLines(static_cast<int>(sp.x), static_cast<int>(sp.y), r, sel ? WHITE : Color{20, 20, 20, 255});
        std::string glyph = t->category == "Faults" ? "!" : t->label.substr(0, 1);
        text(glyph, sp.x - textW(glyph, 15) / 2, sp.y - 8, 15, {20, 20, 20, 255});
        if (t->shape == "point") arrow(v, it.x, it.y, it.heading, 22, sel ? WHITE : Color{c.r, c.g, c.b, 200}, 2.f);
        if (sel) DrawCircleLines(static_cast<int>(sp.x), static_cast<int>(sp.y), r + 5, WHITE);
        if (v.s > 0.5 || sel) text(t->label, sp.x + 13, sp.y + 4, 14, sel ? WHITE : Color{255, 245, 210, 230});
    }
}

static void drawLessonMarks(const Editor& e, const View& v) {
    // route
    if (e.plan.ok) for (std::size_t i = 1; i < e.plan.path.size(); ++i)
        DrawLineEx(W2S(v, e.plan.path[i - 1].x, e.plan.path[i - 1].y), W2S(v, e.plan.path[i].x, e.plan.path[i].y), 3.0f, {40, 220, 230, 255});
    for (std::size_t i = 0; i < e.s.route.size(); ++i) {
        Vector2 sp = W2S(v, e.s.route[i].x, e.s.route[i].y);
        Color c = i == 0 ? kGood : (i + 1 == e.s.route.size() && e.s.route.size() > 1 ? kBad : kWarn);
        DrawCircleV(sp, 7, c); DrawCircleLines(static_cast<int>(sp.x), static_cast<int>(sp.y), 7, BLACK);
        text(i == 0 ? "Route start" : (i + 1 == e.s.route.size() ? "Route end" : "Via"), sp.x + 9, sp.y - 9, 14, WHITE);
    }
    // finish (route: from the compiled lesson; free drive: the scenario's box)
    if (e.comp.ok && e.comp.lesson.has("finish")) {
        const Json& f = e.comp.lesson["finish"];
        OrientedRect r; r.center = {f["center"][0].num(), f["center"][1].num(), 0}; r.length = f.get("length", 10.0); r.width = f.get("width", 4.0); r.heading = deg2rad(f.get("heading_deg", 0.0));
        drawRectW(v, r.center.x, r.center.y, r.length, r.width, r.heading, {255, 255, 255, 40}, kGood, 2.f);
        Vector2 c = W2S(v, r.center.x, r.center.y);
        text("FINISH", c.x - 22, c.y - 7, 14, kGood);
    } else if (e.s.hasFinish) {
        drawRectW(v, e.s.finish.center.x, e.s.finish.center.y, e.s.finish.length, e.s.finish.width, e.s.finish.heading, {255, 255, 255, 40}, kGood, 2.f);
    }
    // start
    double sx = e.s.startX, sy = e.s.startY, sh = e.s.startHeading;
    if (e.plan.ok) { sx = e.plan.path.front().x; sy = e.plan.path.front().y; sh = e.plan.startHeading; }
    drawRectW(v, sx, sy, 4.8, 1.9, sh, {70, 200, 110, 200}, WHITE, 1.5f);
    arrow(v, sx, sy, sh, 30, kGood, 3.f);
    Vector2 st = W2S(v, sx, sy);
    text("START", st.x + 10, st.y + 8, 15, kGood);
}

// ------------------------------------------------------------------------------------- hit testing
static double pxDist(Vector2 a, Vector2 b) { return std::hypot(a.x - b.x, a.y - b.y); }

static bool pickHandle(Editor& e, const View& v, Vector2 m) {
    // selected item's handles first, then any item marker, trigger boxes, start, finish, route points
    auto tryItem = [&](int i, bool handlesOnly) -> bool {
        const ScenarioItem& it = e.s.items[static_cast<std::size_t>(i)];
        const ScenarioItemType* t = e.cat.find(it.type);
        if (t && t->shape == "line" && pxDist(m, W2S(v, it.x2, it.y2)) < 10) { e.dragKind = 2; e.dragIdx = i; return true; }
        if (t && !t->commands.empty() && it.trigger.kind == "area" && pxDist(m, W2S(v, it.trigger.area.center.x, it.trigger.area.center.y)) < 10) { e.dragKind = 3; e.dragIdx = i; return true; }
        if (handlesOnly) return false;
        if ((!t || t->shape != "none") && pxDist(m, W2S(v, it.x, it.y)) < 12) { e.dragKind = 1; e.dragIdx = i; return true; }
        return false;
    };
    if (e.sel >= 0 && e.sel < static_cast<int>(e.s.items.size()) && tryItem(e.sel, false)) return true;
    for (int i = static_cast<int>(e.s.items.size()) - 1; i >= 0; --i) if (tryItem(i, false)) return true;
    // trigger boxes by area (clicking inside a box selects its item)
    Vec3 w = S2W(v, m);
    for (int i = static_cast<int>(e.s.items.size()) - 1; i >= 0; --i) {
        const ScenarioItem& it = e.s.items[static_cast<std::size_t>(i)];
        const ScenarioItemType* t = e.cat.find(it.type);
        if (t && !t->commands.empty() && it.trigger.kind == "area" && it.trigger.area.contains(w.x, w.y)) { e.dragKind = 3; e.dragIdx = i; return true; }
    }
    for (int i = static_cast<int>(e.s.route.size()) - 1; i >= 0; --i)
        if (pxDist(m, W2S(v, e.s.route[static_cast<std::size_t>(i)].x, e.s.route[static_cast<std::size_t>(i)].y)) < 10) { e.dragKind = 6; e.dragIdx = i; return true; }
    if (e.s.route.size() < 2 && pxDist(m, W2S(v, e.s.startX, e.s.startY)) < 14) { e.dragKind = 4; e.dragIdx = -1; return true; }
    if (e.s.route.size() < 2 && e.s.hasFinish && e.s.finish.contains(w.x, w.y)) { e.dragKind = 5; e.dragIdx = -1; return true; }
    return false;
}

// Moves what is being dragged so that its handle sits at world point w (with the grab offset).
static void dragTo(Editor& e, Vec3 w) {
    Vec3 p{w.x - e.dragOff.x, w.y - e.dragOff.y, 0};
    if (e.dragKind == 1 && e.dragIdx >= 0) {
        ScenarioItem& it = e.s.items[static_cast<std::size_t>(e.dragIdx)];
        double dx = p.x - it.x, dy = p.y - it.y;
        it.x += dx; it.y += dy; it.x2 += dx; it.y2 += dy;
        it.trigger.area.center.x += dx; it.trigger.area.center.y += dy;   // the trigger box moves with its item
    } else if (e.dragKind == 2 && e.dragIdx >= 0) {
        ScenarioItem& it = e.s.items[static_cast<std::size_t>(e.dragIdx)];
        it.x2 = p.x; it.y2 = p.y; it.heading = std::atan2(it.y2 - it.y, it.x2 - it.x);
    } else if (e.dragKind == 3 && e.dragIdx >= 0) {
        e.s.items[static_cast<std::size_t>(e.dragIdx)].trigger.area.center = p;
    } else if (e.dragKind == 4) { e.s.startX = p.x; e.s.startY = p.y; }
    else if (e.dragKind == 5) { e.s.finish.center = p; }
    else if (e.dragKind == 6 && e.dragIdx >= 0) { e.s.route[static_cast<std::size_t>(e.dragIdx)] = p; }
}
static Vec3 handlePos(const Editor& e) {
    if (e.dragKind == 1) return {e.s.items[static_cast<std::size_t>(e.dragIdx)].x, e.s.items[static_cast<std::size_t>(e.dragIdx)].y, 0};
    if (e.dragKind == 2) return {e.s.items[static_cast<std::size_t>(e.dragIdx)].x2, e.s.items[static_cast<std::size_t>(e.dragIdx)].y2, 0};
    if (e.dragKind == 3) return e.s.items[static_cast<std::size_t>(e.dragIdx)].trigger.area.center;
    if (e.dragKind == 4) return {e.s.startX, e.s.startY, 0};
    if (e.dragKind == 5) return e.s.finish.center;
    if (e.dragKind == 6) return e.s.route[static_cast<std::size_t>(e.dragIdx)];
    return {};
}

static void rotateSelected(Editor& e, double deg) {
    if (e.sel < 0 || e.sel >= static_cast<int>(e.s.items.size())) return;
    e.snapshot();
    ScenarioItem& it = e.s.items[static_cast<std::size_t>(e.sel)];
    double a = deg2rad(deg);
    it.heading = wrapAngle(it.heading + a);
    if (e.cat.find(it.type) && e.cat.find(it.type)->shape == "line") {
        double dx = it.x2 - it.x, dy = it.y2 - it.y;
        it.x2 = it.x + dx * std::cos(a) - dy * std::sin(a); it.y2 = it.y + dx * std::sin(a) + dy * std::cos(a);
    }
    // the trigger box turns about the item
    double tx = it.trigger.area.center.x - it.x, ty = it.trigger.area.center.y - it.y;
    it.trigger.area.center = {it.x + tx * std::cos(a) - ty * std::sin(a), it.y + tx * std::sin(a) + ty * std::cos(a), 0};
    it.trigger.area.heading = wrapAngle(it.trigger.area.heading + a);
    e.changed();
}

// ------------------------------------------------------------------------------------- panels
static float panelLesson(Editor& e, float x, float y, float w, const View& v) {
    text("Scenario", x, y, 19, kText); y += 26;
    GuiLabel({x, y, w, 18}, "Open a saved scenario"); y += 20;
    std::string list; for (std::size_t i = 0; i < e.scenarios.size(); ++i) list += (i ? ";" : "") + e.scenarios[i];
    int act = -1;
    GuiListView({x, y, w, 96}, list.c_str(), &e.scnScroll, &act); y += 102;
    if (act >= 0 && act < static_cast<int>(e.scenarios.size())) openScenario(e, e.scenarios[static_cast<std::size_t>(act)], v.w, v.h);
    if (GuiButton({x, y, w, 28}, "New scenario on this map")) newScenario(e, v.w, v.h);
    y += 38;
    text("Name (file: scenario_<name>.json)", x, y, 15, kDim); y += 19;
    if (textField(e, "id", {x, y, w, 28}, e.s.id, 60)) e.changed();
    y += 34;
    text("Title shown to trainee and instructor", x, y, 15, kDim); y += 19;
    if (textField(e, "title", {x, y, w, 28}, e.s.title, 120)) e.changed();
    y += 34;
    std::string lv = e.s.level;
    if (cycler(x, y, w, "Level", {"basic", "intermediate", "advanced"}, lv)) { e.snapshot(); e.s.level = lv; e.changed(); }
    y += 36;
    text("Map", x, y, 15, kDim); y += 19;
    std::string ml; int mi = -1;
    for (std::size_t i = 0; i < e.maps.size(); ++i) { ml += (i ? ";" : "") + e.maps[i].substr(5); if (e.maps[i] == e.s.map) mi = static_cast<int>(i); }
    int prev = mi;
    GuiListView({x, y, w, 104}, ml.c_str(), &e.mapScroll, &mi); y += 110;
    if (mi != prev && mi >= 0) {
        e.snapshot();
        e.s.map = e.maps[static_cast<std::size_t>(mi)]; e.s.route.clear(); e.s.hasFinish = false;
        loadMap(e); placeStartOnMap(e); fitView(e, v.w, v.h); e.changed();
        if (!e.s.items.empty()) e.say("Map changed: check that the placed items are still where you want them.", kWarn);
    }
    text("Vehicle", x, y, 15, kDim); y += 19;
    std::string vl; int vi = -1;
    for (std::size_t i = 0; i < e.vehicles.size(); ++i) { vl += (i ? ";" : "") + e.vehicles[i].substr(9); if (e.vehicles[i] == e.s.vehicle) vi = static_cast<int>(i); }
    prev = vi;
    GuiListView({x, y, w, 104}, vl.c_str(), &e.vehScroll, &vi); y += 110;
    if (vi != prev && vi >= 0) { e.snapshot(); e.s.vehicle = e.vehicles[static_cast<std::size_t>(vi)]; e.changed(); }
    double pay = e.s.payloadKg;
    if (numberField(e, "payload", x, y, w, "Load (kg)", pay, 0, 60000, 100)) { e.snapshot(); e.s.payloadKg = pay; e.changed(); }
    y += 34;
    bool eng = e.s.engineRunning;
    GuiCheckBox({x, y + 5, 18, 18}, "Start with the engine running", &eng); y += 30;
    if (eng != e.s.engineRunning) { e.snapshot(); e.s.engineRunning = eng; e.changed(); }

    text("Start, route and finish", x, y, 17, kText); y += 24;
    float bw = (w - 8) / 3;
    if (GuiButton({x, y, bw, 28}, e.tool == 2 ? "Click map..." : "Set start")) e.tool = e.tool == 2 ? 0 : 2;
    if (GuiButton({x + bw + 4, y, bw, 28}, e.tool == 3 ? "Done" : "Draw route")) e.tool = e.tool == 3 ? 0 : 3;
    if (GuiButton({x + 2 * bw + 8, y, bw, 28}, e.tool == 4 ? "Click map..." : "Finish box")) e.tool = e.tool == 4 ? 0 : 4;
    y += 34;
    if (e.s.route.size() >= 2) {
        char b[160];
        if (e.plan.ok) std::snprintf(b, sizeof b, "Route %.2f km. The trainee starts at its start and finishes in the box at its end.", e.plan.length / 1000);
        else std::snprintf(b, sizeof b, "No legal route through these points.");
        y += wrapped(b, x, y, w, 14, e.plan.ok ? kGood : kBad);
        if (GuiButton({x, y + 2, w, 26}, "Clear route (free drive)")) { e.snapshot(); e.s.route.clear(); e.changed(); }
        y += 34;
        double cr = e.s.cruiseKph;
        if (numberField(e, "cruise", x, y, w, "Demo driver km/h (0 auto)", cr, 0, 120, 5)) { e.snapshot(); e.s.cruiseKph = cr; e.changed(); }
        y += 34;
    } else {
        y += wrapped(e.tool == 3 ? "Click the route start, any via points and the end on the lanes, in the direction of travel. Backspace removes a point."
                                 : "Free drive from the start. Draw a route for a route drive with a finish box, or add a finish box.", x, y, w, 14, kDim);
        if (e.s.hasFinish && GuiButton({x, y + 2, w, 26}, "Remove finish box")) { e.snapshot(); e.s.hasFinish = false; e.changed(); }
        if (e.s.hasFinish) y += 32;
        double sl = e.s.speedLimitKph;
        if (numberField(e, "speedlim", x, y + 4, w, "Speed limit (km/h)", sl, 5, 200, 5)) { e.snapshot(); e.s.speedLimitKph = sl; e.changed(); }
        y += 38;
    }
    double tl = e.s.timeLimit;
    if (numberField(e, "timelimit", x, y, w, "Time limit s (0 auto)", tl, 0, 7200, 30)) { e.snapshot(); e.s.timeLimit = tl; e.changed(); }
    y += 34;
    double pm = e.s.passMark;
    if (numberField(e, "passmark", x, y, w, "Pass mark", pm, 0, 100, 5)) { e.snapshot(); e.s.passMark = pm; e.changed(); }
    y += 34;
    text("Description (optional)", x, y, 15, kDim); y += 19;
    if (textField(e, "desc", {x, y, w, 28}, e.s.description, 250)) e.changed();
    y += 36;
    return y;
}

static float panelConditions(Editor& e, float x, float y, float w) {
    text("Weather and time of day", x, y, 19, kText); y += 28;
    // one weather word (the lesson file may hold more, e.g. "rain full_moon"; the first one is shown)
    std::string wv = e.s.weather.empty() ? "clear" : e.s.weather.substr(0, e.s.weather.find(' '));
    if (cycler(x, y, w, "Weather", {"clear", "drizzle", "rain", "storm", "fog", "dense_fog", "harmattan", "dense_harmattan", "wet", "dry_season", "rainy_season"}, wv)) { e.snapshot(); e.s.weather = wv; e.changed(); }
    y += 36;
    text("Time of day (HH:MM, 24 h)", x, y + 6, 15, kText);
    if (textField(e, "time", {x + w * 0.62f, y, w * 0.38f, 28}, e.s.timeOfDay, 8)) e.changed();
    y += 34;
    float bw = (w - 12) / 4;
    const char* quick[4][2] = {{"Dawn", "06:20"}, {"Noon", "12:00"}, {"Dusk", "18:15"}, {"Night", "21:30"}};
    for (int i = 0; i < 4; ++i) if (GuiButton({x + i * (bw + 4), y, bw, 26}, quick[i][0])) { e.snapshot(); e.s.timeOfDay = quick[i][1]; e.changed(); }
    y += 36;
    y += wrapped("Weather can also change during the drive: place a \"Weather changes\" item from the Place tab.", x, y, w, 14, kDim) + 12;

    text("AI traffic and pedestrians", x, y, 19, kText); y += 28;
    bool tr = e.s.traffic;
    GuiCheckBox({x, y + 5, 18, 18}, "Traffic on the roads", &tr); y += 32;
    if (tr != e.s.traffic) { e.snapshot(); e.s.traffic = tr; e.changed(); }
    if (e.s.traffic) {
        double nv = e.s.trafficVehicles, np = e.s.trafficPedestrians, sd = e.s.trafficSeed, cs = e.s.carelessShare * 100;
        if (numberField(e, "tveh", x, y, w, "AI vehicles", nv, 0, 80, 1)) { e.snapshot(); e.s.trafficVehicles = static_cast<int>(nv); e.changed(); }
        y += 34;
        if (numberField(e, "tped", x, y, w, "Pedestrians", np, 0, 120, 1)) { e.snapshot(); e.s.trafficPedestrians = static_cast<int>(np); e.changed(); }
        y += 34;
        if (numberField(e, "tcare", x, y, w, "Careless pedestrians %", cs, 0, 100, 1)) { e.snapshot(); e.s.carelessShare = cs / 100; e.changed(); }
        y += 34;
        if (numberField(e, "tseed", x, y, w, "Traffic pattern (seed)", sd, 1, 99999, 1)) { e.snapshot(); e.s.trafficSeed = static_cast<int>(sd); e.changed(); }
        y += 34;
        y += wrapped("The same pattern number gives the same traffic every run, so trainees can be compared fairly.", x, y, w, 14, kDim) + 6;
        if (e.map["lanes"].size() == 0) y += wrapped("This map has no lanes, so no traffic will run on it.", x, y, w, 14, kWarn) + 6;
    }
    return y;
}

static float panelPlace(Editor& e, float x, float y, float w) {
    if (!e.catError.empty()) { return y + wrapped("Catalogue problem: " + e.catError, x, y, w, 15, kBad); }
    text("Place on the map", x, y, 19, kText); y += 26;
    auto cats = e.cat.categories();
    for (std::size_t i = 0; i < cats.size(); ++i) {
        float bw = (w - 4) / 2;
        Rectangle r = {x + (i % 2) * (bw + 4), y + (i / 2) * 32.f, bw, 28};
        Color c = categoryColor(cats[i]);
        if (static_cast<int>(i) == e.category) DrawRectangleRec({r.x - 2, r.y - 2, r.width + 4, r.height + 4}, c);
        if (GuiButton(r, cats[i].c_str())) { e.category = static_cast<int>(i); e.catScroll = 0; }
    }
    y += ((cats.size() + 1) / 2) * 32.f + 8;
    if (e.category >= static_cast<int>(cats.size())) e.category = 0;
    std::vector<const ScenarioItemType*> types;
    for (auto& t : e.cat.types()) if (!cats.empty() && t.category == cats[static_cast<std::size_t>(e.category)]) types.push_back(&t);
    for (auto* t : types) {
        bool active = e.tool == 1 && e.placeType == t->type;
        Rectangle r = {x, y, w, 30};
        if (active) DrawRectangleRec({r.x - 2, r.y - 2, r.width + 4, r.height + 4}, kAccent);
        std::string lbl = t->label + (t->needs.empty() ? "" : "  *");
        if (GuiButton(r, lbl.c_str())) {
            if (active) e.tool = 0;
            else {
                e.tool = 1; e.placeType = t->type;
                e.say("Click on the map to place: " + t->label + (t->shape == "none" ? " (it is not drawn on the map; its trigger box is)" : ""), kText);
            }
        }
        y += 34;
    }
    y += 4;
    for (auto* t : types) if (e.tool == 1 && e.placeType == t->type) {
        if (!t->help.empty()) y += wrapped(t->help, x, y, w, 14, kDim) + 4;
        if (!t->commands.empty()) y += wrapped("It fires when the trainee drives into its trigger box (drag the dashed box), at a time or at the start.", x, y, w, 14, kDim) + 4;
        else y += wrapped("It is part of the scene from the start.", x, y, w, 14, kDim) + 4;
    }
    bool anyNeeds = false; for (auto* t : types) anyNeeds = anyNeeds || !t->needs.empty();
    if (anyNeeds) y += wrapped("* needs a newer simulator update on the stations (shown when you save).", x, y + 4, w, 14, kWarn) + 8;
    y += wrapped("New items face along the nearest lane. Q / E turn the selected item left / right, Delete removes it.", x, y + 4, w, 14, kDim) + 8;
    return y;
}

static float panelItems(Editor& e, float x, float y, float w) {
    text("Placed items (" + std::to_string(e.s.items.size()) + ")", x, y, 19, kText); y += 26;
    std::string list;
    for (std::size_t i = 0; i < e.s.items.size(); ++i) {
        const ScenarioItemType* t = e.cat.find(e.s.items[i].type);
        list += (i ? ";" : "") + e.s.items[i].id + "  -  " + (t ? t->label : std::string("unknown type"));
    }
    int act = e.sel;
    GuiListView({x, y, w, 150}, list.c_str(), &e.itemScroll, &act);
    if (act != e.sel) e.sel = act;
    y += 158;
    if (e.sel < 0 || e.sel >= static_cast<int>(e.s.items.size())) {
        return y + wrapped("Select an item here or click it on the map to change it.", x, y, w, 14, kDim);
    }
    ScenarioItem& it = e.s.items[static_cast<std::size_t>(e.sel)];
    const ScenarioItemType* t = e.cat.find(it.type);
    Color cc = t ? categoryColor(t->category) : kBad;
    text(t ? t->label : ("Unknown type: " + it.type), x, y, 18, cc); y += 24;
    if (t && !t->needs.empty()) y += wrapped("Needs the " + t->needs + " update on the stations.", x, y, w, 14, kWarn) + 4;
    text("Name", x, y + 6, 15, kText);
    if (textField(e, "item_id_" + std::to_string(e.sel), {x + w * 0.3f, y, w * 0.7f, 28}, it.id, 40)) { e.changed(); }
    y += 34;
    if (t && t->shape != "none") {
        double px = it.x, py = it.y, hd = rad2deg(it.heading);
        bool mv = false;
        mv |= numberField(e, "ix", x, y, w / 2 - 4, "X", px, -1e6, 1e6, 0.5, 0.22f);
        mv |= numberField(e, "iy", x + w / 2 + 4, y, w / 2 - 4, "Y", py, -1e6, 1e6, 0.5, 0.22f);
        if (mv) { e.snapshot(); double dx = px - it.x, dy = py - it.y; it.x = px; it.y = py; it.x2 += dx; it.y2 += dy; it.trigger.area.center.x += dx; it.trigger.area.center.y += dy; e.changed(); }
        y += 34;
        if (t->shape == "point") {
            if (numberField(e, "ihd", x, y, w, "Heading (deg)", hd, -360, 360, 15)) rotateSelected(e, hd - rad2deg(it.heading));
            y += 34;
        } else {
            double len = std::hypot(it.x2 - it.x, it.y2 - it.y), hd2 = rad2deg(std::atan2(it.y2 - it.y, it.x2 - it.x));
            if (numberField(e, "ilen", x, y, w, "Length (m)", len, 1, 2000, 1)) { e.snapshot(); it.x2 = it.x + std::cos(deg2rad(hd2)) * len; it.y2 = it.y + std::sin(deg2rad(hd2)) * len; e.changed(); }
            y += 34;
        }
    }
    if (t && !t->commands.empty()) {
        text("Fires", x, y, 17, kText); y += 22;
        int k = it.trigger.kind == "time" ? 1 : (it.trigger.kind == "start" ? 2 : 0);
        int prev = k;
        GuiToggleGroup({x, y, (w - 8) / 3, 28}, "Trigger box;At a time;At start", &k);
        y += 36;
        if (k != prev) { e.snapshot(); it.trigger.kind = k == 0 ? "area" : (k == 1 ? "time" : "start"); e.changed(); }
        if (it.trigger.kind == "area") {
            double tl = it.trigger.area.length, tw = it.trigger.area.width;
            if (numberField(e, "tlen", x, y, w, "Box length (m)", tl, 1, 200, 1)) { e.snapshot(); it.trigger.area.length = tl; e.changed(); }
            y += 34;
            if (numberField(e, "twid", x, y, w, "Box width (m)", tw, 1, 200, 1)) { e.snapshot(); it.trigger.area.width = tw; e.changed(); }
            y += 34;
            if (GuiButton({x, y, w, 26}, "Put the box on the item")) { e.snapshot(); it.trigger.area.center = {it.x, it.y, 0}; it.trigger.area.heading = it.heading; e.changed(); }
            y += 32;
        } else if (it.trigger.kind == "time") {
            double at = it.trigger.atTime;
            if (numberField(e, "tat", x, y, w, "Seconds after start", at, 0, 7200, 5)) { e.snapshot(); it.trigger.atTime = at; e.changed(); }
            y += 34;
        }
    }
    if (t) {
        if (!t->params.empty()) { text("Settings", x, y, 17, kText); y += 22; }
        for (auto& p : t->params) {
            std::string key = "p_" + std::to_string(e.sel) + "_" + p.name;
            if (p.kind == "number") {
                double val = it.params[p.name].isNumber() ? it.params[p.name].num() : p.def;
                if (numberField(e, key, x, y, w, p.label, val, p.min, p.max, p.step)) { e.snapshot(); it.params[p.name] = val; e.changed(); }
                y += 34;
            } else if (p.kind == "choice") {
                std::string val = it.params[p.name].isString() ? it.params[p.name].str() : p.defText;
                if (cycler(x, y, w, p.label, p.options, val, 0.5f)) { e.snapshot(); it.params[p.name] = val; e.changed(); }
                y += 34;
            } else {
                text(p.label, x, y, 15, kDim); y += 19;
                std::string val = it.params[p.name].isString() ? it.params[p.name].str() : p.defText;
                if (textField(e, key, {x, y, w, 28}, val, 120)) { it.params[p.name] = val; e.changed(); }
                y += 34;
            }
        }
        if (!t->help.empty()) y += wrapped(t->help, x, y + 2, w, 14, kDim) + 6;
    }
    float bw = (w - 8) / 3;
    if (GuiButton({x, y, bw, 28}, "Turn left 15")) rotateSelected(e, 15);
    if (GuiButton({x + bw + 4, y, bw, 28}, "Turn right 15")) rotateSelected(e, -15);
    if (GuiButton({x + 2 * bw + 8, y, bw, 28}, "Duplicate")) {
        e.snapshot();
        ScenarioItem c = it; c.id = e.s.newItemId(it.type); c.x += 6; c.y += 6; c.x2 += 6; c.y2 += 6; c.trigger.area.center.x += 6; c.trigger.area.center.y += 6;
        e.s.items.push_back(c); e.sel = static_cast<int>(e.s.items.size()) - 1; e.changed();
        return y + 34;
    }
    y += 34;
    if (GuiButton({x, y, w, 28}, "Remove this item (Delete)")) { e.snapshot(); e.s.items.erase(e.s.items.begin() + e.sel); e.sel = -1; e.changed(); }
    y += 36;
    return y;
}

// ------------------------------------------------------------------------------------- main
int main(int argc, char** argv) {
    Editor e;
    std::string openName, checkPath, screenshotPath; double screenshotAt = -1; int width = 1560, height = 940, startTab = -1, selectItem = -1;
    std::string viewArg; double viewScale = 0; Vec3 viewC;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "--data") e.dataDir = next();
        else if (a == "--open") openName = next();
        else if (a == "--check") checkPath = next();
        else if (a == "--size") { width = std::atoi(next().c_str()); height = std::atoi(next().c_str()); }
        else if (a == "--screenshot") { screenshotAt = std::atof(next().c_str()); screenshotPath = next(); }
        else if (a == "--tab") { std::string t = next(); startTab = t == "conditions" ? 1 : t == "place" ? 2 : t == "items" ? 3 : 0; }
        else if (a == "--select") selectItem = std::atoi(next().c_str());
        else if (a == "--view") { std::string v = next(); auto c = v.find(','); viewC = {std::atof(v.substr(0, c).c_str()), std::atof(v.substr(c + 1).c_str()), 0}; viewScale = std::atof(next().c_str()); }
        else {
            std::printf("usage: ids_scenario [--data DIR] [--open scenario_NAME] [--check LESSON.json] [--size W H]\n"
                        "  Scenario Editor: build training scenarios (hazards, faults, traffic, weather, triggers) on any map.\n"
                        "  --check: rebuild a saved scenario lesson and print its errors and warnings (exit 1 on errors).\n");
            return a == "--help" || a == "-h" ? 0 : 2;
        }
    }
    try { e.cat = ScenarioCatalog::load(e.dataDir + "/scenario/catalog.json"); }
    catch (const std::exception& ex) { e.catError = ex.what(); }

    if (!checkPath.empty()) {
        if (!e.catError.empty()) { std::printf("catalogue: %s\n", e.catError.c_str()); return 1; }
        Scenario s; std::string err;
        if (!loadScenarioFromLesson(checkPath, s, &err)) { std::printf("%s: %s\n", checkPath.c_str(), err.c_str()); return 1; }
        e.s = s; loadMap(e);
        ScenarioCompile c = compileScenario(s, e.cat, e.map, e.dataDir);
        for (auto& m : c.errors) std::printf("error: %s\n", m.c_str());
        for (auto& m : c.warnings) std::printf("warning: %s\n", m.c_str());
        if (c.ok) {
            bool same = c.lesson.dump() == Json::loadFile(checkPath).dump();
            std::printf("%s: OK, %zu items, %zu events%s\n", checkPath.c_str(), s.items.size(), c.lesson["events"].size(), same ? "" : " (the saved lesson differs from a fresh build: open and save it again)");
        }
        return c.ok ? 0 : 1;
    }

    scanFiles(e);
    SetConfigFlags(FLAG_MSAA_4X_HINT | FLAG_WINDOW_RESIZABLE | FLAG_VSYNC_HINT);
    InitWindow(width, height, "IDS Scenario Editor");
    SetWindowMinSize(1280, 760);
    SetTargetFPS(60);
    SetExitKey(KEY_NULL);
    applyStyle();
    const float panelW = 400;
    float W0 = static_cast<float>(GetScreenWidth()), H0 = static_cast<float>(GetScreenHeight());
    if (!openName.empty()) openScenario(e, openName, W0 - panelW, H0 - 70);
    else { loadMap(e); placeStartOnMap(e); fitView(e, W0 - panelW, H0 - 70); e.dirty = false; }
    if (startTab >= 0) e.tab = startTab;
    if (selectItem >= 0 && selectItem < static_cast<int>(e.s.items.size())) { e.sel = selectItem; if (startTab < 0) e.tab = 3; }
    if (viewScale > 0) { e.cx = viewC.x; e.cy = viewC.y; e.scale = viewScale; }
    if (!e.catError.empty()) e.say("Cannot read data/scenario/catalog.json: " + e.catError, kBad);
    double t0 = GetTime();

    while (!WindowShouldClose()) {
        if (e.needCompile && e.dragKind == 0) recompile(e);
        float W = static_cast<float>(GetScreenWidth()), H = static_cast<float>(GetScreenHeight());
        const float barH = 70;
        View v{panelW, 0, W - panelW, H - barH, e.cx, e.cy, e.scale};
        Vector2 m = GetMousePosition();
        bool overMap = m.x > v.ox && m.y < v.oy + v.h;
        bool typing = !e.editing.empty();

        if (overMap) {
            float wh = GetMouseWheelMove();
            if (wh != 0) {
                Vec3 before = S2W(v, m);
                e.scale = clamp(e.scale * std::pow(1.2, wh), 0.01, 60.0); v.s = e.scale;
                Vec3 after = S2W(v, m);
                e.cx += before.x - after.x; e.cy += before.y - after.y;
            }
            if (IsMouseButtonPressed(MOUSE_BUTTON_MIDDLE) || IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) { e.panning = true; e.panStart = m; e.panCx = e.cx; e.panCy = e.cy; }
        } else if (m.x < panelW) {
            float wh = GetMouseWheelMove();
            e.panelScroll = std::max(0.f, e.panelScroll - wh * 40);
        }
        if (e.panning) {
            e.cx = e.panCx - (m.x - e.panStart.x) / e.scale; e.cy = e.panCy + (m.y - e.panStart.y) / e.scale;
            if (IsMouseButtonReleased(MOUSE_BUTTON_MIDDLE) || IsMouseButtonReleased(MOUSE_BUTTON_RIGHT)) e.panning = false;
        }
        v.cx = e.cx; v.cy = e.cy; v.s = e.scale;
        Vec3 mw = S2W(v, m);

        // map clicks
        if (overMap && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            if (typing) e.editing.clear();
            Vec3 lp; double lh = 0;
            bool onLane = laneAt(e.map, mw.x, mw.y, std::max(6.0, 14.0 / e.scale), lp, lh);
            if (e.tool == 1) {
                const ScenarioItemType* t = e.cat.find(e.placeType);
                if (t) {
                    e.snapshot();
                    double hd = onLane ? lh : 0;
                    ScenarioItem it = makeScenarioItem(e.s, *t, mw.x, mw.y, hd);
                    e.s.items.push_back(it);
                    e.sel = static_cast<int>(e.s.items.size()) - 1;
                    e.changed();
                    e.say("Placed " + t->label + " as '" + it.id + "'." + (t->commands.empty() ? "" : " Drag its dashed trigger box to where it should fire."), kGood);
                    if (!(IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT))) { e.tool = 0; e.tab = 3; }
                }
            } else if (e.tool == 2) {
                e.snapshot();
                if (onLane) { e.s.startX = lp.x; e.s.startY = lp.y; e.s.startHeading = lh; } else { e.s.startX = mw.x; e.s.startY = mw.y; }
                if (!e.s.route.empty()) { e.s.route.clear(); e.say("Start set; the route was cleared (a route drive starts at the route start).", kWarn); }
                else e.say(onLane ? "Start set on the lane, facing along it." : "Start set. Q / E do not turn it: use the heading of a nearby lane by clicking on one.", kGood);
                e.tool = 0; e.changed();
            } else if (e.tool == 3) {
                if (e.map["lanes"].size() == 0) e.say("This map has no lanes, so it cannot have a route.", kBad);
                else {
                    e.snapshot();
                    e.s.route.push_back(onLane ? lp : mw);
                    if (e.s.route.size() >= 2) {
                        RoutePlan p = planRoute(e.map, e.s.route);
                        if (!p.ok) { e.s.route.pop_back(); e.undo.pop_back(); e.say("No legal route to there: click on a lane, in the direction of travel.", kBad); }
                        else e.say("Route " + std::to_string(static_cast<int>(p.length)) + " m. Add more points, or press Done.", kGood);
                    } else e.say("Route start set. Click the next point.", kText);
                    e.changed();
                }
            } else if (e.tool == 4) {
                e.snapshot();
                e.s.hasFinish = true; e.s.finish.center = onLane ? lp : mw; e.s.finish.heading = onLane ? lh : e.s.startHeading; e.s.finish.length = 14; e.s.finish.width = 4.5;
                e.tool = 0; e.changed();
                e.say("Finish box placed: the lesson ends when the trainee stops in it with the handbrake on.", kGood);
            } else {
                if (pickHandle(e, v, m)) {
                    e.snapshot(); e.dragMoved = false;
                    Vec3 hp = handlePos(e); e.dragOff = {mw.x - hp.x, mw.y - hp.y, 0};
                    if (e.dragKind >= 1 && e.dragKind <= 3) { e.sel = e.dragIdx; e.tab = 3; }
                } else e.sel = -1;
            }
        }
        if (e.dragKind) {
            if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
                Vec3 hp = handlePos(e);
                if (std::hypot(mw.x - e.dragOff.x - hp.x, mw.y - e.dragOff.y - hp.y) > 1e-6) { dragTo(e, mw); e.dragMoved = true; }
            } else {
                if (e.dragMoved) e.changed(); else e.undo.pop_back();
                e.dragKind = 0; e.dragIdx = -1;
            }
        }
        // keys
        if (!typing) {
            bool ctrl = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
            if (ctrl && IsKeyPressed(KEY_S)) saveScenario(e);
            if (ctrl && IsKeyPressed(KEY_Z) && !e.undo.empty()) { e.s = e.undo.back(); e.undo.pop_back(); if (e.sel >= static_cast<int>(e.s.items.size())) e.sel = -1; e.changed(); loadMap(e); e.say("Undone.", kDim); }
            if (IsKeyPressed(KEY_ESCAPE)) { e.tool = 0; e.sel = -1; }
            if (IsKeyPressed(KEY_Q)) rotateSelected(e, 15);
            if (IsKeyPressed(KEY_E)) rotateSelected(e, -15);
            if (IsKeyPressed(KEY_DELETE) && e.sel >= 0 && e.sel < static_cast<int>(e.s.items.size())) { e.snapshot(); e.s.items.erase(e.s.items.begin() + e.sel); e.sel = -1; e.changed(); }
            if (IsKeyPressed(KEY_BACKSPACE) && e.tool == 3 && !e.s.route.empty()) { e.snapshot(); e.s.route.pop_back(); e.changed(); }
        }

        BeginDrawing();
        ClearBackground(kBg);
        drawMap(e, v);
        drawLessonMarks(e, v);
        drawItems(e, v);
        if (overMap && e.tool == 1) {
            const ScenarioItemType* t = e.cat.find(e.placeType);
            if (t) { DrawCircleLines(static_cast<int>(m.x), static_cast<int>(m.y), 10, categoryColor(t->category)); text(t->label, m.x + 14, m.y + 4, 15, categoryColor(t->category)); }
        }
        // legend / tool hint on the map
        {
            const char* hint = e.tool == 1 ? "Click to place (Shift+click to keep placing). Esc cancels."
                             : e.tool == 2 ? "Click where the trainee starts (on a lane to face along it)."
                             : e.tool == 3 ? "Click route points on lanes in the direction of travel. Backspace removes one."
                             : e.tool == 4 ? "Click where the finish box goes."
                             : "Drag items, end handles, trigger boxes, the start and route points. Wheel zooms, right-drag pans.";
            DrawRectangle(static_cast<int>(v.ox), 0, static_cast<int>(v.w), 30, {18, 20, 25, 200});
            text(hint, v.ox + 12, 6, 16, e.tool ? kWarn : kDim);
            double bar = v.s < 0.08 ? 1000 : (v.s < 0.8 ? 100 : (v.s < 6 ? 20 : 5));
            float px = static_cast<float>(bar * v.s);
            DrawRectangle(static_cast<int>(v.ox + 16), static_cast<int>(v.oy + v.h - 26), static_cast<int>(px), 5, WHITE);
            text(std::to_string(static_cast<int>(bar)) + " m", v.ox + 22 + px, v.oy + v.h - 34, 15, WHITE);
        }

        // ---------------------------------------------------------------- left panel
        DrawRectangle(0, 0, static_cast<int>(panelW), static_cast<int>(H), kPanel);
        float x = 14, w = panelW - 28;
        text("IDS Scenario Editor", x, 10, 25, kText);
        std::string fname = e.openedPath.empty() ? "not saved yet" : fs::path(e.openedPath).filename().string();
        text(fname + (e.dirty ? "  (unsaved changes)" : ""), x, 40, 15, e.dirty ? kWarn : kDim);
        GuiToggleGroup({x, 64, (w - 9) / 4, 30}, "Lesson;Conditions;Place;Items", &e.tab);
        const float top = 104, bottom = H - 8;
        BeginScissorMode(0, static_cast<int>(top), static_cast<int>(panelW), static_cast<int>(bottom - top));
        float y0 = top + 6 - e.panelScroll, yEnd = y0;
        if (e.tab == 0) yEnd = panelLesson(e, x, y0, w, v);
        else if (e.tab == 1) yEnd = panelConditions(e, x, y0, w);
        else if (e.tab == 2) yEnd = panelPlace(e, x, y0, w);
        else yEnd = panelItems(e, x, y0, w);
        EndScissorMode();
        float content = yEnd - y0;
        if (content < bottom - top) e.panelScroll = 0; else e.panelScroll = std::min(e.panelScroll, content - (bottom - top) + 20);
        if (content > bottom - top) {
            float frac = (bottom - top) / content;
            DrawRectangle(static_cast<int>(panelW - 6), static_cast<int>(top + (e.panelScroll / content) * (bottom - top)), 4, static_cast<int>(frac * (bottom - top)), {90, 98, 112, 255});
        }

        // ---------------------------------------------------------------- bottom bar: check + save
        DrawRectangle(static_cast<int>(panelW), static_cast<int>(H - barH), static_cast<int>(W - panelW), static_cast<int>(barH), {18, 20, 25, 255});
        float bx = panelW + 12, by = H - barH + 8;
        std::string check;
        Color cc = kGood;
        if (!e.comp.errors.empty()) { check = "Cannot save: " + e.comp.errors[0]; cc = kBad; }
        else if (!e.comp.warnings.empty()) { check = std::to_string(e.comp.warnings.size()) + (e.comp.warnings.size() == 1 ? " warning: " : " warnings, first: ") + e.comp.warnings[0]; cc = kWarn; }
        else {
            char b[200];
            std::snprintf(b, sizeof b, "Ready: %zu items, %zu triggers, %s%s", e.s.items.size(), e.comp.lesson["events"].size(),
                          e.s.route.size() >= 2 ? "route drive" : "free drive", e.s.traffic ? ", traffic" : "");
            check = b;
        }
        float btnW = 120, btnX = W - 3 * btnW - 28;
        BeginScissorMode(static_cast<int>(bx), static_cast<int>(by), static_cast<int>(btnX - bx - 8), 24);
        text(check, bx, by + 2, 16, cc);
        EndScissorMode();
        BeginScissorMode(static_cast<int>(bx), static_cast<int>(by + 28), static_cast<int>(btnX - bx - 8), 24);
        text(e.status, bx, by + 30, 15, e.statusColor);
        EndScissorMode();
        if (GuiButton({btnX, by + 4, btnW, 44}, e.dirty || e.openedPath.empty() ? "Save (Ctrl+S) *" : "Save (Ctrl+S)")) saveScenario(e);
        if (GuiButton({btnX + btnW + 8, by + 4, btnW, 44}, "Drive it")) launchViewer(e, false);
        if (GuiButton({btnX + 2 * btnW + 16, by + 4, btnW, 44}, "Watch demo")) launchViewer(e, true);
        // full warning list as a tooltip-like box while hovering the check line
        if (m.x > bx && m.x < btnX && m.y > by && m.y < by + 24 && (e.comp.warnings.size() + e.comp.errors.size()) > 1) {
            std::vector<std::pair<std::string, Color>> lines;
            for (auto& s : e.comp.errors) lines.push_back({s, kBad});
            for (auto& s : e.comp.warnings) lines.push_back({s, kWarn});
            float hgt = 12 + 20.f * lines.size();
            DrawRectangle(static_cast<int>(bx - 4), static_cast<int>(by - hgt - 4), static_cast<int>(btnX - bx), static_cast<int>(hgt), {28, 31, 38, 240});
            for (std::size_t i = 0; i < lines.size(); ++i) text(lines[i].first, bx + 2, by - hgt + 2 + 20.f * i, 15, lines[i].second);
        }
        EndDrawing();
        if (screenshotAt >= 0 && GetTime() - t0 >= screenshotAt) { TakeScreenshot(screenshotPath.c_str()); break; }
    }
    if (e.dirty) std::printf("Closed with unsaved changes.\n");
    CloseWindow();
    return 0;
}
