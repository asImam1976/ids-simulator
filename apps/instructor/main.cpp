// ids_instructor - graphical instructor station for the Indigenous Driving Simulator.
//
// Controls one or more driver stations (ids_viewer or ids_headless --serve) over the UDP
// instructor protocol: lesson selection, trainee assignment, pause / e-stop / restart, fault
// injection, conditions, penalties, critical errors and notes. Shows live telemetry, a top-down
// map and the station event log; replays sessions by re-simulating their recordings (with a
// state-hash integrity check) and keeps the trainee records (profiles, history, progress,
// CSV / HTML / PDF export).
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "raylib.h"
#define RAYGUI_IMPLEMENTATION
#include "raygui.h"

#include "ids/records.h"
#include "ids/replay_player.h"
#include "ids/session.h"
#include "station_link.h"

using namespace ids;
namespace fs = std::filesystem;

// ----------------------------------------------------------------------------- look and feel

static Font gFont;
static bool gHaveFont = false;

static const Color kBg = {24, 27, 33, 255}, kPanel = {33, 37, 45, 255}, kPanel2 = {40, 45, 54, 255};
static const Color kText = {225, 228, 234, 255}, kDim = {150, 156, 168, 255}, kAccent = {90, 160, 255, 255};
static const Color kGood = {70, 200, 110, 255}, kBad = {235, 80, 70, 255}, kWarn = {245, 180, 60, 255};

static void T(float x, float y, float size, Color c, const char* fmt, ...) {
    char b[1024];
    va_list ap; va_start(ap, fmt); std::vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
    if (gHaveFont) DrawTextEx(gFont, b, {x, y}, size, 0.5f, c);
    else DrawText(b, static_cast<int>(x), static_cast<int>(y), static_cast<int>(size), c);
}
static float TW(const std::string& s, float size) {
    return gHaveFont ? MeasureTextEx(gFont, s.c_str(), size, 0.5f).x : static_cast<float>(MeasureText(s.c_str(), static_cast<int>(size)));
}
static std::string clip(const std::string& s, float size, float maxW) {
    if (TW(s, size) <= maxW) return s;
    std::string o = s;
    while (!o.empty() && TW(o + "..", size) > maxW) o.pop_back();
    return o + "..";
}

static void applyStyle() {
    const char* fonts[] = {"C:/Windows/Fonts/segoeui.ttf", "C:/Windows/Fonts/arial.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
                           "/usr/share/fonts/TTF/DejaVuSans.ttf", "/System/Library/Fonts/Supplemental/Arial.ttf"};
    for (auto* f : fonts) {
        if (FileExists(f)) {
            gFont = LoadFontEx(f, 40, nullptr, 0);
            if (gFont.texture.id) { SetTextureFilter(gFont.texture, TEXTURE_FILTER_BILINEAR); gHaveFont = true; GuiSetFont(gFont); break; }
        }
    }
    auto hex = [](Color c) { return static_cast<int>((unsigned(c.r) << 24) | (unsigned(c.g) << 16) | (unsigned(c.b) << 8) | unsigned(c.a)); };
    GuiSetStyle(DEFAULT, TEXT_SIZE, 17);
    GuiSetStyle(DEFAULT, TEXT_SPACING, 0);
    GuiSetStyle(DEFAULT, BACKGROUND_COLOR, hex(kPanel));
    GuiSetStyle(DEFAULT, LINE_COLOR, hex({80, 88, 104, 255}));
    GuiSetStyle(DEFAULT, BORDER_COLOR_NORMAL, hex({78, 86, 100, 255}));
    GuiSetStyle(DEFAULT, BASE_COLOR_NORMAL, hex({48, 54, 66, 255}));
    GuiSetStyle(DEFAULT, TEXT_COLOR_NORMAL, hex(kText));
    GuiSetStyle(DEFAULT, BORDER_COLOR_FOCUSED, hex(kAccent));
    GuiSetStyle(DEFAULT, BASE_COLOR_FOCUSED, hex({58, 68, 86, 255}));
    GuiSetStyle(DEFAULT, TEXT_COLOR_FOCUSED, hex({255, 255, 255, 255}));
    GuiSetStyle(DEFAULT, BORDER_COLOR_PRESSED, hex({130, 190, 255, 255}));
    GuiSetStyle(DEFAULT, BASE_COLOR_PRESSED, hex({40, 90, 160, 255}));
    GuiSetStyle(DEFAULT, TEXT_COLOR_PRESSED, hex({255, 255, 255, 255}));
    GuiSetStyle(DEFAULT, BORDER_COLOR_DISABLED, hex({60, 64, 72, 255}));
    GuiSetStyle(DEFAULT, BASE_COLOR_DISABLED, hex({38, 41, 48, 255}));
    GuiSetStyle(DEFAULT, TEXT_COLOR_DISABLED, hex({100, 104, 112, 255}));
    GuiSetStyle(LISTVIEW, LIST_ITEMS_HEIGHT, 24);
    GuiSetStyle(LISTVIEW, TEXT_ALIGNMENT, TEXT_ALIGN_LEFT);
    GuiSetStyle(LISTVIEW, TEXT_PADDING, 8);
    GuiSetStyle(LISTVIEW, SCROLLBAR_WIDTH, 10);
    GuiSetStyle(DROPDOWNBOX, DROPDOWN_ITEMS_SPACING, 0);
    GuiSetStyle(TEXTBOX, TEXT_PADDING, 6);
    GuiSetStyle(VALUEBOX, TEXT_PADDING, 4);
}

// One text field with its own buffer; only one field edits at a time.
struct Field {
    char buf[256] = {0};
    bool edit = false;
    void set(const std::string& s) { std::snprintf(buf, sizeof buf, "%s", s.c_str()); }
    std::string str() const { return buf; }
};
static Field* gEditing = nullptr;
static bool field(Rectangle r, Field& f) {   // returns true when editing is committed
    bool committed = false;
    if (GuiTextBox(r, f.buf, sizeof f.buf - 1, f.edit)) {
        f.edit = !f.edit;
        if (f.edit) { if (gEditing && gEditing != &f) gEditing->edit = false; gEditing = &f; }
        else { committed = true; if (gEditing == &f) gEditing = nullptr; }
    }
    return committed;
}
static bool typing() { return gEditing && gEditing->edit; }

struct Num { int v = 0; bool edit = false; };
static void numbox(Rectangle r, Num& n, int lo, int hi) {
    if (GuiValueBox(r, nullptr, &n.v, lo, hi, n.edit)) n.edit = !n.edit;
}

struct Col {   // vertical layout cursor
    float x, y, w, gap = 5;
    Rectangle row(float h) { Rectangle r{x, y, w, h}; y += h + gap; return r; }
    // split the next row into n equal cells
    std::vector<Rectangle> cells(float h, int n) {
        std::vector<Rectangle> v; float cw = (w - gap * (n - 1)) / n;
        for (int i = 0; i < n; ++i) v.push_back({x + i * (cw + gap), y, cw, h});
        y += h + gap; return v;
    }
};

static void sectionTitle(Col& c, const char* s) {
    c.y += 3;
    T(c.x, c.y, 14, kAccent, "%s", s);
    DrawLine(static_cast<int>(c.x), static_cast<int>(c.y + 18), static_cast<int>(c.x + c.w), static_cast<int>(c.y + 18), {70, 78, 94, 255});
    c.y += 23;
}

// "[   12.34] text" -> "[12.34] text"
static std::string tidyLog(const std::string& l) {
    if (l.empty() || l[0] != '[') return l;
    std::size_t k = 1;
    while (k < l.size() && l[k] == ' ') ++k;
    return "[" + l.substr(k);
}

static void check(Rectangle r, const char* label, bool& v) {
    Rectangle b{r.x, r.y + (r.height - 18) / 2, 18, 18};
    bool hover = CheckCollisionPointRec(GetMousePosition(), {r.x, r.y, 26 + TW(label, 15), r.height});
    DrawRectangleRec(b, {48, 54, 66, 255});
    DrawRectangleLinesEx(b, 1, hover ? kAccent : Color{110, 118, 134, 255});
    if (v) DrawRectangle(static_cast<int>(b.x + 4), static_cast<int>(b.y + 4), 10, 10, kAccent);
    T(r.x + 26, r.y + (r.height - 15) / 2 - 1, 15, kText, "%s", label);
    if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && !GuiIsLocked()) v = !v;
}

static bool button(Rectangle r, const char* label, Color tint = BLANK) {
    if (tint.a) {
        int base = GuiGetStyle(BUTTON, BASE_COLOR_NORMAL), border = GuiGetStyle(BUTTON, BORDER_COLOR_NORMAL);
        GuiSetStyle(BUTTON, BASE_COLOR_NORMAL, static_cast<int>((unsigned(tint.r) << 24) | (unsigned(tint.g) << 16) | (unsigned(tint.b) << 8) | 255u));
        GuiSetStyle(BUTTON, BORDER_COLOR_NORMAL, static_cast<int>((unsigned(std::min(255, tint.r + 50)) << 24) | (unsigned(std::min(255, tint.g + 50)) << 16) | (unsigned(std::min(255, tint.b + 50)) << 8) | 255u));
        bool r2 = GuiButton(r, label);
        GuiSetStyle(BUTTON, BASE_COLOR_NORMAL, base); GuiSetStyle(BUTTON, BORDER_COLOR_NORMAL, border);
        return r2;
    }
    return GuiButton(r, label);
}

static std::string nowLocal() { return RecordsDb::nowLocal(); }
static std::string fileStamp() {
    char b[32]; std::time_t now = std::time(nullptr); std::strftime(b, sizeof b, "%Y%m%d_%H%M%S", std::localtime(&now)); return b;
}
static std::string semi(const std::string& s) { std::string o = s; std::replace(o.begin(), o.end(), ';', ','); return o; }

// ----------------------------------------------------------------------------- local lesson data (for maps)

struct LocalLesson {
    bool ok = false;
    std::string error;
    Lesson lesson;
    Terrain terrain;
    double vehLength = 5, vehWidth = 1.9;
    std::string vehicleName;
};

static std::map<std::string, std::unique_ptr<LocalLesson>> gLessons;
static std::string gDataDir = "data";

static const LocalLesson* localLesson(const std::string& id) {
    if (id.empty()) return nullptr;
    auto it = gLessons.find(id);
    if (it != gLessons.end()) return it->second.get();
    auto L = std::make_unique<LocalLesson>();
    try {
        L->lesson = Lesson::loadFile(gDataDir + "/lessons/" + id + ".json", gDataDir);
        L->terrain.load(L->lesson.map);
        VehicleProfile p = VehicleProfile::loadFile(L->lesson.vehiclePath);
        L->vehLength = p.length; L->vehWidth = p.width; L->vehicleName = p.name;
        L->ok = true;
    } catch (const std::exception& e) { L->error = e.what(); }
    return (gLessons[id] = std::move(L)).get();
}

// ----------------------------------------------------------------------------- map view

struct MapView {
    float cx = 0, cy = 0, scale = 6;   // world centre, pixels per metre
    bool follow = true;
    bool dragging = false;
};

static Color surfaceColor(Surface s, bool wet) {
    Color c;
    switch (s) {
        case Surface::Asphalt: c = {70, 72, 78, 255}; break;
        case Surface::Concrete: c = {120, 122, 126, 255}; break;
        case Surface::Gravel: c = {138, 124, 98, 255}; break;
        case Surface::Dirt: c = {120, 92, 62, 255}; break;
        case Surface::Grass: c = {52, 84, 50, 255}; break;
        case Surface::Mud: c = {86, 66, 46, 255}; break;
        default: c = {60, 60, 60, 255};
    }
    if (wet) { c.r = static_cast<unsigned char>(c.r * 0.75); c.g = static_cast<unsigned char>(c.g * 0.8); c.b = static_cast<unsigned char>(std::min(255, c.b + 25)); }
    return c;
}

struct MapMarker { float x, y; Color c; std::string label; };

static void drawMap(Rectangle r, MapView& mv, const LocalLesson* L, bool havePose, float px, float py, float yaw, Color vehColor,
                    const std::vector<std::pair<float, float>>& trail, std::size_t trailUpTo, const std::vector<MapMarker>& markers,
                    const std::vector<std::pair<float, float>>* ghost = nullptr, const Json* traffic = nullptr) {
    // input: wheel zoom about the cursor, drag to pan (stops following)
    Vector2 m = GetMousePosition();
    bool inside = CheckCollisionPointRec(m, r);
    if (inside && !typing()) {
        float wheel = GetMouseWheelMove();
        if (wheel != 0) {
            float wx = mv.cx + (m.x - (r.x + r.width / 2)) / mv.scale, wy = mv.cy - (m.y - (r.y + r.height / 2)) / mv.scale;
            mv.scale = std::clamp(mv.scale * std::pow(1.15f, wheel), 0.3f, 60.f);
            if (!mv.follow) { mv.cx = wx - (m.x - (r.x + r.width / 2)) / mv.scale; mv.cy = wy + (m.y - (r.y + r.height / 2)) / mv.scale; }
        }
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) mv.dragging = true;
    }
    if (mv.dragging) {
        if (IsMouseButtonDown(MOUSE_BUTTON_LEFT) || IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) {
            Vector2 d = GetMouseDelta();
            if (std::fabs(d.x) + std::fabs(d.y) > 0) { mv.follow = false; mv.cx -= d.x / mv.scale; mv.cy += d.y / mv.scale; }
        } else mv.dragging = false;
    }
    if (mv.follow && havePose) { mv.cx = px; mv.cy = py; }

    auto S = [&](double x, double y) { return Vector2{r.x + r.width / 2 + static_cast<float>(x - mv.cx) * mv.scale, r.y + r.height / 2 - static_cast<float>(y - mv.cy) * mv.scale}; };
    auto rectPoly = [&](double cx, double cy, double heading, double len, double wid, Vector2 out[4]) {
        double c = std::cos(heading), s = std::sin(heading);
        double hl = len / 2, hw = wid / 2;
        double lx[4] = {hl, hl, -hl, -hl}, ly[4] = {hw, -hw, -hw, hw};
        for (int i = 0; i < 4; ++i) out[i] = S(cx + lx[i] * c - ly[i] * s, cy + lx[i] * s + ly[i] * c);
    };
    auto fillRect = [&](double cx, double cy, double heading, double len, double wid, Color col) {
        Vector2 p[4]; rectPoly(cx, cy, heading, len, wid, p);
        DrawTriangle(p[0], p[2], p[1], col); DrawTriangle(p[0], p[3], p[2], col);
        DrawTriangle(p[0], p[1], p[2], col); DrawTriangle(p[0], p[2], p[3], col);   // either winding
    };
    auto outlineRect = [&](double cx, double cy, double heading, double len, double wid, Color col, float th = 1.5f) {
        Vector2 p[4]; rectPoly(cx, cy, heading, len, wid, p);
        for (int i = 0; i < 4; ++i) DrawLineEx(p[i], p[(i + 1) % 4], th, col);
    };

    BeginScissorMode(static_cast<int>(r.x), static_cast<int>(r.y), static_cast<int>(r.width), static_cast<int>(r.height));
    if (L && L->ok) {
        const Terrain& t = L->terrain;
        DrawRectangleRec(r, surfaceColor(t.baseSurface(), false));
        for (auto& z : t.zones()) fillRect(z.area.center.x, z.area.center.y, z.area.heading, z.area.length, z.area.width, surfaceColor(z.surface, z.wet));
        for (auto& rp : t.ramps()) {
            double len = rp.upLength + rp.topLength + rp.downLength;
            fillRect(rp.area.center.x, rp.area.center.y, rp.area.heading, len, rp.area.width, Fade({200, 160, 90, 255}, 0.35f));
            outlineRect(rp.area.center.x, rp.area.center.y, rp.area.heading, len, rp.area.width, {220, 180, 100, 255}, 1.0f);
            Vector2 s = S(rp.area.center.x, rp.area.center.y + rp.area.width / 2 + 1.5);
            T(s.x - 30, s.y - 18, 14, {230, 200, 130, 255}, "hill %.0f%%", rp.grade * 100);
        }
        for (auto& ln : t.lanes()) {
            for (std::size_t i = 0; i + 1 < ln.points.size(); ++i) {
                Vector2 a = S(ln.points[i].x, ln.points[i].y), b = S(ln.points[i + 1].x, ln.points[i + 1].y);
                DrawLineEx(a, b, std::max(1.f, static_cast<float>(ln.width) * mv.scale), {64, 66, 72, 255});
            }
        }
        for (auto& ln : t.lanes()) {   // lane centrelines, dashed
            for (std::size_t i = 0; i + 1 < ln.points.size(); ++i) {
                Vector2 a = S(ln.points[i].x, ln.points[i].y), b = S(ln.points[i + 1].x, ln.points[i + 1].y);
                float len = std::hypot(b.x - a.x, b.y - a.y), dash = std::max(6.f, 3.f * mv.scale);
                for (float d = 0; d < len; d += 2 * dash) {
                    float e = std::min(len, d + dash);
                    DrawLineEx({a.x + (b.x - a.x) * d / len, a.y + (b.y - a.y) * d / len}, {a.x + (b.x - a.x) * e / len, a.y + (b.y - a.y) * e / len}, 1.f, Fade(WHITE, 0.35f));
                }
            }
        }
        for (auto& mk : t.raw()["markings"].items()) {
            std::string kind = mk.get("kind", "");
            double cx = mk["center"][0].num(), cy = mk["center"][1].num(), hd = mk.get("heading_deg", 0.0) * kPi / 180;
            double len = mk.get("length", 1.0), wid = mk.get("width", 1.0);
            if (kind == "stop_line" || kind == "brake_marker") fillRect(cx, cy, hd, std::max(len, 0.3), wid, RAYWHITE);
            else if (kind == "box") outlineRect(cx, cy, hd, len, wid, {240, 210, 60, 255}, 1.5f);
            else outlineRect(cx, cy, hd, len, wid, RAYWHITE, 1.2f);
        }
        for (auto& o : t.obstacles()) {
            if (o.kind == Obstacle::Kind::Cone) { Vector2 s = S(o.area.center.x, o.area.center.y); DrawCircleV(s, std::max(2.f, 0.25f * mv.scale), ORANGE); }
            else fillRect(o.area.center.x, o.area.center.y, o.area.heading, o.area.length, o.area.width, {150, 150, 160, 255});
        }
        const Lesson& ls = L->lesson;
        if (ls.hasFinish) {
            outlineRect(ls.finish.center.x, ls.finish.center.y, ls.finish.heading, ls.finish.length, ls.finish.width, kGood, 2.f);
            Vector2 s = S(ls.finish.center.x, ls.finish.center.y + ls.finish.width / 2);
            T(s.x - 22, s.y - 20, 14, kGood, "FINISH");
        }
        for (auto& ev : ls.scripted) {
            if (!ev.hasArea) continue;
            outlineRect(ev.area.center.x, ev.area.center.y, ev.area.heading, ev.area.length, ev.area.width, {200, 120, 255, 255}, 1.5f);
            Vector2 s = S(ev.area.center.x, ev.area.center.y - ev.area.width / 2);
            T(s.x - 20, s.y + 4, 13, {210, 150, 255, 255}, "%s", ev.id.c_str());
        }
        Vector2 st = S(ls.startX, ls.startY);
        DrawCircleLinesV(st, 6, SKYBLUE);
        T(st.x + 8, st.y + 4, 13, SKYBLUE, "start");
    } else {
        DrawRectangleRec(r, {30, 34, 40, 255});
        T(r.x + 20, r.y + 20, 16, kDim, "%s", L ? ("Map unavailable: " + L->error).c_str() : "No lesson loaded");
    }
    // ghost (full replay path), trail, markers, vehicle
    if (ghost) for (std::size_t i = 1; i < ghost->size(); ++i)
        DrawLineEx(S((*ghost)[i - 1].first, (*ghost)[i - 1].second), S((*ghost)[i].first, (*ghost)[i].second), 1.5f, Fade(SKYBLUE, 0.25f));
    std::size_t n = std::min(trailUpTo, trail.size());
    for (std::size_t i = 1; i < n; ++i) DrawLineEx(S(trail[i - 1].first, trail[i - 1].second), S(trail[i].first, trail[i].second), 2.f, Fade(SKYBLUE, 0.85f));
    for (auto& mk : markers) {
        Vector2 s = S(mk.x, mk.y);
        DrawCircleV(s, 5, mk.c); DrawCircleLinesV(s, 6, BLACK);
        if (!mk.label.empty() && mv.scale > 2) T(s.x + 8, s.y - 8, 13, mk.c, "%s", mk.label.c_str());
    }
    // shared session: AI traffic, pedestrians and the other trainees (this station's own vehicle is drawn below)
    if (traffic && traffic->isObject()) {
        static const float kLen[4] = {4.5f, 4.9f, 2.7f, 8.5f}, kWid[4] = {1.8f, 1.9f, 1.35f, 2.4f};
        if (traffic->has("vehicles"))
            for (auto& e : (*traffic)["vehicles"].items()) {
                if (e.size() < 7) continue;
                int kind = std::clamp(static_cast<int>(e[1].num()), 0, 3);
                bool crashed = e[6].num() > 0.5;
                Color col = crashed ? Color{230, 60, 60, 255} : Color{150, 175, 205, 255};
                fillRect(e[2].num(), e[3].num(), e[4].num(), kLen[kind], kWid[kind], col);
                outlineRect(e[2].num(), e[3].num(), e[4].num(), kLen[kind], kWid[kind], Fade(BLACK, 0.7f), 1.f);
            }
        if (traffic->has("pedestrians"))
            for (auto& e : (*traffic)["pedestrians"].items()) {
                if (e.size() < 4) continue;
                int st = static_cast<int>(e[1].num());
                Color col = st == 3 ? Color{230, 60, 60, 255} : st == 2 ? Color{255, 170, 40, 255} : Color{240, 240, 240, 255};
                DrawCircleV(S(e[2].num(), e[3].num()), std::max(2.f, 0.4f * mv.scale), col);
            }
        // traffic signal heads: [x, y, heading, aspect 0 green 1 amber 2 red 3 dark 4 flashing]
        if (traffic->has("signals"))
            for (auto& e : (*traffic)["signals"].items()) {
                if (e.size() < 4) continue;
                int a = static_cast<int>(e[3].num());
                Color col = a == 0 ? Color{40, 230, 120, 255} : a == 1 || (a == 4 && std::fmod(GetTime(), 1.0) < 0.5) ? Color{255, 170, 20, 255}
                          : a == 2 ? Color{240, 40, 30, 255} : Color{70, 70, 70, 255};
                Vector2 sp = S(e[0].num(), e[1].num());
                float rr = std::max(3.f, 0.9f * mv.scale);
                DrawCircleV(sp, rr + 1.5f, BLACK); DrawCircleV(sp, rr, col);
            }
        int me = static_cast<int>(traffic->get("slot", -1.0));
        if (traffic->has("trainees"))
            for (auto& e : (*traffic)["trainees"].items()) {
                if (e.size() < 7 || static_cast<int>(e[0].num()) == me) continue;
                fillRect(e[1].num(), e[2].num(), e[3].num(), e[4].num(), e[5].num(), {120, 220, 140, 255});
                outlineRect(e[1].num(), e[2].num(), e[3].num(), e[4].num(), e[5].num(), BLACK, 1.5f);
                if (mv.scale > 0.6f) { Vector2 s = S(e[1].num(), e[2].num()); T(s.x + 8, s.y - 8, 13, {120, 220, 140, 255}, "%s", e[6].str().c_str()); }
            }
    }
    if (havePose) {
        double len = L && L->ok ? L->vehLength : 5, wid = L && L->ok ? L->vehWidth : 1.9;
        fillRect(px, py, yaw, len, wid, vehColor);
        outlineRect(px, py, yaw, len, wid, BLACK, 1.5f);
        Vector2 nose = S(px + std::cos(yaw) * len * 0.5, py + std::sin(yaw) * len * 0.5);
        Vector2 c = S(px, py);
        DrawLineEx(c, nose, 2.f, BLACK);
        if (mv.scale < 3) DrawCircleLinesV(c, 9, vehColor);
    }
    // scale bar
    float metres = mv.scale > 20 ? 5 : mv.scale > 8 ? 10 : mv.scale > 3 ? 25 : mv.scale > 1 ? 50 : 200;
    DrawRectangle(static_cast<int>(r.x + 12), static_cast<int>(r.y + r.height - 22), static_cast<int>(metres * mv.scale), 4, RAYWHITE);
    T(r.x + 14 + metres * mv.scale, r.y + r.height - 30, 14, RAYWHITE, "%.0f m", metres);
    EndScissorMode();
    DrawRectangleLinesEx(r, 1, {70, 78, 94, 255});
}

// ----------------------------------------------------------------------------- charts

static void drawSeries(Rectangle r, const std::vector<std::pair<float, float>>& pts, float t0, float t1, float vmax, Color c) {
    if (pts.size() < 2 || t1 <= t0) return;
    Vector2 prev{};
    bool have = false;
    for (auto& [t, v] : pts) {
        if (t < t0) continue;
        Vector2 p{r.x + (t - t0) / (t1 - t0) * r.width, r.y + r.height - std::clamp(v / vmax, 0.f, 1.f) * r.height};
        if (have) DrawLineEx(prev, p, 1.6f, c);
        prev = p; have = true;
    }
}

static void chartFrame(Rectangle r, const char* title) {
    DrawRectangleRec(r, {28, 31, 38, 255});
    for (int i = 1; i < 4; ++i) DrawLine(static_cast<int>(r.x), static_cast<int>(r.y + r.height * i / 4), static_cast<int>(r.x + r.width), static_cast<int>(r.y + r.height * i / 4), {44, 48, 58, 255});
    DrawRectangleLinesEx(r, 1, {70, 78, 94, 255});
    T(r.x + 6, r.y + 4, 14, kDim, "%s", title);
}

// ----------------------------------------------------------------------------- application state

struct StationUi {
    int lessonScroll = 0, lessonActive = -1;
    std::uint64_t seenChange = 0;
    std::string startedAt;
    double savedGeneration = -1;
    bool wasFinished = false;
    bool primed = false;   // first status seen (no auto-save for a lesson that had already finished)
    MapView map;
    int logScroll = 0;
};

struct App {
    RecordsDb db;
    std::vector<std::unique_ptr<StationLink>> stations;
    std::vector<StationUi> ui;
    int active = 0;
    int view = 0;   // 0 live, 1 replay, 2 trainees
    Field instructor;
    std::string toast; double toastUntil = 0; Color toastColor = kText;

    // live panel
    int traineeSel = 0; bool traineeDrop = false;
    Num punctureWheel, brakeFadePct{40}, payloadKg{0}, penaltyPts{5};
    Field penaltyReason, noteText, remarks;
    bool autosave = true;
    bool confirmSave = false;

    // replay
    std::unique_ptr<ReplayPlayer> player;
    std::string replayTitle, replaySessionId, replayTrainee;
    double replayT = 0; bool playing = false; int speedIdx = 2;
    double pendingSeek = -1;
    bool scrubbing = false;
    MapView replayMap;
    int replayListScroll = 0, replayListActive = -1, replayEventScroll = 0, replayEventActive = -1;
    std::vector<std::pair<float, float>> replayPath;
    bool replayVerifiedStored = false;

    // trainees
    Field search, fId, fRank, fName, fUnit, fCourse, fNotes;
    int fLevel = 0; bool fActive = true; bool fNew = true;
    bool showInactive = false;
    int tScroll = 0, tActive = -1, hScroll = 0, hActive = -1;
    std::string selectedTrainee;
    std::string exportDir;

    void say(const std::string& s, Color c = kText) { toast = s; toastUntil = GetTime() + 6; toastColor = c; std::printf("%s\n", s.c_str()); }
    StationLink& st() { return *stations[static_cast<std::size_t>(active)]; }
    StationUi& sui() { return ui[static_cast<std::size_t>(active)]; }
    std::vector<const Trainee*> activeTrainees() const {
        std::vector<const Trainee*> v;
        for (auto& t : db.trainees()) if (t.active) v.push_back(&t);
        return v;
    }
};

static const char* kLevels[] = {"basic", "intermediate", "advanced", "protected"};

// ----------------------------------------------------------------------------- saving sessions

static void saveStationSession(App& app, StationLink& link, StationUi& sui, bool automatic) {
    if (link.fetching()) { app.say("Already downloading a recording from this station", kWarn); return; }
    Json info = link.info();
    double gen = link.generation();
    std::string instructor = app.instructor.str(), remarks = app.remarks.str(), station = link.label(), started = sui.startedAt;
    app.say(std::string(automatic ? "Lesson finished: " : "") + "saving session from " + station + " ...", kAccent);
    link.request("report", [&app, &link, &sui, info, gen, instructor, remarks, station, started](bool ok, const Json& report) {
        if (!ok || !report.has("score")) { app.say("Save failed: no report from " + station, kBad); return; }
        link.fetchRecording([&app, &sui, report, info, gen, instructor, remarks, station, started](bool ok2, const Json& rec, const std::string& err) {
            if (!ok2) app.say("Recording download failed (" + err + "): saving the report without replay", kWarn);
            SessionRecord r = SessionRecord::fromReport(report, ok2 ? rec : Json(), info);
            if (ok2) for (auto& e : app.db.sessions())
                if (e.stateHash == r.stateHash && e.lesson == r.lesson && e.traineeId == r.traineeId && e.score == r.score) {
                    sui.savedGeneration = gen; app.say("This run is already in the records as " + e.id, kWarn); return;
                }
            r.instructor = instructor; r.remarks = remarks; r.station = station; r.startedAt = started;
            if (r.traineeId.empty()) r.traineeId = info.get("trainee_id", "");
            std::string e;
            std::string id = app.db.addSession(r, ok2 ? rec : Json(), &e);
            if (id.empty()) { app.say("Save failed: " + e, kBad); return; }
            sui.savedGeneration = gen;
            app.say("Saved " + id + (r.traineeId.empty() ? "  (no trainee assigned)" : ""), kGood);
        });
    });
}

// ----------------------------------------------------------------------------- replay helpers

static void openReplay(App& app, const Json& rec, const std::string& title, const std::string& sessionId) {
    auto p = std::make_unique<ReplayPlayer>();
    std::string err;
    if (!p->load(rec, gDataDir, &err)) { app.say("Cannot replay: " + err, kBad); return; }
    app.player = std::move(p);
    app.replayTitle = title; app.replaySessionId = sessionId; app.replayTrainee = rec.get("trainee_id", "");
    app.replayT = 0; app.playing = false; app.replayPath.clear(); app.replayVerifiedStored = false;
    app.replayEventActive = -1; app.replayMap.follow = true;
    app.view = 1;
    app.say("Replaying " + title + ": re-simulating from the recorded inputs", kAccent);
}

// ----------------------------------------------------------------------------- views

static void drawTopBar(App& app, int W) {
    DrawRectangle(0, 0, W, 48, {18, 20, 25, 255});
    T(14, 11, 22, kText, "IDS Instructor Station");
    float x = 270;
    for (std::size_t i = 0; i < app.stations.size(); ++i) {
        auto& s = *app.stations[i];
        std::string lbl = (s.info().isObject() && s.info().getBool("shared", false) ? s.info().get("slot_label", "Station") : "Station " + std::to_string(i + 1)) + "  " + s.label();
        float w = TW(lbl, 15) + 40;
        Rectangle r{x, 8, w, 32};
        bool sel = static_cast<int>(i) == app.active;
        DrawRectangleRec(r, sel ? Color{44, 70, 110, 255} : Color{36, 40, 48, 255});
        DrawRectangleLinesEx(r, 1, sel ? kAccent : Color{70, 78, 94, 255});
        DrawCircle(static_cast<int>(x + 14), 24, 6, s.online() ? (s.telemetryLive(GetTime()) ? kGood : kWarn) : kBad);
        T(x + 26, 15, 15, kText, "%s", lbl.c_str());
        if (CheckCollisionPointRec(GetMousePosition(), r) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) app.active = static_cast<int>(i);
        x += w + 8;
    }
    T(static_cast<float>(W) - 640, 15, 15, kDim, "Instructor");
    field({static_cast<float>(W) - 560, 9, 190, 30}, app.instructor);
    int v = app.view;
    GuiToggleGroup({static_cast<float>(W) - 360, 9, 112, 30}, "LIVE;REPLAY;TRAINEES", &v);
    app.view = v;
}

static void drawStatusBar(App& app, int W, int H) {
    DrawRectangle(0, H - 26, W, 26, {18, 20, 25, 255});
    auto& s = app.st();
    T(10, static_cast<float>(H) - 21, 14, kDim, "records: %s   data: %s   telemetry port %d   packets lost %u", app.db.dir().c_str(), gDataDir.c_str(),
      s.telemetryPort(), s.lostPackets());
    if (GetTime() < app.toastUntil) T(static_cast<float>(W) * 0.45f, static_cast<float>(H) - 21, 15, app.toastColor, "%s", app.toast.c_str());
}

static void drawLive(App& app, int W, int H) {
    StationLink& s = app.st();
    StationUi& u = app.sui();
    const Json& info = s.info();
    double now = GetTime();
    bool live = s.telemetryLive(now);
    const TelemetryPacketV1& tp = s.telemetry();
    bool paused = info.getBool("paused", false), estop = info.getBool("estop", false), finished = info.getBool("finished", false);

    // new lesson / restart detected
    if (u.seenChange != s.changeCounter()) { u.seenChange = s.changeCounter(); u.startedAt = nowLocal(); u.wasFinished = false; u.map.follow = true; }
    if (!u.primed && !info.isNull()) { u.primed = true; u.wasFinished = finished; }
    // auto-save when a lesson finishes
    if (finished && !u.wasFinished && app.autosave && u.savedGeneration != s.generation()) saveStationSession(app, s, u, true);
    u.wasFinished = finished;

    bool dropdownOpen = app.traineeDrop;
    if (dropdownOpen) GuiLock();

    // ------------------------------------------------ left: controls
    const float LW = 360;
    DrawRectangle(0, 48, static_cast<int>(LW), H - 74, kPanel);
    Col c{12, 52, LW - 24, 4};
    sectionTitle(c, "SESSION");
    T(c.x, c.y + 4, 15, kDim, "Trainee");
    Rectangle dropRect{c.x + 70, c.y, c.w - 70, 28};
    c.y += 33;
    std::string stTrainee = info.get("trainee_id", "");
    T(c.x, c.y, 14, stTrainee.empty() ? kWarn : kDim, "%s", stTrainee.empty() ? "No trainee assigned to this station" :
      clip("At station: " + stTrainee + "  " + info.get("trainee_name", ""), 14, c.w).c_str());
    c.y += 22;
    // lesson list from the station
    std::vector<std::string> lessonLabels; std::vector<std::string> lessonIds;
    for (auto& l : s.lessons().items()) { lessonIds.push_back(l.get("id", "")); lessonLabels.push_back(l.get("title", l.get("id", "").c_str())); }
    std::vector<const char*> lp; for (auto& l : lessonLabels) lp.push_back(l.c_str());
    int focus = -1;
    GuiListViewEx(c.row(124), lp.data(), static_cast<int>(lp.size()), &u.lessonScroll, &u.lessonActive, &focus);
    {
        auto cells = c.cells(30, 3);
        if (button(cells[0], "Load lesson") && u.lessonActive >= 0 && u.lessonActive < static_cast<int>(lessonIds.size())) {
            std::string id = lessonIds[static_cast<std::size_t>(u.lessonActive)];
            s.request("load " + id, [&app, id](bool ok, const Json& r) { app.say(ok ? "Loaded " + id : "Load failed: " + r.get("error", "no reply"), ok ? kGood : kBad); });
        }
        if (button(cells[1], "Restart")) s.request("reset");
        if (button(cells[2], "Refresh")) s.refreshLessons();
    }
    T(c.x, c.y, 14, kDim, "%s", clip(info.isNull() ? std::string("(no reply from station)") : info.get("lesson", "") + "  |  " + info.get("vehicle_name", ""), 14, c.w).c_str()); c.y += 18;

    sectionTitle(c, "CONTROL");
    {
        auto cells = c.cells(34, 2);
        if (button(cells[0], paused && !estop ? "RESUME  (F3)" : (estop ? "CLEAR E-STOP" : "PAUSE  (F3)"), paused ? Color{40, 110, 60, 255} : BLANK))
            s.request(paused ? "resume" : "pause");
        if (button(cells[1], "E-STOP  (F12)", {150, 30, 30, 255})) s.request("estop");
    }
    sectionTitle(c, "FAULT INJECTION");
    const Json& f = info["faults"];
    auto faultBtn = [&](Rectangle r, const char* label, const char* cmd, bool on) {
        if (button(r, label, on ? Color{150, 90, 20, 255} : BLANK)) s.request(cmd);
    };
    {
        auto r1 = c.cells(27, 2);
        faultBtn(r1[0], "Engine stall", "fault engine_stall", false);
        faultBtn(r1[1], "Steering assist loss", "fault assist_loss", f.getBool("assist_loss", false));
        auto r2 = c.cells(27, 2);
        faultBtn(r2[0], "ABS failure", "fault abs_failure", f.getBool("abs_failure", false));
        faultBtn(r2[1], "Oil pressure warning", "fault oil_warning", f.getBool("oil_warning", false));
        auto r3 = c.cells(27, 2);
        faultBtn(r3[0], "Overheat warning", "fault overheat", f.getBool("overheat", false));
        if (button(r3[1], "Clear all faults", {40, 90, 60, 255})) s.request("clear_faults");
        auto r4 = c.cells(27, 3);
        T(r4[0].x, r4[0].y + 5, 15, kDim, "Puncture wheel");
        if (CheckCollisionPointRec(GetMousePosition(), r4[1])) T(r4[1].x, r4[1].y - 16, 13, kText, "0 FL, 1 FR, 2 RL, 3 RR ...");
        numbox(r4[1], app.punctureWheel, 0, 9);
        bool punct = f["punctured"].size() > 0;
        faultBtn(r4[2], "Puncture", ("fault puncture " + std::to_string(app.punctureWheel.v)).c_str(), punct);
        auto r5 = c.cells(27, 3);
        double fade = f.get("brake_fade", 1.0);
        T(r5[0].x, r5[0].y + 5, 15, fade < 0.999 ? kWarn : kDim, "Brake fade %%");
        numbox(r5[1], app.brakeFadePct, 0, 100);
        if (button(r5[2], "Apply fade", fade < 0.999 ? Color{150, 90, 20, 255} : BLANK)) {
            char b[64]; std::snprintf(b, sizeof b, "fault brake_fade %.2f", 1.0 - app.brakeFadePct.v / 100.0); s.request(b);
        }
    }
    sectionTitle(c, "CONDITIONS");
    {
        auto cells = c.cells(27, 4);
        bool wet = info.getBool("wet", false);
        if (button(cells[0], wet ? "Wet: ON" : "Wet: off", wet ? Color{30, 80, 140, 255} : BLANK)) s.request(wet ? "wet off" : "wet on");
        T(cells[1].x + 4, cells[1].y + 5, 15, kDim, "Load kg");
        numbox(cells[2], app.payloadKg, 0, 30000);
        if (button(cells[3], "Apply")) s.request("payload " + std::to_string(app.payloadKg.v));
        if (info.get("signals", 0.0) > 0) {
            // traffic-signal drills: normal, failed (dark) or flashing amber
            auto sc = c.cells(27, 4);
            std::string mode = info.get("signal_mode", "auto");
            T(sc[0].x, sc[0].y + 5, 15, mode == "auto" ? kDim : kWarn, "Signals: %s", mode.c_str());
            if (button(sc[1], "Normal", mode == "auto" ? Color{40, 90, 60, 255} : BLANK)) s.request("signals auto");
            if (button(sc[2], "Failed", mode == "off" ? Color{150, 90, 20, 255} : BLANK)) s.request("signals off");
            if (button(sc[3], "Flashing", mode == "flashing" ? Color{150, 90, 20, 255} : BLANK)) s.request("signals flashing");
        }
    }
    sectionTitle(c, "ASSESSMENT");
    {
        auto r1 = c.row(28);
        T(r1.x, r1.y + 5, 15, kDim, "Reason");
        field({r1.x + 60, r1.y, r1.width - 60, 28}, app.penaltyReason);
        auto r2 = c.cells(30, 3);
        numbox(r2[0], app.penaltyPts, 0, 100);
        std::string reason = app.penaltyReason.str().empty() ? "instructor penalty" : app.penaltyReason.str();
        if (button(r2[1], "Penalty", {130, 90, 20, 255})) {
            s.request("penalty " + std::to_string(app.penaltyPts.v) + " " + reason);
            app.say("Penalty " + std::to_string(app.penaltyPts.v) + ": " + reason, kWarn);
        }
        if (button(r2[2], "Critical (fail)", {140, 30, 30, 255})) {
            s.request("critical " + (app.penaltyReason.str().empty() ? std::string("instructor critical error") : app.penaltyReason.str()));
            app.say("Critical error recorded: lesson fails", kBad);
        }
        auto r3 = c.row(28);
        T(r3.x, r3.y + 5, 15, kDim, "Note");
        bool enter = field({r3.x + 60, r3.y, r3.width - 140, 28}, app.noteText);
        if ((button({r3.x + r3.width - 74, r3.y, 74, 28}, "Add") || enter) && !app.noteText.str().empty()) {
            s.request("note " + app.noteText.str()); app.noteText.set("");
        }
    }
    sectionTitle(c, "RECORDS");
    {
        auto r1 = c.row(28);
        T(r1.x, r1.y + 5, 15, kDim, "Remarks");
        field({r1.x + 70, r1.y, r1.width - 70, 28}, app.remarks);
        auto r2 = c.cells(30, 2);
        bool saved = u.savedGeneration == s.generation();
        if (button(r2[0], saved ? "Saved (save again)" : "Save to records", saved ? BLANK : Color{40, 80, 130, 255})) {
            if (!finished) app.confirmSave = true; else saveStationSession(app, s, u, false);
        }
        check({r2[1].x + 6, r2[1].y, r2[1].width - 6, r2[1].height}, "Auto-save finished", app.autosave);
        if (button(c.row(28), "Replay this run now")) {
            std::string title = info.get("lesson", "") + " (station " + s.label() + ", unsaved)";
            s.fetchRecording([&app, title](bool ok, const Json& rec, const std::string& err) {
                if (ok) openReplay(app, rec, title, ""); else app.say("Recording download failed: " + err, kBad);
            });
        }
        if (s.fetching()) { float p = static_cast<float>(s.fetchProgress()); GuiProgressBar(c.row(12), nullptr, nullptr, &p, 0, 1); }
    }

    // ------------------------------------------------ right: telemetry and log
    const float RW = 390;
    float rx = static_cast<float>(W) - RW;
    DrawRectangle(static_cast<int>(rx), 48, static_cast<int>(RW), H - 74, kPanel);
    Col r{rx + 14, 54, RW - 28};
    sectionTitle(r, "LIVE TELEMETRY");
    if (!s.online()) T(r.x, r.y, 18, kBad, "NO REPLY FROM STATION");
    else if (!live) T(r.x, r.y, 18, kWarn, "NO TELEMETRY (signal lost)");
    else {
        std::string flags;
        if (tp.status & 2u) flags += "E-STOP  "; else if (tp.status & 1u) flags += "PAUSED  ";
        if (tp.status & 4u) flags += "FINISHED  ";
        if (tp.status & 8u) flags += "INPUT FAULT  ";
        T(r.x, r.y, 18, flags.empty() ? kGood : (tp.status & 10u ? kBad : kWarn), "%s", flags.empty() ? "RUNNING" : flags.c_str());
    }
    r.y += 28;
    float spd = live ? tp.speed * 3.6f : 0.f;
    T(r.x, r.y, 52, kText, "%3.0f", spd); T(r.x + 100, r.y + 26, 16, kDim, "km/h");
    const char* gears[] = {"R", "N", "1", "2", "3", "4", "5", "6", "7", "8", "9"};
    int g = live ? std::clamp(tp.gear + 1, 0, 10) : 1;
    T(r.x + 180, r.y, 52, kAccent, "%s", gears[g]); T(r.x + 220, r.y + 26, 16, kDim, "gear");
    r.y += 62;
    T(r.x, r.y, 16, kText, "Engine %4.0f rpm     Steering %+5.0f deg", live ? tp.engineRpm : 0.f, live ? tp.steeringWheelDeg : 0.f); r.y += 24;
    T(r.x, r.y, 16, kText, "Time %6.1f s     FFB %+5.1f Nm", info.get("time", 0.0), live ? tp.ffbTorqueNm : 0.f); r.y += 30;
    double score = info.get("score", 0.0), pass = info.get("pass_mark", 70.0);
    T(r.x, r.y, 30, finished ? (info.getBool("passed", false) ? kGood : kBad) : (score >= pass ? kText : kWarn), "Score %.1f", score);
    T(r.x + 200, r.y + 10, 16, kDim, "pass mark %.0f", pass); r.y += 38;
    if (finished) { T(r.x, r.y, 16, info.getBool("passed", false) ? kGood : kBad, "%s: %s", info.getBool("passed", false) ? "PASSED" : "NOT PASSED", info.get("finish_reason", "").c_str()); r.y += 24; }
    auto bar = [&](const char* name, float v, Color col) {
        T(r.x, r.y, 15, kDim, "%s", name);
        DrawRectangle(static_cast<int>(r.x + 80), static_cast<int>(r.y + 3), static_cast<int>(r.w - 80), 12, {50, 55, 66, 255});
        DrawRectangle(static_cast<int>(r.x + 80), static_cast<int>(r.y + 3), static_cast<int>((r.w - 80) * std::clamp(v, 0.f, 1.f)), 12, col);
        r.y += 20;
    };
    bar("Throttle", live ? tp.throttle : 0, kGood); bar("Brake", live ? tp.brake : 0, kBad); bar("Clutch", live ? tp.clutch : 0, kAccent);
    std::string fl;
    if (f.get("brake_fade", 1.0) < 0.999) fl += "brake fade, ";
    if (f.getBool("assist_loss", false)) fl += "assist loss, ";
    if (f.getBool("abs_failure", false)) fl += "ABS failure, ";
    if (f.getBool("oil_warning", false)) fl += "oil warning, ";
    if (f.getBool("overheat", false)) fl += "overheat, ";
    if (f["punctured"].size()) fl += "puncture, ";
    if (info.getBool("wet", false)) fl += "wet surface, ";
    if (info.get("payload_kg", 0.0) > 0) fl += TextFormat("payload %.0f kg, ", info.get("payload_kg", 0.0));
    if (!fl.empty()) fl.resize(fl.size() - 2);
    r.y += 4;
    T(r.x, r.y, 15, fl.empty() ? kDim : kWarn, "%s", clip("Active: " + (fl.empty() ? std::string("no faults") : fl), 15, r.w).c_str()); r.y += 24;

    sectionTitle(r, "EVENT LOG");
    {
        Rectangle lr{r.x, r.y, r.w, static_cast<float>(H) - 34 - r.y};
        DrawRectangleRec(lr, {26, 29, 35, 255});
        const auto& lg = s.log();
        int lineH = 19, rows = static_cast<int>(lr.height / lineH) - 1;
        if (CheckCollisionPointRec(GetMousePosition(), lr)) u.logScroll = std::max(0, u.logScroll + static_cast<int>(GetMouseWheelMove() * 3));
        int total = static_cast<int>(lg.size());
        u.logScroll = std::min(u.logScroll, std::max(0, total - rows));
        int start = std::max(0, total - rows - u.logScroll);
        BeginScissorMode(static_cast<int>(lr.x), static_cast<int>(lr.y), static_cast<int>(lr.width), static_cast<int>(lr.height));
        for (int i = start, k = 0; i < total && k <= rows; ++i, ++k) {
            const std::string& l = lg[static_cast<std::size_t>(i)];
            Color col = kDim;
            if (l.find("SCORE") != std::string::npos) col = l.find("CRITICAL") != std::string::npos ? kBad : kWarn;
            else if (l.find("instructor") != std::string::npos) col = kAccent;
            else if (l.find("event") != std::string::npos || l.find("fault") != std::string::npos) col = {210, 150, 255, 255};
            else if (l.find("finished") != std::string::npos) col = kGood;
            T(lr.x + 4, lr.y + 3 + k * lineH, 13.5f, col, "%s", clip(tidyLog(l), 13.5f, lr.width - 8).c_str());
        }
        EndScissorMode();
        if (u.logScroll > 0) T(lr.x + lr.width - 120, lr.y + 2, 13, kWarn, "scrolled (wheel)");
    }

    // ------------------------------------------------ centre: map and charts
    Rectangle mapR{LW + 8, 56, rx - LW - 16, static_cast<float>(H) - 56 - 200};
    const LocalLesson* L = localLesson(info.get("lesson", ""));
    Color vc = (tp.status & 2u) ? kBad : (tp.status & 1u) ? kWarn : Color{250, 220, 80, 255};
    drawMap(mapR, u.map, L, live || s.haveTelemetry(), tp.position[0], tp.position[1], tp.yaw, vc, s.trail(), s.trail().size(), {}, nullptr, &s.traffic());
    {
        Rectangle fb{mapR.x + mapR.width - 170, mapR.y + 8, 76, 26};
        if (button(fb, u.map.follow ? "Following" : "Follow")) u.map.follow = true;
        if (button({fb.x + 82, fb.y, 76, 26}, "Zoom fit")) {
            u.map.follow = false;
            if (L && L->ok) { u.map.scale = std::min(mapR.width, mapR.height) / 220.f; u.map.cx = static_cast<float>(L->lesson.startX) + 60; u.map.cy = static_cast<float>(L->lesson.startY); }
        }
        T(mapR.x + 10, mapR.y + 8, 15, RAYWHITE, "%s", L && L->ok ? L->terrain.name().c_str() : "");
        T(mapR.x + 10, mapR.y + 28, 13, Fade(RAYWHITE, 0.6f), "wheel: zoom   drag: pan");
    }
    Rectangle ch1{mapR.x, mapR.y + mapR.height + 8, mapR.width / 2 - 4, 162}, ch2{mapR.x + mapR.width / 2 + 4, ch1.y, mapR.width / 2 - 4, 162};
    chartFrame(ch1, "Speed km/h (last 2 min)");
    chartFrame(ch2, "Score");
    const auto& h = s.history();
    if (h.size() > 1) {
        float t1 = h.back().t, t0 = std::max(h.front().t, t1 - 120.f);
        if (t1 - t0 < 10) t1 = t0 + 10;
        std::vector<std::pair<float, float>> sp, sc, thr, brk;
        float vmax = 40;
        for (auto& e : h) { sp.push_back({e.t, e.speedKph}); sc.push_back({e.t, e.score}); thr.push_back({e.t, e.throttle}); brk.push_back({e.t, e.brake}); vmax = std::max(vmax, e.speedKph * 1.1f); }
        Rectangle in1{ch1.x + 4, ch1.y + 22, ch1.width - 8, ch1.height - 26};
        drawSeries(in1, thr, t0, t1, 1.f, Fade(kGood, 0.35f)); drawSeries(in1, brk, t0, t1, 1.f, Fade(kBad, 0.35f));
        drawSeries(in1, sp, t0, t1, vmax, RAYWHITE);
        T(ch1.x + ch1.width - 70, ch1.y + 4, 13, kDim, "max %.0f", vmax);
        Rectangle in2{ch2.x + 4, ch2.y + 22, ch2.width - 8, ch2.height - 26};
        float py = in2.y + in2.height - static_cast<float>(pass) / 100.f * in2.height;
        DrawLine(static_cast<int>(in2.x), static_cast<int>(py), static_cast<int>(in2.x + in2.width), static_cast<int>(py), Fade(kWarn, 0.6f));
        drawSeries(in2, sc, t0, t1, 100.f, kAccent);
    }

    // ------------------------------------------------ dropdown (drawn last so it overlays)
    if (dropdownOpen) GuiUnlock();
    auto tr = app.activeTrainees();
    std::string items = "(none)";
    for (auto* t : tr) items += ";" + semi(t->displayName());
    if (!app.traineeDrop) {   // follow the station's assigned trainee
        app.traineeSel = 0;
        for (std::size_t i = 0; i < tr.size(); ++i) if (tr[i]->id == stTrainee) app.traineeSel = static_cast<int>(i) + 1;
    }
    int sel = app.traineeSel;
    if (GuiDropdownBox(dropRect, items.c_str(), &sel, app.traineeDrop)) {
        app.traineeDrop = !app.traineeDrop;
        if (!app.traineeDrop) {
            app.traineeSel = sel;
            if (sel == 0) s.request("trainee -");
            else if (sel - 1 < static_cast<int>(tr.size())) {
                const Trainee* t = tr[static_cast<std::size_t>(sel - 1)];
                s.request("trainee " + t->id + " " + (t->rank.empty() ? t->name : t->rank + " " + t->name));
                app.say("Assigned " + t->displayName() + " to station " + s.label(), kGood);
            }
        }
    }
    if (!app.traineeDrop) app.traineeSel = sel;

    if (app.confirmSave) {
        int res = GuiMessageBox({static_cast<float>(W) / 2 - 220, static_cast<float>(H) / 2 - 80, 440, 160}, "Save session",
                                "The lesson has not finished. Save it as incomplete?", "Save;Cancel");
        if (res >= 0) { app.confirmSave = false; if (res == 1) saveStationSession(app, s, u, false); }
    }

    // hotkeys
    if (!typing()) {
        if (IsKeyPressed(KEY_F3)) s.request(paused ? "resume" : "pause");
        if (IsKeyPressed(KEY_F12)) s.request("estop");
    }
}

static void drawReplay(App& app, int W, int H) {
    const float LW = 360, RW = 390;
    float rx = static_cast<float>(W) - RW;
    ReplayPlayer* p = app.player.get();
    // progressive re-simulation: ~12 ms of work per frame
    if (p && !p->done()) {
        double t0 = GetTime();
        while (!p->done() && GetTime() - t0 < 0.012) p->step(25);
    }
    if (p && p->done() && !app.replayVerifiedStored && !app.replaySessionId.empty()) {
        app.replayVerifiedStored = true;
        if (const SessionRecord* r = app.db.findSession(app.replaySessionId)) {
            SessionRecord u = *r; u.verified = p->hashMatches() ? 1 : 0; app.db.updateSession(u);
        }
    }
    if (p && app.replayPath.size() < p->samples().size()) {
        const auto& sm = p->samples();
        for (std::size_t i = app.replayPath.empty() ? 0 : app.replayPath.size(); i < sm.size(); ++i) app.replayPath.push_back({sm[i].x, sm[i].y});
    }
    double simulated = p && !p->samples().empty() ? p->samples().back().t : 0;
    double t0 = p && !p->samples().empty() ? p->samples().front().t : 0;
    const double speeds[] = {0.25, 0.5, 1, 2, 4, 8};
    if (p && app.playing && !app.scrubbing) {
        app.replayT += GetFrameTime() * speeds[app.speedIdx];
        if (app.replayT >= simulated) { app.replayT = simulated; if (p->done()) app.playing = false; }
    }
    if (!typing() && IsKeyPressed(KEY_SPACE) && p) app.playing = !app.playing;

    // ------------------------------------------------ left: sources
    DrawRectangle(0, 48, static_cast<int>(LW), H - 74, kPanel);
    Col c{12, 54, LW - 24};
    sectionTitle(c, "SAVED SESSIONS");
    auto all = app.db.sessionsFor("");
    std::vector<std::string> labels;
    for (auto* s : all) labels.push_back(s->startedAt.substr(5, 11) + "  " + s->traineeId + "  " + s->lesson + "  " + (s->passed ? "PASS" : "FAIL"));
    std::vector<const char*> lp; for (auto& l : labels) lp.push_back(l.c_str());
    int focus = -1;
    GuiListViewEx(c.row(300), lp.data(), static_cast<int>(lp.size()), &app.replayListScroll, &app.replayListActive, &focus);
    if (button(c.row(30), "Open selected session") && app.replayListActive >= 0 && app.replayListActive < static_cast<int>(all.size())) {
        const SessionRecord* s = all[static_cast<std::size_t>(app.replayListActive)];
        Json rec = app.db.loadRecording(*s);
        if (!rec.isObject()) app.say("This session has no stored replay", kWarn);
        else openReplay(app, rec, s->startedAt + "  " + s->traineeId + "  " + (s->lessonTitle.empty() ? s->lesson : s->lessonTitle), s->id);
    }
    if (button(c.row(30), "Replay the station's current run")) {
        StationLink& st = app.st();
        std::string title = st.info().get("lesson", "") + " (station " + st.label() + ", unsaved)";
        st.fetchRecording([&app, title](bool ok, const Json& rec, const std::string& err) {
            if (ok) openReplay(app, rec, title, ""); else app.say("Recording download failed: " + err, kBad);
        });
    }
    T(c.x, c.y, 14, kDim, "Or drop a *_replay.json file on this window."); c.y += 26;
    sectionTitle(c, "INTEGRITY");
    if (!p) T(c.x, c.y, 15, kDim, "No replay loaded");
    else {
        T(c.x, c.y, 15, kText, "%s", clip(app.replayTitle, 15, c.w).c_str()); c.y += 22;
        T(c.x, c.y, 14, kDim, "Recorded duration %.1f s", p->duration()); c.y += 22;
        if (!p->done()) {
            float pr = static_cast<float>(p->progress());
            T(c.x, c.y, 15, kAccent, "Re-simulating %.0f%% ...", pr * 100); c.y += 22;
            GuiProgressBar(c.row(14), nullptr, nullptr, &pr, 0, 1);
        } else if (p->hashMatches()) {
            T(c.x, c.y, 17, kGood, "VERIFIED"); c.y += 24;
            T(c.x, c.y, 14, kDim, "Re-simulated final state hash matches"); c.y += 18;
            T(c.x, c.y, 14, kDim, "the station recording: %s", p->recordedHash().c_str()); c.y += 20;
            T(c.x, c.y, 14, kDim, "Score %.1f reproduced exactly.", p->report()["score"].num()); c.y += 20;
        } else {
            T(c.x, c.y, 17, kBad, "MISMATCH"); c.y += 24;
            T(c.x, c.y, 14, kDim, "recorded %s", p->recordedHash().c_str()); c.y += 18;
            T(c.x, c.y, 14, kDim, "replayed %s", p->replayHash().c_str()); c.y += 18;
            T(c.x, c.y, 14, kDim, "(different engine build, data or tampering)"); c.y += 20;
        }
    }

    // ------------------------------------------------ centre: map + timeline
    if (p && app.pendingSeek >= 0 && (simulated >= app.pendingSeek || p->done())) { app.replayT = std::min(app.pendingSeek, simulated); app.pendingSeek = -1; }
    const float TLH = 138;
    Rectangle mapR{LW + 8, 56, rx - LW - 16, static_cast<float>(H) - 56 - 26 - TLH - 14};
    const ReplaySample* sm = p ? p->sampleAt(app.replayT) : nullptr;
    const LocalLesson* L = p ? localLesson(p->session().lesson.id) : nullptr;
    std::vector<MapMarker> marks;
    Json events = p ? p->session().assessor.report()["events"] : Json::array();
    if (p) for (auto& e : events.items()) {
        const ReplaySample* es = p->sampleAt(e.get("t", 0.0));
        if (es && e.get("t", 0.0) <= simulated) marks.push_back({es->x, es->y, e.getBool("critical", false) ? kBad : kWarn, e.get("rule", "")});
    }
    std::size_t upTo = sm ? static_cast<std::size_t>(sm - &p->samples()[0]) + 1 : 0;
    drawMap(mapR, app.replayMap, L, sm != nullptr, sm ? sm->x : 0, sm ? sm->y : 0, sm ? sm->yaw : 0, {250, 220, 80, 255}, app.replayPath, upTo, marks, &app.replayPath);
    if (button({mapR.x + mapR.width - 90, mapR.y + 8, 80, 26}, app.replayMap.follow ? "Following" : "Follow")) app.replayMap.follow = true;

    Rectangle tl{mapR.x, mapR.y + mapR.height + 8, mapR.width, TLH};
    DrawRectangleRec(tl, kPanel2);
    if (p) {
        double dur = std::max(0.01, p->duration());
        if (button({tl.x + 10, tl.y + 10, 90, 32}, app.playing ? "Pause" : "Play")) { app.playing = !app.playing; if (app.replayT >= simulated && p->done()) app.replayT = t0; }
        if (button({tl.x + 106, tl.y + 10, 60, 32}, "<< 5s")) app.replayT = std::max(t0, app.replayT - 5);
        if (button({tl.x + 172, tl.y + 10, 60, 32}, "5s >>")) app.replayT = std::min(simulated, app.replayT + 5);
        GuiToggleGroup({tl.x + 250, tl.y + 10, 52, 32}, "x0.25;x0.5;x1;x2;x4;x8", &app.speedIdx);
        T(tl.x + 580, tl.y + 16, 18, kText, "%6.1f / %.1f s", app.replayT, dur);
        // timeline with simulated extent and event ticks
        Rectangle bar{tl.x + 10, tl.y + 58, tl.width - 20, 20};
        DrawRectangleRec(bar, {50, 55, 66, 255});
        DrawRectangle(static_cast<int>(bar.x), static_cast<int>(bar.y), static_cast<int>(bar.width * simulated / dur), static_cast<int>(bar.height), {60, 80, 110, 255});
        for (auto& e : events.items()) {
            float ex = bar.x + static_cast<float>(e.get("t", 0.0) / dur) * bar.width;
            DrawRectangle(static_cast<int>(ex) - 1, static_cast<int>(bar.y - 8), 3, static_cast<int>(bar.height + 16), e.getBool("critical", false) ? kBad : kWarn);
        }
        float hx = bar.x + static_cast<float>(app.replayT / dur) * bar.width;
        DrawRectangle(static_cast<int>(hx) - 2, static_cast<int>(bar.y - 4), 5, static_cast<int>(bar.height + 8), RAYWHITE);
        Vector2 m = GetMousePosition();
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && CheckCollisionPointRec(m, {bar.x, bar.y - 10, bar.width, bar.height + 20})) app.scrubbing = true;
        if (app.scrubbing) {
            if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) app.replayT = std::clamp(static_cast<double>((m.x - bar.x) / bar.width) * dur, t0, simulated);
            else app.scrubbing = false;
        }
        T(tl.x + 10, tl.y + 116, 13, kDim, "Space: play/pause   click or drag the timeline to seek   orange/red marks: scoring events   click an event to jump");
        // mini speed trace under the timeline
        Rectangle tr{bar.x, tl.y + 84, bar.width, 26};
        std::vector<std::pair<float, float>> sp;
        const auto& S = p->samples();
        for (std::size_t i = 0; i < S.size(); i += 10) sp.push_back({S[i].t, S[i].speedKph});
        float vmax = 10; for (auto& q : sp) vmax = std::max(vmax, q.second);
        drawSeries(tr, sp, static_cast<float>(t0), static_cast<float>(t0 + dur), vmax, Fade(RAYWHITE, 0.6f));
    } else T(tl.x + 16, tl.y + 16, 16, kDim, "Open a saved session or the station's current run to replay it.");

    // ------------------------------------------------ right: state at t
    DrawRectangle(static_cast<int>(rx), 48, static_cast<int>(RW), H - 74, kPanel);
    Col r{rx + 14, 54, RW - 28};
    sectionTitle(r, "AT PLAYHEAD");
    if (sm) {
        const char* gears[] = {"R", "N", "1", "2", "3", "4", "5", "6", "7", "8", "9"};
        T(r.x, r.y, 46, kText, "%3.0f", sm->speedKph); T(r.x + 90, r.y + 22, 15, kDim, "km/h");
        T(r.x + 170, r.y, 46, kAccent, "%s", gears[std::clamp(sm->gear + 1, 0, 10)]); r.y += 56;
        T(r.x, r.y, 16, kText, "Engine %4.0f rpm   Steering %+5.0f deg", sm->rpm, sm->steerDeg); r.y += 24;
        T(r.x, r.y, 24, kText, "Score %.1f", sm->score); r.y += 32;
        auto bar = [&](const char* name, float v, Color col) {
            T(r.x, r.y, 15, kDim, "%s", name);
            DrawRectangle(static_cast<int>(r.x + 80), static_cast<int>(r.y + 3), static_cast<int>(r.w - 80), 12, {50, 55, 66, 255});
            DrawRectangle(static_cast<int>(r.x + 80), static_cast<int>(r.y + 3), static_cast<int>((r.w - 80) * std::clamp(v, 0.f, 1.f)), 12, col);
            r.y += 20;
        };
        bar("Throttle", sm->throttle, kGood); bar("Brake", sm->brake, kBad); bar("Clutch", sm->clutch, kAccent);
    }
    sectionTitle(r, "SCORING EVENTS");
    {
        std::vector<std::string> el;
        for (auto& e : events.items()) {
            char b[256]; std::snprintf(b, sizeof b, "%6.1f  %s%s", e.get("t", 0.0), e.get("message", "").c_str(), e.getBool("critical", false) ? "  CRITICAL" : "");
            el.push_back(b);
        }
        std::vector<const char*> ep; for (auto& l : el) ep.push_back(l.c_str());
        int prev = app.replayEventActive, fo = -1;
        GuiListViewEx(r.row(190), ep.data(), static_cast<int>(ep.size()), &app.replayEventScroll, &app.replayEventActive, &fo);
        if (app.replayEventActive != prev && app.replayEventActive >= 0 && app.replayEventActive < static_cast<int>(events.size()))
            app.replayT = std::clamp(events[static_cast<std::size_t>(app.replayEventActive)].get("t", 0.0) - 2.0, t0, simulated);
    }
    sectionTitle(r, "EVENT LOG TO PLAYHEAD");
    if (sm && p) {
        const auto& lg = p->session().log;
        Rectangle lr{r.x, r.y, r.w, static_cast<float>(H) - 34 - r.y};
        DrawRectangleRec(lr, {26, 29, 35, 255});
        int rows = static_cast<int>(lr.height / 19);
        std::size_t end = std::min<std::size_t>(sm->logSize, lg.size());
        std::size_t start = end > static_cast<std::size_t>(rows) ? end - rows : 0;
        for (std::size_t i = start, k = 0; i < end; ++i, ++k) {
            const std::string& l = lg[i];
            Color col = l.find("SCORE") != std::string::npos ? kWarn : l.find("instructor") != std::string::npos ? kAccent : kDim;
            T(lr.x + 4, lr.y + 3 + k * 19, 13.5f, col, "%s", clip(tidyLog(l), 13.5f, lr.width - 8).c_str());
        }
    }
}

static void loadTraineeForm(App& app, const Trainee* t) {
    app.fNew = t == nullptr;
    app.fId.set(t ? t->id : ""); app.fRank.set(t ? t->rank : ""); app.fName.set(t ? t->name : "");
    app.fUnit.set(t ? t->unit : ""); app.fCourse.set(t ? t->course : ""); app.fNotes.set(t ? t->notes : "");
    app.fActive = t ? t->active : true;
    app.fLevel = 0;
    if (t) for (int i = 0; i < 4; ++i) if (t->level == kLevels[i]) app.fLevel = i;
    app.selectedTrainee = t ? t->id : "";
    app.hActive = t && !app.db.sessionsFor(t->id).empty() ? 0 : -1;
    app.hScroll = 0;
}

static void drawTrainees(App& app, int W, int H) {
    const float LW = 360, MW = 430;
    // ------------------------------------------------ left: list
    DrawRectangle(0, 48, static_cast<int>(LW), H - 74, kPanel);
    Col c{12, 54, LW - 24};
    sectionTitle(c, "TRAINEES");
    {
        auto r = c.row(28);
        T(r.x, r.y + 5, 15, kDim, "Search");
        field({r.x + 62, r.y, r.width - 62, 28}, app.search);
    }
    check({c.x, c.y, 200, 24}, "Show inactive", app.showInactive); c.y += 28;
    std::vector<const Trainee*> list;
    std::string q = app.search.str();
    std::transform(q.begin(), q.end(), q.begin(), ::tolower);
    for (auto& t : app.db.trainees()) {
        if (!t.active && !app.showInactive) continue;
        std::string hay = t.id + " " + t.rank + " " + t.name + " " + t.unit + " " + t.course;
        std::transform(hay.begin(), hay.end(), hay.begin(), ::tolower);
        if (!q.empty() && hay.find(q) == std::string::npos) continue;
        list.push_back(&t);
    }
    std::vector<std::string> labels; for (auto* t : list) labels.push_back(t->displayName() + (t->active ? "" : "  [inactive]"));
    std::vector<const char*> lp; for (auto& l : labels) lp.push_back(l.c_str());
    int prev = app.tActive, focus = -1;
    for (std::size_t i = 0; i < list.size(); ++i) if (list[i]->id == app.selectedTrainee) app.tActive = static_cast<int>(i);
    prev = app.tActive;
    GuiListViewEx(c.row(static_cast<float>(H) - 34 - c.y - 80), lp.data(), static_cast<int>(lp.size()), &app.tScroll, &app.tActive, &focus);
    if (app.tActive != prev && app.tActive >= 0 && app.tActive < static_cast<int>(list.size())) loadTraineeForm(app, list[static_cast<std::size_t>(app.tActive)]);
    if (button(c.row(32), "New trainee", {40, 80, 130, 255})) { loadTraineeForm(app, nullptr); app.tActive = -1; }
    T(c.x, c.y, 13, kDim, "%zu trainees, %zu sessions on record", app.db.trainees().size(), app.db.sessions().size());

    // ------------------------------------------------ middle: profile form + export
    float mx = LW + 10;
    DrawRectangle(static_cast<int>(mx), 48, static_cast<int>(MW), H - 74, kPanel2);
    Col m{mx + 14, 54, MW - 28};
    sectionTitle(m, app.fNew ? "NEW TRAINEE" : "TRAINEE PROFILE");
    auto formRow = [&](const char* label, Field& f, bool enabled = true) {
        auto r = m.row(30);
        T(r.x, r.y + 6, 15, kDim, "%s", label);
        if (!enabled) GuiDisable();
        field({r.x + 120, r.y, r.width - 120, 30}, f);
        if (!enabled) GuiEnable();
    };
    formRow("Service no.", app.fId, app.fNew);
    formRow("Rank", app.fRank);
    formRow("Name", app.fName);
    formRow("Unit", app.fUnit);
    formRow("Course", app.fCourse);
    {
        auto r = m.row(30);
        T(r.x, r.y + 6, 15, kDim, "Level");
        int prevSize = GuiGetStyle(DEFAULT, TEXT_SIZE);
        GuiSetStyle(DEFAULT, TEXT_SIZE, 14);
        GuiToggleGroup({r.x + 120, r.y, (r.width - 120) / 4 - 2, 30}, "basic;intermed.;advanced;protected", &app.fLevel);
        GuiSetStyle(DEFAULT, TEXT_SIZE, prevSize);
    }
    formRow("Notes", app.fNotes);
    check({m.x + 120, m.y, 200, 28}, "Active", app.fActive); m.y += 32;
    {
        auto cells = m.cells(34, 2);
        if (button(cells[0], "Save trainee", {40, 110, 60, 255})) {
            Trainee t;
            if (const Trainee* e = app.db.findTrainee(app.fId.str())) {
                if (app.fNew) { app.say("Service number " + app.fId.str() + " already exists", kBad); goto skipSave; }
                t = *e;
            }
            t.id = app.fId.str(); t.rank = app.fRank.str(); t.name = app.fName.str(); t.unit = app.fUnit.str();
            t.course = app.fCourse.str(); t.notes = app.fNotes.str(); t.level = kLevels[app.fLevel]; t.active = app.fActive;
            {
                std::string e;
                if (app.db.saveTrainee(t, &e)) { app.say("Saved " + t.displayName(), kGood); loadTraineeForm(app, app.db.findTrainee(t.id)); }
                else app.say("Not saved: " + e, kBad);
            }
        skipSave:;
        }
        if (!app.selectedTrainee.empty()) {
            if (button(cells[1], ("Assign to station " + std::to_string(app.active + 1)).c_str())) {
                if (const Trainee* t = app.db.findTrainee(app.selectedTrainee)) {
                    app.st().request("trainee " + t->id + " " + (t->rank.empty() ? t->name : t->rank + " " + t->name));
                    auto tr = app.activeTrainees();
                    for (std::size_t i = 0; i < tr.size(); ++i) if (tr[i]->id == t->id) app.traineeSel = static_cast<int>(i) + 1;
                    app.say("Assigned " + t->displayName() + " to station " + app.st().label(), kGood);
                    app.view = 0;
                }
            }
        }
    }
    if (!app.selectedTrainee.empty()) {
        sectionTitle(m, "EXPORT");
        std::error_code ec;
        fs::create_directories(app.exportDir, ec);
        std::string base = (fs::path(app.exportDir) / (std::string() + [&] { std::string s = app.selectedTrainee; std::replace(s.begin(), s.end(), '/', '-'); return s; }() + "_" + fileStamp())).string();
        auto cells = m.cells(32, 2);
        if (button(cells[0], "PDF record")) { bool ok = app.db.exportPdf(app.selectedTrainee, base + ".pdf"); app.say(ok ? "Wrote " + base + ".pdf" : "Export failed", ok ? kGood : kBad); }
        if (button(cells[1], "HTML record (print)")) { bool ok = app.db.exportHtml(app.selectedTrainee, base + ".html"); app.say(ok ? "Wrote " + base + ".html" : "Export failed", ok ? kGood : kBad); }
        auto cells2 = m.cells(32, 2);
        if (button(cells2[0], "Sessions CSV")) { bool ok = app.db.exportCsv(base + "_sessions.csv", app.selectedTrainee); app.say(ok ? "Wrote " + base + "_sessions.csv" : "Export failed", ok ? kGood : kBad); }
        if (button(cells2[1], "Events CSV")) { bool ok = app.db.exportEventsCsv(base + "_events.csv", app.selectedTrainee); app.say(ok ? "Wrote " + base + "_events.csv" : "Export failed", ok ? kGood : kBad); }
    }
    {
        sectionTitle(m, "ALL TRAINEES");
        if (button(m.row(32), "Export all sessions (CSV)")) {
            std::error_code ec; fs::create_directories(app.exportDir, ec);
            std::string p = (fs::path(app.exportDir) / ("all_sessions_" + fileStamp() + ".csv")).string();
            bool ok = app.db.exportCsv(p); app.say(ok ? "Wrote " + p : "Export failed", ok ? kGood : kBad);
        }
        T(m.x, m.y, 13, kDim, "Exports go to %s", clip(app.exportDir, 13, m.w - 110).c_str());
    }

    // ------------------------------------------------ right: progress + history
    float rx = mx + MW + 10, rw = static_cast<float>(W) - rx - 10;
    Col r{rx, 54, rw};
    if (app.selectedTrainee.empty()) { T(rx + 10, 70, 17, kDim, "Select a trainee or create a new one."); return; }
    sectionTitle(r, "LESSON PROGRESS");
    auto prog = app.db.progress(app.selectedTrainee);
    {
        float cx[] = {0, 0.46f, 0.6f, 0.68f, 0.76f, 0.84f};
        const char* hd[] = {"Lesson", "Level", "Tries", "Passes", "Best", "Latest"};
        for (int i = 0; i < 6; ++i) T(r.x + cx[i] * r.w, r.y, 14, kDim, "%s", hd[i]);
        r.y += 22;
        if (prog.empty()) { T(r.x, r.y, 15, kDim, "No sessions yet."); r.y += 22; }
        for (auto& pg : prog) {
            DrawRectangle(static_cast<int>(r.x - 4), static_cast<int>(r.y - 2), static_cast<int>(r.w + 4), 22, pg.passes ? Color{30, 60, 40, 255} : Color{60, 40, 30, 255});
            T(r.x, r.y, 15, kText, "%s", clip(pg.title.empty() ? pg.lesson : pg.title, 15, r.w * 0.45f).c_str());
            T(r.x + cx[1] * r.w, r.y, 15, kText, "%s", pg.level.c_str());
            T(r.x + cx[2] * r.w, r.y, 15, kText, "%d", pg.attempts);
            T(r.x + cx[3] * r.w, r.y, 15, kText, "%d", pg.passes);
            T(r.x + cx[4] * r.w, r.y, 15, kText, "%.1f", pg.bestScore);
            T(r.x + cx[5] * r.w, r.y, 15, pg.lastPassed ? kGood : kBad, "%.1f %s", pg.lastScore, pg.lastPassed ? "PASS" : "FAIL");
            r.y += 24;
        }
    }
    sectionTitle(r, "SESSION HISTORY");
    auto hist = app.db.sessionsFor(app.selectedTrainee);
    std::vector<std::string> hl;
    for (auto* s : hist) {
        char b[300];
        std::snprintf(b, sizeof b, "%s  %-24s  %5.1f  %s  %s%s", s->startedAt.substr(0, 16).c_str(), s->lesson.c_str(), s->score, s->passed ? "PASS" : "FAIL",
                      s->verified < 0 ? "" : s->verified ? "verified" : "MISMATCH", s->instructor.empty() ? "" : ("  " + s->instructor).c_str());
        hl.push_back(b);
    }
    std::vector<const char*> hp; for (auto& l : hl) hp.push_back(l.c_str());
    int fo = -1;
    GuiListViewEx(r.row(190), hp.data(), static_cast<int>(hp.size()), &app.hScroll, &app.hActive, &fo);
    if (app.hActive >= 0 && app.hActive < static_cast<int>(hist.size())) {
        const SessionRecord* s = hist[static_cast<std::size_t>(app.hActive)];
        auto cells = r.cells(30, 3);
        if (button(cells[0], "Open in replay")) {
            Json rec = app.db.loadRecording(*s);
            if (rec.isObject()) openReplay(app, rec, s->startedAt + "  " + s->traineeId + "  " + (s->lessonTitle.empty() ? s->lesson : s->lessonTitle), s->id);
            else app.say("No replay stored for this session", kWarn);
        }
        T(cells[1].x, cells[1].y + 6, 14, kDim, "%s", s->vehicleName.empty() ? s->vehicle.c_str() : clip(s->vehicleName, 14, cells[1].width * 2).c_str());
        T(r.x, r.y, 16, s->passed ? kGood : kBad, "%s  score %.1f / %.0f   %s", s->passed ? "PASS" : "FAIL", s->score, s->passMark, s->finishReason.c_str()); r.y += 24;
        T(r.x, r.y, 14, kDim, "Duration %.0f s, distance %.0f m, max speed %.0f km/h, station %s", s->metrics.get("duration_s", 0.0), s->metrics.get("distance_m", 0.0),
          s->metrics.get("max_speed_kph", 0.0), s->station.c_str()); r.y += 22;
        for (auto& e : s->events.items()) {
            if (r.y > H - 60) break;
            T(r.x, r.y, 14, e.getBool("critical", false) ? kBad : kWarn, "%s", clip(std::string(TextFormat("%6.1f s  %s: %s  ", e.get("t", 0.0), e.get("rule", "").c_str(), e.get("message", "").c_str())) +
              (e.getBool("critical", false) ? "CRITICAL" : e.get("penalty", 0.0) > 0 ? TextFormat("-%.1f", e.get("penalty", 0.0)) : "no penalty"), 14, r.w).c_str());
            r.y += 19;
        }
        for (auto& n : s->notes.items()) { if (r.y > H - 60) break; T(r.x, r.y, 14, kAccent, "%s", clip(TextFormat("%6.1f s  note: %s", n.get("t", 0.0), n.get("text", "").c_str()), 14, r.w).c_str()); r.y += 19; }
        if (!s->remarks.empty() && r.y < H - 60) T(r.x, r.y, 14, kText, "%s", clip("Remarks: " + s->remarks, 14, r.w).c_str());
    }
}

// ----------------------------------------------------------------------------- main

int main(int argc, char** argv) {
    std::vector<std::string> stationArgs;
    std::string recordsDir = "records", openFile, screenshotPath, instructorName;
    int telPort = 9200, width = 1600, height = 900, startView = -1;
    double screenshotAt = -1, seekTo = -1;
    std::string selectTrainee;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "--station") stationArgs.push_back(next());
        else if (a == "--records") recordsDir = next();
        else if (a == "--data") gDataDir = next();
        else if (a == "--telemetry-port") telPort = std::atoi(next().c_str());
        else if (a == "--instructor") instructorName = next();
        else if (a == "--replay") openFile = next();
        else if (a == "--seek") seekTo = std::atof(next().c_str());
        else if (a == "--select") selectTrainee = next();
        else if (a == "--view") { std::string v = next(); startView = v == "replay" ? 1 : v == "trainees" ? 2 : 0; }
        else if (a == "--size") { width = std::atoi(next().c_str()); height = std::atoi(next().c_str()); }
        else if (a == "--screenshot") { screenshotAt = std::atof(next().c_str()); screenshotPath = next(); }
        else {
            std::printf("usage: ids_instructor [--station HOST[:PORT]]... [--records DIR] [--data DIR] [--telemetry-port N]\n"
                        "                      [--instructor NAME] [--replay FILE] [--view live|replay|trainees] [--seek S] [--select ID] [--size W H]\n"
                        "Defaults: --station 127.0.0.1:9100 --records records --data data --telemetry-port 9200\n");
            return a == "--help" || a == "-h" ? 0 : 2;
        }
    }
    if (stationArgs.empty()) stationArgs.push_back("127.0.0.1:9100");

    App app;
    std::string err;
    if (!app.db.open(recordsDir, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    app.exportDir = (fs::path(recordsDir) / "exports").string();
    for (std::size_t i = 0; i < stationArgs.size(); ++i) {
        std::string h = stationArgs[i]; int port = 9100;
        auto k = h.find(':');
        if (k != std::string::npos) { port = std::atoi(h.substr(k + 1).c_str()); h = h.substr(0, k); }
        app.stations.push_back(std::make_unique<StationLink>(h, port, telPort + static_cast<int>(i) * 10));
        app.ui.emplace_back();
    }
    app.instructor.set(instructorName);
    app.view = startView < 0 ? (openFile.empty() ? 0 : 1) : startView;
    loadTraineeForm(app, selectTrainee.empty() ? nullptr : app.db.findTrainee(selectTrainee));

    SetConfigFlags(FLAG_MSAA_4X_HINT | FLAG_WINDOW_RESIZABLE | FLAG_VSYNC_HINT);
    InitWindow(width, height, "IDS Instructor Station");
    SetWindowMinSize(1366, 760);
    SetTargetFPS(60);
    SetExitKey(KEY_NULL);
    applyStyle();

    if (!openFile.empty()) {
        try { openReplay(app, Json::loadFile(openFile), fs::path(openFile).filename().string(), ""); }
        catch (const std::exception& e) { app.say(std::string("Cannot open replay: ") + e.what(), kBad); }
        if (startView >= 0) app.view = startView;
        app.pendingSeek = seekTo;
    }

    double startTime = GetTime();
    while (!WindowShouldClose()) {
        double now = GetTime();
        for (auto& s : app.stations) s->update(now);
        if (IsFileDropped()) {
            FilePathList dropped = LoadDroppedFiles();
            if (dropped.count > 0) {
                std::string f = dropped.paths[0];
                try {
                    Json j = Json::loadFile(f);
                    if (j.has("inputs") && j.has("lesson_file")) openReplay(app, j, fs::path(f).filename().string(), "");
                    else app.say("Not a replay recording: " + f, kWarn);
                } catch (const std::exception& e) { app.say(std::string("Cannot open: ") + e.what(), kBad); }
            }
            UnloadDroppedFiles(dropped);
        }
        int W = GetScreenWidth(), H = GetScreenHeight();
        BeginDrawing();
        ClearBackground(kBg);
        if (app.view == 0) drawLive(app, W, H);
        else if (app.view == 1) drawReplay(app, W, H);
        else drawTrainees(app, W, H);
        drawTopBar(app, W);
        drawStatusBar(app, W, H);
        EndDrawing();
        if (screenshotAt >= 0 && GetTime() - startTime >= screenshotAt) { TakeScreenshot(screenshotPath.c_str()); break; }
    }
    if (gHaveFont) UnloadFont(gFont);
    CloseWindow();
    return 0;
}
