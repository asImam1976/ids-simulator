// ids_instructor - graphical instructor station for the Indigenous Driving Simulator.
//
// Controls one or more driver stations (ids_viewer or ids_headless --serve) over the UDP
// instructor protocol: lesson selection, trainee assignment, pause / e-stop / restart, fault
// injection, conditions, penalties, critical errors and notes. Shows live telemetry, a top-down
// map and the station event log; replays sessions by re-simulating their recordings (with a
// state-hash integrity check) and keeps the trainee records (profiles, history, progress,
// CSV / HTML / PDF export). Instructors log in; chief instructors sign sessions and levels off
// against the syllabus (data/syllabus); records can be a local folder or a shared records server.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <tuple>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <string>
#include <vector>

#include "raylib.h"
#define RAYGUI_IMPLEMENTATION
#include "raygui.h"

#include "ids/analytics.h"
#include "ids/debrief.h"
#include "ids/records.h"
#include "ids/replay_player.h"
#include "ids/session.h"
#include "ids/update.h"
#include "station_link.h"
#include "voice.h"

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
// Password box: keeps the text out of raygui and shows dots. Click to focus; Enter commits.
struct PwField { std::string v; bool focus = false; };
static PwField* gPwFocus = nullptr;
static bool pwfield(Rectangle r, PwField& f) {
    Vector2 m = GetMousePosition();
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        bool in = CheckCollisionPointRec(m, r);
        if (in) { f.focus = true; gPwFocus = &f; if (gEditing) { gEditing->edit = false; gEditing = nullptr; } }
        else if (f.focus) { f.focus = false; if (gPwFocus == &f) gPwFocus = nullptr; }
    }
    bool enter = false;
    if (f.focus) {
        for (int c; (c = GetCharPressed()) != 0;) if (c >= 32 && c < 127 && f.v.size() < 128) f.v += static_cast<char>(c);
        if ((IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE)) && !f.v.empty()) f.v.pop_back();
        if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER)) enter = true;
    }
    DrawRectangleRec(r, f.focus ? Color{58, 68, 86, 255} : Color{48, 54, 66, 255});
    DrawRectangleLinesEx(r, 1, f.focus ? Color{90, 160, 255, 255} : Color{78, 86, 100, 255});
    std::string dots(f.v.size(), '*');
    DrawText(dots.c_str(), static_cast<int>(r.x + 8), static_cast<int>(r.y + r.height / 2 - 8), 20, {225, 228, 234, 255});
    if (f.focus && std::fmod(GetTime(), 1.0) < 0.5)
        DrawRectangle(static_cast<int>(r.x + 9 + MeasureText(dots.c_str(), 20)), static_cast<int>(r.y + 6), 2, static_cast<int>(r.height - 12), {225, 228, 234, 255});
    return enter;
}
static bool typing() { return (gEditing && gEditing->edit) || (gPwFocus && gPwFocus->focus); }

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
        case Surface::Sand: c = {180, 156, 110, 255}; break;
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
    // class dashboard
    MapView classMap;
    std::size_t critSeen = 0, critScanned = 0; double alertUntil = -1;   // critical errors in the station log
};

struct App {
    RecordsDb db;
    std::string recordsWhere;   // folder or ids://host:port
    std::string syncError; double nextSync = 0;
    // log-in / first administrator
    Field loginUser, setupRank, setupName;
    PwField loginPw, setupPw2;
    std::string loginMsg;
    // accounts view
    PwField myOld, myNew, myNew2, uPw;
    Field uName, uRank, uFullName;
    int uRole = 0; bool uActive = true, uNew = true;
    int uScroll = 0, uActiveIdx = -1, aScroll = 0, aActive = -1;
    std::vector<std::string> auditLines; double auditAt = -100;
    // sign-off and syllabus
    Field signComment, overrideReason;
    std::string overrideLesson;   // locked lesson picked in the live view
    std::vector<std::unique_ptr<StationLink>> stations;
    std::vector<StationUi> ui;
    int active = 0;
    int view = 0;   // 0 live, 1 replay, 2 trainees, 3 reports, 4 accounts, 5 class dashboard
    int confirmAll = 0;   // class dashboard: 1 = asking to e-stop every station
    Field instructor;
    std::string toast; double toastUntil = 0; Color toastColor = kText;
    std::string updateNote;     // "Update 0.1.2 available" in the status bar (docs/UPDATES.md)

    // live panel
    int traineeSel = 0; bool traineeDrop = false;
    Num punctureWheel, brakeFadePct{40}, payloadKg{0}, penaltyPts{5};
    int pdItem = 0, pdState = 0; bool pdShow = true; Num fuelPct{100}, fuelRate{1};   // pre-drive check box (docs/PREDRIVE.md)
    Num envHour{21}, envMinute{30}, envFogM{150}, envRainPct{45}, envFloodCm{50};
    Num convoyKph{30}, convoyMinGap{25}, convoyMaxGap{60};
    Field penaltyReason, noteText, remarks;
    int testSel = 0;               // driving test picked in the live view
    Field testReason;              // reason for abandoning a test
    bool autosave = true;
    bool confirmSave = false;

    // replay
    std::unique_ptr<ReplayPlayer> player;
    std::string replayTitle, replaySessionId, replayTrainee;
    double replayT = 0; bool playing = false; int speedIdx = 2;
    double pendingSeek = -1;
    bool scrubbing = false;
    MapView replayMap;
    int replayListScroll = 0, replayListActive = -1;
    std::vector<std::pair<float, float>> replayPath;
    bool replayVerifiedStored = false;
    // debrief: numbered faults, notes and voice notes pinned to the replay (docs/INSTRUCTOR.md §12)
    Field debriefText;
    bool stopAtFaults = false;
    double lastPlayT = 0;
    int debriefScroll = 0, debriefActive = -1;
    VoiceRecorder voice; double voiceAt = 0;
    bool audioReady = false, haveNoteSound = false; Sound noteSound{};

    // trainees
    Field search, fId, fRank, fName, fUnit, fCourse, fNotes;
    int fLevel = 0; bool fActive = true; bool fNew = true;
    bool showInactive = false;
    int tScroll = 0, tActive = -1, hScroll = 0, hActive = -1;
    std::string selectedTrainee;
    std::string exportDir;

    // reports: trainee dashboards and course reports (rebuilt when the records change, at most every 3 s)
    int repMode = 0;               // 0 trainee dashboard, 1 course report
    std::string repTrainee;
    Field repFrom, repTo;
    bool repInactive = false;
    int rtScroll = 0, rcScroll = 0, repCourse = 0, rpScroll = 0;
    std::vector<std::pair<std::string, int>> repCourses; double repCoursesAt = -100;
    TraineeDashboard dash; std::string dashKey; double dashAt = -100;
    CourseReport course; std::string courseKey; double courseAt = -100;

    void say(const std::string& s, Color c = kText) { toast = s; toastUntil = GetTime() + 6; toastColor = c; std::printf("%s\n", s.c_str()); }
    StationLink& st() { return *stations[static_cast<std::size_t>(active)]; }
    // A local folder without accounts asks for the first administrator; a server without accounts
    // (set-up mode, created on the server PC) lets everyone in until then.
    bool needLogin() const { return db.needsSetup() ? !db.isRemote() : db.currentUser() == nullptr; }
    StationUi& sui() { return ui[static_cast<std::size_t>(active)]; }
    std::vector<const Trainee*> activeTrainees() const {
        std::vector<const Trainee*> v;
        for (auto& t : db.trainees()) if (t.active) v.push_back(&t);
        return v;
    }
};

static const char* kLevels[] = {"basic", "intermediate", "advanced", "protected"};

// ----------------------------------------------------------------------------- driving tests

// Station text while a test runs: the trainee display shows it in place of the score.
static std::string examLabel(const TestDefinition& td, int part) {
    return "DRIVING TEST: " + td.title + " - part " + std::to_string(part + 1) + " of " + std::to_string(td.parts.size());
}

// Put the station under test conditions and load the given part.
static void loadTestPart(App& app, StationLink& link, const TestDefinition& td, int part) {
    if (part < 0 || part >= static_cast<int>(td.parts.size())) return;
    std::string lesson = td.parts[static_cast<std::size_t>(part)].lesson, title = td.title;
    link.request("exam " + examLabel(td, part));
    link.request("load " + lesson, [&app, lesson, title, part](bool ok, const Json& r) {
        app.say(ok ? title + ": part " + std::to_string(part + 1) + " loaded (" + lesson + ")" : "Load failed: " + r.get("error", "no reply"), ok ? kAccent : kBad);
    });
}

// After a session is saved: if it is the next part of the trainee's open test, add it, then load the
// next part or announce the automatic result.
static void afterSessionSaved(App& app, StationLink& link, const SessionRecord& r, const std::string& sessionId) {
    const TestAttempt* ta = r.traineeId.empty() ? nullptr : app.db.openTestAttempt(r.traineeId);
    if (!ta) return;
    const TestDefinition* td = app.db.findTest(ta->testId);
    if (!td) { app.say("Saved, but test " + ta->testId + " is not loaded on this screen", kWarn); return; }
    std::size_t part = ta->sessions.size();
    if (part >= td->parts.size() || td->parts[part].lesson != r.lesson) {
        app.say("Saved as practice: the next part of the " + td->title + " is " + (part < td->parts.size() ? td->parts[part].lesson : std::string("none")), kWarn);
        return;
    }
    std::string e, attempt = ta->id;
    if (!app.db.recordTestPart(attempt, sessionId, &e)) { app.say("Saved, but not added to the test: " + e, kBad); return; }
    const TestAttempt* na = app.db.findTestAttempt(attempt);
    if (!na) return;
    if (na->decided()) {
        link.request("exam -");
        bool pass = na->status == "passed";
        app.say(td->title + " for " + r.traineeId + ": " + (pass ? std::string("PASS") : na->result.get("summary", "FAIL")), pass ? kGood : kBad);
    } else {
        int next = static_cast<int>(na->sessions.size());
        app.say(td->title + ": part " + std::to_string(part + 1) + " recorded; loading part " + std::to_string(next + 1), kAccent);
        loadTestPart(app, link, *td, next);
    }
}

// ----------------------------------------------------------------------------- saving sessions

static void saveStationSession(App& app, StationLink& link, StationUi& sui, bool automatic) {
    if (link.fetching()) { app.say("Already downloading a recording from this station", kWarn); return; }
    Json info = link.info();
    double gen = link.generation();
    std::string instructor = app.instructor.str(), remarks = app.remarks.str(), station = link.label(), started = sui.startedAt;
    app.say(std::string(automatic ? "Lesson finished: " : "") + "saving session from " + station + " ...", kAccent);
    link.request("report", [&app, &link, &sui, info, gen, instructor, remarks, station, started](bool ok, const Json& report) {
        if (!ok || !report.has("score")) { app.say("Save failed: no report from " + station, kBad); return; }
        link.fetchRecording([&app, &link, &sui, report, info, gen, instructor, remarks, station, started](bool ok2, const Json& rec, const std::string& err) {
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
            afterSessionSaved(app, link, r, id);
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
    app.replayMap.follow = true;
    app.debriefActive = -1; app.debriefScroll = 0; app.lastPlayT = 0;
    if (app.voice.recording()) { app.voice.stop(); app.voice.take(); }
    app.view = 1;
    app.say("Replaying " + title + ": re-simulating from the recorded inputs", kAccent);
}

// ----------------------------------------------------------------------------- views

static const float kTabsW = 6 * 92 + 5 * 2 + 16;   // the view tabs at the right of the top bar

static void drawTopBar(App& app, int W) {
    DrawRectangle(0, 0, W, 48, {18, 20, 25, 255});
    T(14, 11, 22, kText, "IDS Instructor Station");
    const UserAccount* me = app.db.currentUser();
    std::string who = me ? me->displayName() + "  (" + roleTitle(me->role) + ")" : "not logged in";
    float wx = static_cast<float>(W) - kTabsW - 4 - 96 - 10 - TW(who, 15);
    // station tabs: full labels when they fit before the user name, else names only, else squeezed
    std::vector<std::string> full, shortL;
    float fullW = 0, shortW = 0;
    for (std::size_t i = 0; i < app.stations.size(); ++i) {
        auto& s = *app.stations[i];
        std::string nm = s.info().isObject() && s.info().getBool("shared", false) ? s.info().get("slot_label", "Station") : "Station " + std::to_string(i + 1);
        full.push_back(nm + "  " + s.label()); shortL.push_back(nm);
        fullW += TW(full.back(), 15) + 48; shortW += TW(nm, 15) + 48;
    }
    float avail = wx - 12 - 270;
    bool compact = fullW > avail;
    float squeeze = compact && shortW > avail && shortW > 0 ? avail / shortW : 1.f;
    float x = 270;
    for (std::size_t i = 0; i < app.stations.size(); ++i) {
        auto& s = *app.stations[i];
        std::string lbl = compact ? shortL[i] : full[i];
        float w = (TW(lbl, 15) + 40) * squeeze;
        Rectangle r{x, 8, w, 32};
        bool sel = static_cast<int>(i) == app.active;
        DrawRectangleRec(r, sel ? Color{44, 70, 110, 255} : Color{36, 40, 48, 255});
        DrawRectangleLinesEx(r, 1, sel ? kAccent : Color{70, 78, 94, 255});
        DrawCircle(static_cast<int>(x + 14), 24, 6, s.online() ? (s.telemetryLive(GetTime()) ? kGood : kWarn) : kBad);
        T(x + 26, 15, 15, kText, "%s", clip(lbl, 15, w - 30).c_str());
        if (CheckCollisionPointRec(GetMousePosition(), r) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) app.active = static_cast<int>(i);
        x += w + 8 * squeeze;
    }
    T(wx, 15, 15, me ? kText : kWarn, "%s", who.c_str());
    if (me && button({static_cast<float>(W) - kTabsW - 4 - 96, 9, 90, 30}, "Sign out")) {
        app.db.logout(); app.loginPw.v.clear(); app.loginMsg = "Signed out"; app.view = 0;
    }
    // tabs in screen order; view ids stay as they were (CLASS = 5) so --view and other code keep working
    static const int kTabView[] = {0, 5, 1, 2, 3, 4};
    int v = 0;
    for (int k = 0; k < 6; ++k) if (kTabView[k] == app.view) v = k;
    GuiToggleGroup({static_cast<float>(W) - kTabsW, 9, 92, 30}, "LIVE;CLASS;REPLAY;TRAINEES;REPORTS;ACCOUNTS", &v);
    app.view = kTabView[std::clamp(v, 0, 5)];
}

static void drawStatusBar(App& app, int W, int H) {
    DrawRectangle(0, H - 26, W, 26, {18, 20, 25, 255});
    auto& s = app.st();
    T(10, static_cast<float>(H) - 21, 14, app.syncError.empty() ? kDim : kBad, "records: %s%s   data: %s   telemetry port %d   packets lost %u",
      app.db.dir().c_str(), app.db.isRemote() ? (app.syncError.empty() ? " (shared)" : " (SERVER NOT REACHABLE)") : "", gDataDir.c_str(),
      s.telemetryPort(), s.lostPackets());
    if (!app.updateNote.empty()) T(static_cast<float>(W) - TW(app.updateNote, 14) - 12, static_cast<float>(H) - 21, 14, kWarn, "%s", app.updateNote.c_str());
    if (GetTime() < app.toastUntil) T(static_cast<float>(W) * 0.45f, static_cast<float>(H) - 21, 15, app.toastColor, "%s", app.toast.c_str());
}

// A critical error in a station log: scored ("SCORE ...: ... CRITICAL") or given by the instructor.
static bool isCriticalLine(const std::string& l) {
    return l.find("CRITICAL") != std::string::npos || l.find("instructor critical") != std::string::npos;
}

// Every frame, for every station whatever view is showing: notice a new lesson or restart, auto-save a
// lesson that has just finished, and raise the class-dashboard alert when a critical error appears.
static void stationHousekeeping(App& app, std::size_t i) {
    StationLink& s = *app.stations[i];
    StationUi& u = app.ui[i];
    const Json& info = s.info();
    bool finished = info.getBool("finished", false);
    if (u.seenChange != s.changeCounter()) {
        u.seenChange = s.changeCounter(); u.startedAt = nowLocal(); u.wasFinished = false; u.map.follow = true; u.classMap.follow = true;
    }
    if (!u.primed && !info.isNull()) { u.primed = true; u.wasFinished = finished; }
    if (finished && !u.wasFinished && app.autosave && u.savedGeneration != s.generation()) saveStationSession(app, s, u, true);
    u.wasFinished = finished;
    const auto& lg = s.log();
    if (lg.size() < u.critScanned) { u.critScanned = 0; u.critSeen = 0; }   // new lesson: the log starts again
    for (; u.critScanned < lg.size(); ++u.critScanned)
        if (isCriticalLine(lg[u.critScanned])) { ++u.critSeen; if (u.primed) u.alertUntil = GetTime() + 12; }
}

static void drawLive(App& app, int W, int H) {
    StationLink& s = app.st();
    StationUi& u = app.sui();
    const Json& info = s.info();
    double now = GetTime();
    bool live = s.telemetryLive(now);
    const TelemetryPacketV1& tp = s.telemetry();
    bool paused = info.getBool("paused", false), estop = info.getBool("estop", false), finished = info.getBool("finished", false);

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
    // lesson list from the station, marked with the syllabus state for the trainee at the station
    TraineeProgress prog;
    if (!stTrainee.empty() && app.db.findTrainee(stTrainee)) prog = app.db.syllabusProgress(stTrainee);
    std::vector<std::string> lessonLabels; std::vector<std::string> lessonIds;
    for (auto& l : s.lessons().items()) {
        std::string id = l.get("id", ""), mark;
        if (const LessonStatus* ls = prog.find(id)) {
            switch (ls->state) {
                case LessonState::Locked: mark = "[locked] "; break;
                case LessonState::Complete: mark = "[done] "; break;
                case LessonState::AwaitingSignoff: mark = "[sign-off] "; break;
                case LessonState::InProgress: mark = "[" + std::to_string(ls->approved) + "/" + std::to_string(ls->needed) + "] "; break;
                default: mark = "[open] ";
            }
            if (ls->overridden && ls->state != LessonState::Complete) mark = "[override] ";
        } else if (!prog.levels.empty()) mark = "[practice] ";
        lessonIds.push_back(id); lessonLabels.push_back(mark + l.get("title", id.c_str()));
    }
    std::vector<const char*> lp; for (auto& l : lessonLabels) lp.push_back(l.c_str());
    int focus = -1;
    GuiListViewEx(c.row(124), lp.data(), static_cast<int>(lp.size()), &u.lessonScroll, &u.lessonActive, &focus);
    {
        auto cells = c.cells(30, 3);
        if (button(cells[0], "Load lesson") && u.lessonActive >= 0 && u.lessonActive < static_cast<int>(lessonIds.size())) {
            std::string id = lessonIds[static_cast<std::size_t>(u.lessonActive)], why;
            if (!prog.mayLoad(id, &why)) {
                app.overrideLesson = id;
                app.say("Locked for " + stTrainee + ": " + why + (app.db.can(Perm::OverrideSyllabus) ? "  (give a reason to override)" : ""), kWarn);
            } else {
                app.overrideLesson.clear();
                s.request("load " + id, [&app, id](bool ok, const Json& r) { app.say(ok ? "Loaded " + id : "Load failed: " + r.get("error", "no reply"), ok ? kGood : kBad); });
            }
        }
        if (button(cells[1], "Restart")) s.request("reset");
        if (button(cells[2], "Refresh")) s.refreshLessons();
    }
    if (!app.overrideLesson.empty() && app.db.can(Perm::OverrideSyllabus) && !stTrainee.empty()) {
        auto r = c.row(28);
        field({r.x, r.y, r.width - 150, 28}, app.overrideReason);
        if (button({r.x + r.width - 144, r.y, 144, 28}, "Override + load", {150, 90, 20, 255})) {
            std::string e, id = app.overrideLesson;
            if (app.db.overrideLesson(stTrainee, id, app.overrideReason.str(), &e)) {
                app.overrideReason.set(""); app.overrideLesson.clear();
                s.request("load " + id, [&app, id](bool ok, const Json& r) { app.say(ok ? "Override recorded; loaded " + id : "Load failed: " + r.get("error", "no reply"), ok ? kWarn : kBad); });
            } else app.say("Override refused: " + e, kBad);
        }
    }
    T(c.x, c.y, 14, kDim, "%s", clip(info.isNull() ? std::string("(no reply from station)") : info.get("lesson", "") + "  |  " + info.get("vehicle_name", ""), 14, c.w).c_str()); c.y += 18;
    if (info["station"].isObject()) {   // station register: ID, licence and screen language (docs/LICENSING.md)
        const Json& sj = info["station"];
        std::string state = sj.get("state", "");
        std::string line = "Station " + sj.get("station_id", "?") + (sj.has("host") ? " (" + sj.get("host", "") + ")" : std::string()) +
                           "  |  licence: " + (state == "not_configured" ? std::string("not set up") : state + (sj.get("expires", "").empty() ? "" : " to " + sj.get("expires", ""))) +
                           (sj.has("language") ? "  |  screen language: " + sj.get("language", "") : std::string());
        bool bad = state != "valid" && state != "not_configured";
        T(c.x, c.y, 13, bad ? (state == "grace" ? kWarn : kBad) : kDim, "%s", clip(line, 13, c.w).c_str()); c.y += 17;
    }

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
        // v0.1.1 faults (docs/FAULTS.md): blowout uses the same wheel number as the puncture
        auto r4b = c.cells(27, 3);
        faultBtn(r4b[0], "Blowout", ("fault blowout " + std::to_string(app.punctureWheel.v)).c_str(), f["blown_out"].size() > 0);
        faultBtn(r4b[1], "Engine failure", "fault engine_failure", f.getBool("engine_failure", false));
        faultBtn(r4b[2], "Brake failure", "fault brake_failure", f.getBool("brake_failure", false));
        auto r4c = c.cells(27, 2);
        faultBtn(r4c[0], "Stuck throttle 50%", "fault stuck_throttle 0.5", f.get("stuck_throttle", 0.0) > 0);
        faultBtn(r4c[1], "Limp mode 40%", "fault power_loss 0.4", f.get("power_factor", 1.0) < 0.999);
        auto r5 = c.cells(27, 3);
        double fade = f.get("brake_fade", 1.0);
        T(r5[0].x, r5[0].y + 5, 15, fade < 0.999 ? kWarn : kDim, "Brake fade %%");
        numbox(r5[1], app.brakeFadePct, 0, 100);
        if (button(r5[2], "Apply fade", fade < 0.999 ? Color{150, 90, 20, 255} : BLANK)) {
            char b[64]; std::snprintf(b, sizeof b, "fault brake_fade %.2f", 1.0 - app.brakeFadePct.v / 100.0); s.request(b);
        }
    }
    if (info["four_wd"].isObject()) {
        // four-wheel-drive selector (docs/FOURWD.md): what the trainee has engaged; the instructor can set it
        const Json& fw = info["four_wd"];
        sectionTitle(c, "FOUR-WHEEL DRIVE");
        auto rq = [&](const std::string& cmd) {
            s.request(cmd, [&app](bool ok, const Json& r) { if (!ok) app.say("Refused: " + r.get("error", "no reply"), kBad); });
        };
        std::string mode = fw.get("mode", ""), selp = fw.get("selector", "");
        std::string line = mode + (fw.getBool("low_range", false) ? " (low range" : " (high range") +
                           (fw.getBool("centre_locked", false) ? ", front+rear locked)" : fw.getBool("front_driven", false) ? ", centre open)" : ", rear wheels only)");
        if (fw.getBool("pending", false)) line += ", selector at " + selp + " not engaged";
        if (fw.getBool("rear_diff_locked", false)) line += ", REAR DIFF LOCKED";
        T(c.x, c.y, 14, fw.getBool("pending", false) ? kWarn : kText, "%s", clip(line, 14, c.w).c_str());
        c.y += 20;
        bool ft = fw.get("type", "") == "full_time";
        const char* names[3] = {ft ? "H4" : "2H", ft ? "H4L" : "4H", ft ? "L4L" : "4L"};
        float bw = (c.w - 18) / 4;
        for (int i = 0; i < 3; ++i)
            if (button({c.x + i * (bw + 6), c.y, bw, 24}, names[i], mode == names[i] ? Color{40, 80, 130, 255} : BLANK)) rq(std::string("transfer ") + names[i]);
        if (fw.getBool("rear_diff_lock_fitted", false)) {
            bool lk = fw.getBool("rear_diff_locked", false);
            if (button({c.x + 3 * (bw + 6), c.y, bw, 24}, lk ? "Unlock rear" : "Lock rear", lk ? Color{150, 90, 20, 255} : BLANK)) rq(lk ? "difflock off" : "difflock on");
        }
        c.y += 30;
    }
    if (info["recovery"].getBool("enabled", false)) {
        // recovery drills (docs/RECOVERY.md): the crew's actions on the winch and tow line
        const Json& rc = info["recovery"];
        sectionTitle(c, "RECOVERY");
        auto rq = [&](const std::string& cmd) {
            s.request(cmd, [&app](bool ok, const Json& r) { if (!ok) app.say("Refused: " + r.get("error", "no reply"), kBad); });
        };
        const Json& w = rc["winch"];
        if (w.getBool("fitted", false)) {
            T(c.x, c.y, 14, w.getBool("attached", false) ? kWarn : kDim, "%s", clip(w.getBool("attached", false)
                ? TextFormat("Winch on %s%s: %s, %.1f m out, %.0f of %.0f kg", w.get("anchor", "").c_str(), w.getBool("snatch_block", false) ? " (block)" : "",
                             w.get("mode", "").c_str(), w.get("cable_out_m", 0.0), w.get("tension_kg", 0.0), w.get("rated_kg", 0.0))
                : TextFormat("Winch stowed (%.0f kg, %.0f m)", w.get("rated_kg", 0.0), w.get("cable_m", 0.0)), 14, c.w).c_str());
            c.y += 18;
            auto r1 = c.cells(27, 3);
            if (button(r1[0], "Attach nearest")) rq("winch attach");
            if (button(r1[1], "Attach + block")) rq("winch attach block");
            if (button(r1[2], "Detach")) rq("winch detach");
            auto r2 = c.cells(27, 3);
            std::string mode = w.get("mode", "hold");
            if (button(r2[0], "Winch in", mode == "in" ? Color{40, 90, 60, 255} : BLANK)) rq("winch in");
            if (button(r2[1], "Stop", BLANK)) rq("winch stop");
            if (button(r2[2], "Winch out", mode == "out" ? Color{40, 90, 60, 255} : BLANK)) rq("winch out");
        }
        const Json& cz = rc["casualty"];
        if (cz.isObject()) {
            bool on = cz.getBool("tow_attached", false);
            T(c.x, c.y, 14, on ? kWarn : kDim, "%s", clip(TextFormat("Casualty %s: %s %s, gap %.1f m, %.0f kg", cz.get("vehicle_name", "").c_str(), cz.get("tow_type", "").c_str(),
                                                                 on ? "on" : "off", cz.get("gap_m", 0.0), cz.get("tow_tension_kg", 0.0)), 14, c.w).c_str());
            c.y += 18;
            auto r3 = c.cells(27, 2);
            if (button(r3[0], "Attach tow")) rq("tow attach");
            if (button(r3[1], "Detach tow")) rq("tow detach");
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
    if (f["blown_out"].size()) fl += "blowout, ";
    else if (f["punctured"].size()) fl += "puncture, ";
    if (f.getBool("engine_failure", false)) fl += "engine failure, ";
    if (f.getBool("brake_failure", false)) fl += "brake failure, ";
    if (f.get("stuck_throttle", 0.0) > 0) fl += "stuck throttle, ";
    if (f.get("power_factor", 1.0) < 0.999) fl += "limp mode, ";
    if (f.getBool("battery_flat", false)) fl += "flat battery, ";
    if (f.getBool("lights_failed", false)) fl += "lamps failed, ";
    if (f.getBool("indicators_failed", false)) fl += "indicators failed, ";
    if (f.getBool("fuel_starved", false)) fl += f.getBool("fuel_airlock", false) ? "fuel airlocked, " : "OUT OF FUEL, ";
    else if (info.get("tank_l", 0.0) > 0 && info.get("fuel_l", 1e9) < 0.12 * info.get("tank_l", 0.0)) fl += TextFormat("low fuel %.0f L, ", info.get("fuel_l", 0.0));
    if (info.getBool("wet", false)) fl += "wet surface, ";
    if (info["environment"].getBool("headlights_required", false)) fl += "headlights needed, ";
    if (info["lights"].getBool("blackout", false)) fl += "BLACKOUT lights, ";
    if (info["lights"].getBool("night_vision", false)) fl += "night vision, ";
    if (info.get("payload_kg", 0.0) > 0) fl += TextFormat("payload %.0f kg, ", info.get("payload_kg", 0.0));
    if (!fl.empty()) fl.resize(fl.size() - 2);
    r.y += 4;
    T(r.x, r.y, 15, fl.empty() ? kDim : kWarn, "%s", clip("Active: " + (fl.empty() ? std::string("no faults") : fl), 15, r.w).c_str()); r.y += 24;

    // convoy lessons (docs/CONVOY.md): state, gaps front to back, halt / move, speed and spacing
    if (info["convoy"].isObject()) {
        const Json& cv = info["convoy"];
        sectionTitle(r, "CONVOY");
        std::string st = cv.get("state", "");
        T(r.x, r.y, 14, st == "moving" || st == "arrived" ? kText : kWarn, "%s",
          clip(TextFormat("%s, lead at %.0f of %.0f m, %g km/h (max %g), keep %g-%g m", st.c_str(), cv.get("lead_m", 0.0), cv.get("route_m", 0.0),
                          cv.get("speed_kph", 0.0), cv.get("max_kph", 0.0), cv.get("min_gap_m", 0.0), cv.get("max_gap_m", 0.0)), 14, r.w).c_str());
        r.y += 18;
        std::string line;
        double lo = cv.get("min_gap_m", 0.0), hi = cv.get("max_gap_m", 1e9);
        bool bad = false;
        for (auto& m : cv["members"].items()) {
            double g = m.get("gap_m", -1.0);
            if (g < 0) continue;   // the lead has no gap
            if (!line.empty()) line += "  ";
            line += m.get("label", "?") + (g >= 0 ? TextFormat(" %.0f", g) : "");
            if (!m.getBool("ai", false) && g >= 0 && (g < lo || g > hi) && st != "forming_up") bad = true;
        }
        T(r.x, r.y, 13, bad ? kWarn : kDim, "%s", clip(line, 13, r.w).c_str());
        r.y += 18;
        auto cmd = [&](const std::string& a) {
            s.request("convoy " + a, [&app](bool ok, const Json& rep) { if (!ok || !rep.getBool("ok", true)) app.say("Convoy: " + rep.get("error", "no reply"), kBad); });
        };
        auto c1 = r.cells(26, 4);
        if (button(c1[0], st == "forming_up" ? "Move off" : "Move", st == "moving" ? BLANK : Color{40, 110, 60, 255})) cmd("go");
        if (button(c1[1], "Halt", st == "halted" ? Color{150, 90, 20, 255} : BLANK)) cmd("halt");
        numbox(c1[2], app.convoyKph, 5, 200);
        if (button(c1[3], "Set km/h")) cmd("speed " + std::to_string(app.convoyKph.v));
        auto c2 = r.cells(26, 4);
        T(c2[0].x, c2[0].y + 5, 14, kDim, "Spacing m");
        numbox(c2[1], app.convoyMinGap, 1, 500);
        numbox(c2[2], app.convoyMaxGap, 2, 1000);
        if (button(c2[3], "Set gaps")) cmd("spacing " + std::to_string(app.convoyMinGap.v) + " " + std::to_string(app.convoyMaxGap.v));
    }

    // weather and light at the station: applied live, recorded for replay ("weather ..." commands)
    sectionTitle(r, "WEATHER AND LIGHT");
    {
        const Json& env = info["environment"];
        bool haveEnv = env.isObject();
        std::string sum = haveEnv ? env.get("summary", "") : std::string("(station does not report conditions)");
        T(r.x, r.y, 14, haveEnv && (env.get("rain", 0.0) > 0 || env.get("visibility_m", 20000.0) < 1000 || env.get("daylight", 1.0) < 0.4) ? kWarn : kText,
          "%s", clip(sum, 14, r.w).c_str());
        r.y += 20;
        auto weather = [&](const std::string& args) {
            s.request("weather " + args, [&app, args](bool ok, const Json& rep) { if (!ok) app.say("Weather not changed: " + rep.get("error", "no reply"), kBad); });
        };
        double tod = env.get("time_h", 12.0), rain = env.get("rain", 0.0), fog = env.get("fog_m", 0.0), haze = env.get("haze_m", 0.0), wet = env.get("wetness", 0.0);
        const Color on{40, 90, 140, 255};
        auto r1 = r.cells(26, 4);
        if (button(r1[0], "Day", tod > 7.5 && tod < 17 ? on : BLANK)) weather("day");
        if (button(r1[1], "Dawn", tod >= 5.5 && tod <= 7.5 ? on : BLANK)) weather("dawn");
        if (button(r1[2], "Dusk", tod >= 17 && tod <= 19 ? on : BLANK)) weather("dusk");
        if (button(r1[3], "Night", tod > 19 || tod < 5.5 ? on : BLANK)) weather("night");
        auto r2 = r.cells(26, 4);
        if (button(r2[0], "Clear", rain == 0 && fog == 0 && haze == 0 ? on : BLANK)) weather("clear");
        if (button(r2[1], "Rain", rain > 0 && rain < 0.7 ? on : BLANK)) weather("clear rain");
        if (button(r2[2], "Storm", rain >= 0.7 ? on : BLANK)) weather("clear storm");
        if (button(r2[3], "Harmattan", haze > 0 ? on : BLANK)) weather(haze > 0 ? "haze 0" : "harmattan");
        auto r3 = r.cells(26, 4);
        T(r3[0].x, r3[0].y + 5, 14, kDim, "Time");
        numbox(r3[1], app.envHour, 0, 23);
        numbox(r3[2], app.envMinute, 0, 59);
        if (button(r3[3], "Set time")) { char b[32]; std::snprintf(b, sizeof b, "time %02d:%02d", app.envHour.v, app.envMinute.v); weather(b); }
        auto r4 = r.cells(26, 4);
        T(r4[0].x, r4[0].y + 5, 14, kDim, "Fog m");
        numbox(r4[1], app.envFogM, 0, 5000);
        if (button(r4[2], fog > 0 ? "Fog: ON" : "Fog", fog > 0 ? on : BLANK)) weather("fog " + std::to_string(fog > 0 && app.envFogM.v == static_cast<int>(fog) ? 0 : app.envFogM.v));
        if (button(r4[3], wet >= 0.5 ? "Road: wet" : wet > 0.1 ? "Road: damp" : "Road: dry", wet >= 0.5 ? on : BLANK)) weather(wet >= 0.5 ? "dry" : "wet");
        // moonlight for night and night-vision training (blackout drives, docs/BLACKOUT.md)
        double moon = env.get("moon", 0.0);
        auto r5 = r.cells(26, 4);
        T(r5[0].x, r5[0].y + 5, 14, kDim, "Moon");
        if (button(r5[1], "None", moon < 0.25 ? on : BLANK)) weather("moonless");
        if (button(r5[2], "Half", moon >= 0.25 && moon < 0.75 ? on : BLANK)) weather("half_moon");
        if (button(r5[3], "Full", moon >= 0.75 ? on : BLANK)) weather("full_moon");
        // seasons and river flooding (docs/SEASONS.md)
        std::string season = env.get("season", "none");
        double flood = env.get("flood_m", 0.0);
        auto r6 = r.cells(26, 4);
        T(r6[0].x, r6[0].y + 5, 14, kDim, "Season");
        if (button(r6[1], "None", season == "none" ? on : BLANK)) weather("season none flood 0");
        if (button(r6[2], "Dry", season == "dry" ? on : BLANK)) weather("dry_season");
        if (button(r6[3], "Rainy", season == "rainy" ? on : BLANK)) weather("rainy_season");
        auto r7 = r.cells(26, 4);
        T(r7[0].x, r7[0].y + 5, 14, kDim, "Flood cm");
        numbox(r7[1], app.envFloodCm, 0, 500);
        if (button(r7[2], flood > 0 ? "Flood: ON" : "Flood", flood > 0 ? on : BLANK)) {
            char b[48]; std::snprintf(b, sizeof b, "flood %.2f", flood > 0 ? 0.0 : app.envFloodCm.v / 100.0); weather(b);
        }
        T(r7[3].x, r7[3].y + 5, 14, flood > 0 ? kWarn : kDim, flood > 0 ? "%.2f m" : "-", flood);
    }
    sectionTitle(r, "DRIVING TEST");
    {
        Col& col = r;
        const TestAttempt* ta = stTrainee.empty() || !app.db.findTrainee(stTrainee) ? nullptr : app.db.openTestAttempt(stTrainee);
        const auto& tests = app.db.tests();
        if (ta) {
            const TestDefinition* td = app.db.findTest(ta->testId);
            TestResult tr = app.db.gradeAttempt(*ta);
            int n = td ? static_cast<int>(td->parts.size()) : 0;
            T(col.x, col.y, 15, kAccent, "%s", clip(ta->testTitle + ": " + tr.summary(), 15, col.w).c_str()); col.y += 20;
            if (td && tr.nextPart < n) {
                T(col.x, col.y, 14, kDim, "%s", clip("Next: " + td->parts[static_cast<std::size_t>(tr.nextPart)].title + (info.get("exam", "").empty() ? "   (station not under test conditions)" : ""), 14, col.w).c_str());
                col.y += 19;
            }
            auto rr = col.row(28);
            if (button({rr.x, rr.y, 120, 28}, td && tr.nextPart < n ? TextFormat("Load part %d", tr.nextPart + 1) : "Load part", {40, 80, 130, 255}) && td && tr.nextPart < n)
                loadTestPart(app, s, *td, tr.nextPart);
            field({rr.x + 126, rr.y, rr.width - 126 - 86, 28}, app.testReason);
            if (button({rr.x + rr.width - 80, rr.y, 80, 28}, "Abandon", {140, 30, 30, 255})) {
                std::string e;
                if (app.db.abandonTest(ta->id, app.testReason.str(), &e)) { app.testReason.set(""); s.request("exam -"); app.say("Test abandoned: no result recorded", kWarn); }
                else app.say("Cannot abandon: " + e + (app.testReason.str().empty() ? "  (type the reason in the box first)" : ""), kBad);
            }
        } else if (tests.empty()) {
            T(col.x, col.y, 14, kDim, "No tests in data/tests"); col.y += 19;
        } else {
            app.testSel = std::max(0, std::min(app.testSel, static_cast<int>(tests.size()) - 1));
            const TestDefinition& td = tests[static_cast<std::size_t>(app.testSel)];
            auto rr = col.row(28);
            if (button({rr.x, rr.y, 28, 28}, "<")) app.testSel = (app.testSel + static_cast<int>(tests.size()) - 1) % static_cast<int>(tests.size());
            T(rr.x + 36, rr.y + 6, 15, kText, "%s", clip(td.title + "  (" + std::to_string(td.parts.size()) + " parts)", 15, rr.width - 36 - 150).c_str());
            if (button({rr.x + rr.width - 144, rr.y, 28, 28}, ">")) app.testSel = (app.testSel + 1) % static_cast<int>(tests.size());
            std::string why;
            bool ok = !stTrainee.empty() && app.db.testEligible(stTrainee, td.id, &why);
            if (button({rr.x + rr.width - 110, rr.y, 110, 28}, "Start test", ok ? Color{40, 110, 60, 255} : BLANK)) {
                std::string e, id;
                if (stTrainee.empty()) app.say("Assign a trainee to the station first", kWarn);
                else if ((id = app.db.startTest(stTrainee, td.id, s.label(), &e)).empty()) app.say("Cannot start: " + e, kBad);
                else { app.say("Started " + td.title + " for " + stTrainee + " (" + id + ")", kGood); loadTestPart(app, s, td, 0); }
            }
            T(col.x, col.y, 14, ok ? kGood : kDim, "%s", clip(stTrainee.empty() ? std::string("Assign a trainee to run a test") : ok ? "May be taken now" + std::string(td.placeholder() ? " (criteria not yet confirmed by the Army)" : "") : "Not now: " + why, 14, col.w).c_str());
            col.y += 19;
        }
    }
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

    // ------------------------------------------------ first parade check (docs/PREDRIVE.md): over the map
    if (info["predrive"].isObject() && info["predrive"].getBool("enabled", false)) {
        const Json& pd = info["predrive"];
        auto rq = [&](const std::string& cmd) {
            s.request(cmd, [&app](bool ok, const Json& r) { if (!ok || !r.getBool("ok", true)) app.say("Refused: " + r.get("error", "no reply"), kBad); });
        };
        Rectangle tb{mapR.x + mapR.width - 170 - 96, mapR.y + 8, 88, 26};
        if (button(tb, app.pdShow ? "Checks: on" : "Checks", app.pdShow ? Color{40, 90, 140, 255} : BLANK)) app.pdShow = !app.pdShow;
        if (app.pdShow) {
            const auto& items = pd["items"].items();
            const float bw = 400, rowH = 16;
            float bh = 80 + static_cast<float>(items.size()) * rowH + 96;
            Rectangle box{mapR.x + 8, mapR.y + 50, bw, std::min(bh, mapR.height - 58)};
            DrawRectangleRec(box, Fade(Color{20, 22, 28, 255}, 0.9f));
            DrawRectangleLinesEx(box, 1, kDim);
            float x = box.x + 8, y = box.y + 6;
            std::string head = "FIRST PARADE CHECK (" + pd.get("drill", "POWDER") + ")";
            head += pd.getBool("evaluated", false) ? "  scored" : pd.getBool("active", false) ? (pd.getBool("required", false) ? "  required, running" : "  running") : "  not started";
            T(x, y, 15, kAccent, "%s", head.c_str()); y += 20;
            int insp = 0, found = 0, planted = 0;
            for (auto& it : items) {
                bool defect = it.get("state", "ok") != "ok" || it.getBool("rectified", false);
                insp += it.getBool("inspected", false); planted += defect;
                found += defect && it.get("mark", "") == "defect";
            }
            T(x, y, 13, kDim, "%d of %d checked, %d of %d defects found   fuel %.0f of %.0f L%s", insp, static_cast<int>(items.size()), found, planted,
              pd.get("fuel_l", 0.0), pd.get("tank_l", 0.0), pd.getBool("airlock", false) ? "  AIRLOCKED" : "");
            y += 18;
            float maxY = box.y + box.height - 92;
            for (auto& it : items) {
                if (y > maxY) { T(x, y, 12, kDim, "..."); y += rowH; break; }
                std::string state = it.get("state", "ok"), mark = it.get("mark", "");
                bool defect = state != "ok";
                Color c = defect ? kWarn : kText;
                T(x, y, 12.5f, kAccent, "%s", it.get("letter", "?").c_str());
                T(x + 16, y, 12.5f, c, "%s", clip(it.get("label", "") + (defect ? "  [" + it.get("state_label", state.c_str()) + "]" : std::string()), 12.5f, 230).c_str());
                std::string st = mark == "ok" ? "serviceable" : mark == "defect" ? (it.getBool("rectified", false) ? "put right" : "DEFECT") :
                                 it.getBool("inspected", false) ? "inspected" : it.get("progress", 0.0) > 0 ? "inspecting" : "-";
                bool wrong = (defect && mark == "ok") || (!defect && mark == "defect" && !it.getBool("rectified", false));
                T(x + 256, y, 12.5f, wrong ? kBad : mark == "defect" ? kWarn : mark == "ok" ? kGood : kDim, "%s", st.c_str());
                y += rowH;
            }
            // plant a defect: item < >, state < >, Plant; repair; start the check; fuel
            float ry = box.y + box.height - 88;
            int ni = static_cast<int>(items.size());
            if (ni > 0) {
                app.pdItem = std::clamp(app.pdItem, 0, ni - 1);
                const Json& sel = items[static_cast<std::size_t>(app.pdItem)];
                // the defects this item can have, from the station's item file
                std::vector<std::string> states;
                for (auto& o : sel["states"].items()) states.push_back(o.str());
                if (states.empty()) states.push_back("low");
                const int ns = static_cast<int>(states.size());
                app.pdState = std::clamp(app.pdState, 0, ns - 1);
                if (button({x, ry, 22, 24}, "<")) { app.pdItem = (app.pdItem + ni - 1) % ni; app.pdState = 0; }
                T(x + 28, ry + 5, 13, kText, "%s", clip(sel.get("label", ""), 13, 150).c_str());
                if (button({x + 182, ry, 22, 24}, ">")) { app.pdItem = (app.pdItem + 1) % ni; app.pdState = 0; }
                if (button({x + 210, ry, 22, 24}, "<")) app.pdState = (app.pdState + ns - 1) % ns;
                T(x + 238, ry + 5, 13, kWarn, "%s", states[static_cast<std::size_t>(app.pdState)].c_str());
                if (button({x + 290, ry, 22, 24}, ">")) app.pdState = (app.pdState + 1) % ns;
                if (button({x + 318, ry, 66, 24}, "Plant", {150, 90, 20, 255})) rq("predrive defect " + sel.get("id", "") + " " + states[static_cast<std::size_t>(app.pdState)]);
                ry += 29;
                if (button({x, ry, 92, 24}, "Repair item")) rq("predrive repair " + sel.get("id", ""));
            }
            if (button({x + 98, ry, 92, 24}, "Repair all", {40, 90, 60, 255})) rq("predrive repair all");
            bool act = pd.getBool("active", false);
            if (button({x + 196, ry, 92, 24}, act ? "Stop check" : "Start check", act ? BLANK : Color{40, 80, 130, 255})) rq(act ? "predrive stop" : "predrive start required");
            if (button({x + 294, ry, 90, 24}, pd.get("drill", "POWDER") == "POWDER" ? "Use FLOWER" : "Use POWDER")) rq(std::string("predrive drill ") + (pd.get("drill", "POWDER") == "POWDER" ? "FLOWER" : "POWDER"));
            ry += 29;
            T(x, ry + 5, 13, kDim, "Fuel %%");
            numbox({x + 48, ry, 60, 24}, app.fuelPct, 0, 100);
            if (button({x + 112, ry, 60, 24}, "Set")) rq("fuel " + std::to_string(app.fuelPct.v) + "%");
            T(x + 182, ry + 5, 13, kDim, "use x");
            numbox({x + 222, ry, 56, 24}, app.fuelRate, 0, 500);
            if (button({x + 282, ry, 46, 24}, "Set")) rq("fuel rate " + std::to_string(app.fuelRate.v));
            if (button({x + 334, ry, 50, 24}, "Bleed", pd.getBool("airlock", false) ? Color{150, 90, 20, 255} : BLANK)) rq("fuel bleed");
        }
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

static const Color kNote = {175, 145, 255, 255};   // debrief and live instructor notes

static std::string mmss(double t) {
    int v = static_cast<int>(std::max(0.0, t) + 0.5);
    char b[32]; std::snprintf(b, sizeof b, "%d:%02d", v / 60, v % 60);
    return b;
}

// ----------------------------------------------------------------------------- class dashboard

// Station label as the top bar shows it.
static std::string stationName(App& app, std::size_t i) {
    auto& s = *app.stations[i];
    return s.info().isObject() && s.info().getBool("shared", false) ? s.info().get("slot_label", "Station") : "Station " + std::to_string(i + 1);
}

// All driver stations of the class on one screen: who is driving what, live score and speed, a small
// map, and alerts (critical error, e-stop, input fault, station lost). Class-wide pause / resume /
// e-stop. "Open" switches to the station's LIVE view for the full controls.
static void drawClass(App& app, int W, int H) {
    double now = GetTime();
    const std::size_t n = app.stations.size();
    int online = 0, driving = 0, paused = 0, finished = 0, alerts = 0;
    double scoreSum = 0; int scored = 0;
    for (std::size_t i = 0; i < n; ++i) {
        auto& s = *app.stations[i];
        const Json& info = s.info();
        if (!s.online()) { ++alerts; continue; }
        ++online;
        bool p = info.getBool("paused", false) || info.getBool("estop", false), f = info.getBool("finished", false);
        paused += p && !f; finished += f; driving += !p && !f && s.telemetryLive(now);
        if (!info.get("lesson", "").empty()) { scoreSum += info.get("score", 0.0); ++scored; }
        alerts += info.getBool("estop", false) || (s.telemetry().status & 8u) || app.ui[i].alertUntil > now;
    }

    // ------------------------------------------------ summary and class-wide controls
    DrawRectangle(0, 48, W, 56, kPanel);
    T(14, 58, 20, kText, "CLASS");
    T(90, 56, 15, kText, "%zu stations   %d online   %d driving   %d paused   %d finished", n, online, driving, paused, finished);
    T(90, 78, 14, alerts ? kBad : kDim, "%s", alerts ? TextFormat("%d station%s need%s attention (red border)", alerts, alerts == 1 ? "" : "s", alerts == 1 ? "s" : "")
                                                    : scored ? TextFormat("class average score %.1f", scoreSum / scored) : "no lessons loaded");
    float bx = static_cast<float>(W) - 14;
    auto all = [&](const char* cmd) { for (auto& s : app.stations) if (s->online()) s->request(cmd); };
    bx -= 150; if (button({bx, 60, 150, 34}, "E-STOP ALL", {150, 30, 30, 255})) app.confirmAll = 1;
    bx -= 136; if (button({bx, 60, 130, 34}, "Resume all", {40, 110, 60, 255})) { all("resume"); app.say("Resume sent to every station", kGood); }
    bx -= 136; if (button({bx, 60, 130, 34}, "Pause all")) { all("pause"); app.say("Pause sent to every station", kWarn); }
    GuiCheckBox({bx - 150, 69, 16, 16}, "Auto-save runs", &app.autosave);

    // ------------------------------------------------ tiles
    if (n == 0) { T(20, 130, 16, kDim, "No stations: start ids_instructor with --station HOST:PORT (or stations.txt)."); return; }
    Rectangle area{8, 112, static_cast<float>(W) - 16, static_cast<float>(H) - 112 - 26 - 8};
    int cols = 1; float best = -1;
    for (int c = 1; c <= static_cast<int>(n); ++c) {   // the grid that gives the largest tiles near 16:10
        int rows = static_cast<int>((n + c - 1) / c);
        float tw = area.width / c - 8, th = area.height / rows - 8;
        float fit = std::min(tw, th * 1.6f);
        if (fit > best) { best = fit; cols = c; }
    }
    int rows = static_cast<int>((n + cols - 1) / cols);
    float tw = area.width / cols - 8, th = area.height / rows - 8;
    bool openedOther = false;
    for (std::size_t i = 0; i < n && !openedOther; ++i) {
        auto& s = *app.stations[i];
        StationUi& u = app.ui[i];
        const Json& info = s.info();
        const TelemetryPacketV1& tp = s.telemetry();
        Rectangle t{area.x + (i % cols) * (tw + 8) + 4, area.y + (i / cols) * (th + 8) + 4, tw, th};
        bool on = s.online(), live = s.telemetryLive(now);
        bool estop = info.getBool("estop", false), pz = info.getBool("paused", false), fin = info.getBool("finished", false);
        bool inputFault = (tp.status & 8u) != 0 && s.haveTelemetry();
        bool crit = u.alertUntil > now;
        std::string state; Color sc = kDim;
        if (!on) { state = "STATION LOST"; sc = kBad; }
        else if (estop) { state = "E-STOP"; sc = kBad; }
        else if (fin) { bool pass = info.getBool("passed", false); state = pass ? "FINISHED - PASS" : "FINISHED - FAIL"; sc = pass ? kGood : kBad; }
        else if (pz) { state = "PAUSED"; sc = kWarn; }
        else if (info.get("lesson", "").empty()) { state = "NO LESSON"; }
        else if (live) { state = "DRIVING"; sc = kGood; }
        else { state = "WAITING"; sc = kDim; }
        bool attention = !on || estop || inputFault || crit;
        DrawRectangleRec(t, kPanel);
        bool flash = attention && static_cast<int>(now * 2.5) % 2 == 0;
        DrawRectangleLinesEx(t, attention ? 3.f : 1.f, attention ? (flash ? kBad : Color{120, 40, 36, 255}) : static_cast<int>(i) == app.active ? kAccent : Color{70, 78, 94, 255});
        // header
        Rectangle hd{t.x + 3, t.y + 3, t.width - 6, 30};
        DrawRectangleRec(hd, {40, 45, 54, 255});
        DrawCircle(static_cast<int>(hd.x + 14), static_cast<int>(hd.y + 15), 6, on ? (live ? kGood : kWarn) : kBad);
        std::string name = stationName(app, i);
        T(hd.x + 26, hd.y + 6, 17, kText, "%s", name.c_str());
        T(hd.x + 30 + TW(name, 17), hd.y + 9, 13, kDim, "%s", s.label().c_str());
        float stw = TW(state, 15);
        T(hd.x + hd.width - 70 - stw - 10, hd.y + 7, 15, sc, "%s", state.c_str());
        if (button({hd.x + hd.width - 66, hd.y + 2, 64, 26}, "Open")) { app.active = static_cast<int>(i); app.view = 0; openedOther = true; }

        // body: text on the left, map on the right (map below when the tile is tall and narrow)
        float bodyY = hd.y + hd.height + 6, bodyH = t.y + t.height - bodyY - 4;
        bool side = t.width > 1.15f * bodyH;
        float textW = side ? std::max(200.f, t.width * 0.44f) : t.width - 16;
        Col c{t.x + 10, bodyY, textW - 10, 3};
        std::string tid = info.get("trainee_id", ""), tname = info.get("trainee_name", "");
        T(c.x, c.y, 16, tid.empty() ? kWarn : kText, "%s", clip(tid.empty() ? std::string("No trainee assigned") : (tname.empty() ? tid : tname + "  " + tid), 16, c.w).c_str()); c.y += 21;
        std::string lesson = info.get("title", info.get("lesson", "").c_str());
        T(c.x, c.y, 14, kDim, "%s", clip(lesson.empty() ? std::string("-") : lesson, 14, c.w).c_str()); c.y += 18;
        T(c.x, c.y, 14, kDim, "%s", clip(info.get("vehicle_name", ""), 14, c.w).c_str()); c.y += 22;
        if (!info.get("exam", "").empty()) { T(c.x, c.y, 13.5f, kAccent, "%s", clip(info.get("exam", ""), 13.5f, c.w).c_str()); c.y += 18; }
        double score = info.get("score", 0.0), pass = info.get("pass_mark", 70.0);
        Color scc = crit || u.critSeen ? kBad : score >= pass ? kGood : kWarn;
        if (!info.get("lesson", "").empty() && on) {
            float big = std::clamp(bodyH * 0.22f, 26.f, 46.f);
            T(c.x, c.y, big, scc, "%.0f", score);
            T(c.x + TW("100", big) + 6, c.y + big * 0.45f, 13, kDim, "score  (pass %.0f)", pass);
            c.y += big + 4;
            const char* gears[] = {"R", "N", "1", "2", "3", "4", "5", "6", "7", "8", "9"};
            T(c.x, c.y, 15, kText, "%3.0f km/h   gear %s   %s", tp.speed * 3.6f, gears[std::clamp(tp.gear + 1, 0, 10)], mmss(info.get("time", 0.0)).c_str()); c.y += 21;
            if (u.critSeen) { T(c.x, c.y, 14, kBad, "%zu critical error%s", u.critSeen, u.critSeen == 1 ? "" : "s"); c.y += 19; }
        }
        if (inputFault) { T(c.x, c.y, 14, kBad, "INPUT FAULT: check the wheel / pedals"); c.y += 19; }
        // the latest scoring event or instructor action from the station log
        const auto& lg = s.log();
        for (std::size_t k = lg.size(); k-- > 0;) {
            const std::string& l = lg[k];
            if (l.find("SCORE") == std::string::npos && l.find("instructor") == std::string::npos) continue;
            if (c.y + 16 < t.y + t.height) {
                Color lc = isCriticalLine(l) ? kBad : l.find("SCORE") != std::string::npos ? kWarn : kAccent;
                T(c.x, c.y, 13, lc, "%s", clip(tidyLog(l), 13, c.w).c_str());
                c.y += 17;
            }
            break;
        }
        // quick controls
        if (on && c.y + 30 < t.y + t.height) {
            float by = std::max(c.y + 2, t.y + t.height - 34);
            if (side || by > c.y) {
                Rectangle b1{c.x, by, (c.w - 6) / 2, 28}, b2{c.x + (c.w - 6) / 2 + 6, by, (c.w - 6) / 2, 28};
                if (button(b1, pz && !estop ? "Resume" : estop ? "Clear e-stop" : "Pause", pz ? Color{40, 110, 60, 255} : BLANK)) s.request(pz ? "resume" : "pause");
                if (button(b2, "E-STOP", {150, 30, 30, 255})) s.request("estop");
            }
        }
        // mini map
        Rectangle mr = side ? Rectangle{t.x + textW + 4, bodyY, t.width - textW - 10, bodyH - 2}
                            : Rectangle{t.x + 6, c.y + 6, t.width - 12, t.y + t.height - c.y - 12};
        if (mr.width > 60 && mr.height > 50) {
            const LocalLesson* L = localLesson(info.get("lesson", ""));
            if (u.classMap.scale == 6 && u.classMap.follow) u.classMap.scale = 2.5f;
            Color vc = (tp.status & 2u) ? kBad : (tp.status & 1u) ? kWarn : Color{250, 220, 80, 255};
            drawMap(mr, u.classMap, L, live || s.haveTelemetry(), tp.position[0], tp.position[1], tp.yaw, vc, s.trail(), s.trail().size(), {}, nullptr, &s.traffic());
            if (!u.classMap.follow && button({mr.x + mr.width - 80, mr.y + 6, 74, 24}, "Follow")) u.classMap.follow = true;
        }
    }

    if (app.confirmAll == 1) {
        int res = GuiMessageBox({static_cast<float>(W) / 2 - 230, static_cast<float>(H) / 2 - 80, 460, 160}, "E-STOP ALL",
                                "Stop every vehicle in the class now?", "E-STOP ALL;Cancel");
        if (res >= 0) {
            app.confirmAll = 0;
            if (res == 1) { all("estop"); app.say("E-STOP sent to every station", kBad); }
        }
    }
    if (!typing() && IsKeyPressed(KEY_F12) && app.confirmAll == 0) app.confirmAll = 1;
}

// Play a stored voice note through the default speakers (audio is opened on first use).
static void playVoiceNote(App& app, const std::string& sessionId, const std::string& noteId) {
    if (app.haveNoteSound && IsSoundPlaying(app.noteSound)) { StopSound(app.noteSound); return; }
    std::string wav = app.db.loadDebriefAudio(sessionId, noteId);
    if (wav.empty()) { app.say("The voice note could not be loaded", kBad); return; }
    if (!app.audioReady) {
        InitAudioDevice();
        app.audioReady = IsAudioDeviceReady();
        if (!app.audioReady) { app.say("No speakers or audio device found", kBad); return; }
    }
    if (app.haveNoteSound) { UnloadSound(app.noteSound); app.haveNoteSound = false; }
    Wave w = LoadWaveFromMemory(".wav", reinterpret_cast<const unsigned char*>(wav.data()), static_cast<int>(wav.size()));
    if (!w.data) { app.say("The voice note is not a readable WAV file", kBad); return; }
    app.noteSound = LoadSoundFromWave(w);
    UnloadWave(w);
    app.haveNoteSound = true;
    PlaySound(app.noteSound);
}

// Stop the microphone and store what was said as a debrief note at the time recording started.
static void saveVoiceNote(App& app, const std::string& sessionId) {
    app.voice.stop();
    std::vector<std::int16_t> pcm = app.voice.take();
    if (pcm.size() < static_cast<std::size_t>(VoiceRecorder::kRate / 2)) { app.say("Voice note too short: not saved", kWarn); return; }
    std::string e, text = app.debriefText.str();
    std::string id = app.db.addDebriefNote(sessionId, app.voiceAt, text, encodeWav(pcm, VoiceRecorder::kRate), &e);
    if (id.empty()) { app.say("Voice note not saved: " + e, kBad); return; }
    app.debriefText.set("");
    app.say("Voice note saved at " + mmss(app.voiceAt) + " (" + std::to_string(static_cast<int>(pcm.size() / VoiceRecorder::kRate)) + " s)", kGood);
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

    // debrief: faults numbered in time order, live notes and debrief notes, placed with the replay path
    const SessionRecord* srec = app.replaySessionId.empty() ? nullptr : app.db.findSession(app.replaySessionId);
    Json events = p ? p->session().assessor.report()["events"] : Json::array();
    Debrief deb = buildDebrief(events, srec ? srec->notes : Json::array(), srec ? srec->debrief : Json::array(), p ? &p->samples() : nullptr);
    if (app.debriefActive >= static_cast<int>(deb.items.size())) app.debriefActive = -1;
    if (p && app.playing && app.stopAtFaults && !app.scrubbing) {   // pause on each fault as playback reaches it
        for (std::size_t i = 0; i < deb.items.size(); ++i) {
            const DebriefItem& it = deb.items[i];
            if (it.isFault() && it.t > app.lastPlayT && it.t <= app.replayT) {
                app.replayT = it.t; app.playing = false; app.debriefActive = static_cast<int>(i);
                app.debriefScroll = std::max(0, static_cast<int>(i) - 3);
                app.say("Fault " + std::to_string(it.number) + ": " + it.text, it.kind == DebriefItem::Kind::Critical ? kBad : kWarn);
                break;
            }
        }
    }
    app.lastPlayT = app.replayT;
    if (srec && app.voice.recording() && app.voice.seconds() >= VoiceRecorder::kMaxSeconds - 0.05) saveVoiceNote(app, srec->id);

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

    if (p && !deb.faults.empty()) {
        c.y += 8;
        sectionTitle(c, "FAULTS BY RULE");
        T(c.x, c.y, 14, deb.criticalCount ? kBad : kText, "%d faults, %d critical, %.0f points", deb.faultCount, deb.criticalCount, deb.penaltyTotal); c.y += 22;
        for (std::size_t i = 0; i < deb.faults.size() && c.y < H - 60; ++i) {
            const FaultGroup& g = deb.faults[i];
            T(c.x, c.y, 14, g.critical ? kBad : kWarn, "%dx", g.count);
            T(c.x + 36, c.y, 14, kText, "%s", clip(faultLabel(g.rule), 14, c.w - 36 - 70).c_str());
            T(c.x + c.w - 60, c.y, 14, kDim, "%5.0f pts", g.penalty);
            c.y += 20;
        }
    }

    // ------------------------------------------------ centre: map + timeline
    if (p && app.pendingSeek >= 0 && (simulated >= app.pendingSeek || p->done())) { app.replayT = std::min(app.pendingSeek, simulated); app.pendingSeek = -1; }
    const float TLH = 138;
    Rectangle mapR{LW + 8, 56, rx - LW - 16, static_cast<float>(H) - 56 - 26 - TLH - 14};
    const ReplaySample* sm = p ? p->sampleAt(app.replayT) : nullptr;
    const LocalLesson* L = p ? localLesson(p->session().lesson.id) : nullptr;
    std::vector<MapMarker> marks;
    {
        int noteNo = 0;
        for (auto& it : deb.items) {
            if (it.isNote()) ++noteNo;
            if (!it.havePos) continue;
            Color mc = it.kind == DebriefItem::Kind::Critical ? kBad : it.kind == DebriefItem::Kind::Fault ? kWarn
                     : it.kind == DebriefItem::Kind::Advisory ? Fade(kWarn, 0.45f) : kNote;
            std::string lbl = it.isFault() ? std::to_string(it.number) + " " + (it.text.size() > 34 ? it.text.substr(0, 32) + ".." : it.text) : it.isNote() ? "N" + std::to_string(noteNo) : "";
            marks.push_back({it.x, it.y, mc, lbl});
        }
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
        for (auto& it : deb.items) {
            float ex = bar.x + static_cast<float>(it.t / dur) * bar.width;
            if (it.isFault()) DrawRectangle(static_cast<int>(ex) - 1, static_cast<int>(bar.y - 8), 3, static_cast<int>(bar.height + 16), it.kind == DebriefItem::Kind::Critical ? kBad : kWarn);
            else if (it.isNote()) { DrawTriangle({ex, bar.y - 2}, {ex + 6, bar.y - 12}, {ex - 6, bar.y - 12}, kNote); DrawTriangle({ex, bar.y - 2}, {ex - 6, bar.y - 12}, {ex + 6, bar.y - 12}, kNote); }
            else DrawRectangle(static_cast<int>(ex), static_cast<int>(bar.y), 1, static_cast<int>(bar.height), Fade(kWarn, 0.5f));
        }
        float hx = bar.x + static_cast<float>(app.replayT / dur) * bar.width;
        DrawRectangle(static_cast<int>(hx) - 2, static_cast<int>(bar.y - 4), 5, static_cast<int>(bar.height + 8), RAYWHITE);
        Vector2 m = GetMousePosition();
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && CheckCollisionPointRec(m, {bar.x, bar.y - 10, bar.width, bar.height + 20})) app.scrubbing = true;
        if (app.scrubbing) {
            if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) app.replayT = std::clamp(static_cast<double>((m.x - bar.x) / bar.width) * dur, t0, simulated);
            else app.scrubbing = false;
        }
        T(tl.x + 10, tl.y + 116, 13, kDim, "Space: play/pause   N / P: next / previous fault   drag the timeline to seek   orange/red: faults   purple: notes");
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
    sectionTitle(r, "DEBRIEF");
    if (p) {
        double lo = t0, hi = simulated;
        auto jumpTo = [&](int idx) {
            if (idx < 0 || idx >= static_cast<int>(deb.items.size())) return;
            app.debriefActive = idx;
            app.replayT = std::clamp(deb.items[static_cast<std::size_t>(idx)].t - 2.0, lo, hi);
            app.lastPlayT = app.replayT;
            app.debriefScroll = std::max(0, idx - 3);
        };
        double ref = app.debriefActive >= 0 ? deb.items[static_cast<std::size_t>(app.debriefActive)].t : app.replayT;
        auto nav = r.cells(28, 3);
        if (button(nav[0], "< Prev fault") || (!typing() && IsKeyPressed(KEY_P))) jumpTo(deb.prevFault(ref));
        if (button(nav[1], "Next fault >") || (!typing() && IsKeyPressed(KEY_N))) jumpTo(deb.nextFault(ref));
        GuiCheckBox({nav[2].x + 4, nav[2].y + 6, 16, 16}, "Stop at faults", &app.stopAtFaults);
        T(r.x, r.y, 13.5f, deb.criticalCount ? kBad : kDim, "%d faults (%d critical)   %d notes   %s", deb.faultCount, deb.criticalCount, deb.noteCount,
          p->done() ? "" : "(re-simulating)");
        r.y += 19;
        std::vector<std::string> dl;
        int noteNo = 0;
        for (auto& it : deb.items) {
            std::string no = it.isFault() ? "#" + std::to_string(it.number) : it.isNote() ? "N" + std::to_string(++noteNo) : "-";
            std::string text = it.isFault() || it.kind == DebriefItem::Kind::Advisory ? it.text : (it.kind == DebriefItem::Kind::StationNote ? "(live) " : "") + it.text;
            if (it.hasAudio) text = "[voice " + std::to_string(static_cast<int>(it.audioSeconds + 0.5)) + " s] " + text;
            dl.push_back(no + "  " + mmss(it.t) + "  " + text + (it.kind == DebriefItem::Kind::Critical ? "  CRITICAL" : ""));
        }
        std::vector<const char*> dp; for (auto& l : dl) dp.push_back(l.c_str());
        int prev = app.debriefActive, fo = -1;
        GuiListViewEx(r.row(176), dp.data(), static_cast<int>(dp.size()), &app.debriefScroll, &app.debriefActive, &fo);
        if (app.debriefActive != prev && app.debriefActive >= 0) jumpTo(app.debriefActive);
        const DebriefItem* selItem = app.debriefActive >= 0 && app.debriefActive < static_cast<int>(deb.items.size()) ? &deb.items[static_cast<std::size_t>(app.debriefActive)] : nullptr;
        if (srec) {
            std::string sid = srec->id;
            auto row = r.row(28);
            field({row.x, row.y, row.width - 112, 28}, app.debriefText);
            if (button({row.x + row.width - 106, row.y, 106, 28}, ("Add at " + mmss(app.replayT)).c_str(), {60, 50, 120, 255})) {
                std::string e;
                if (app.db.addDebriefNote(sid, app.replayT, app.debriefText.str(), "", &e).empty()) app.say("Note not added: " + e, kBad);
                else { app.debriefText.set(""); app.say("Debrief note added at " + mmss(app.replayT), kGood); }
            }
            auto vr = r.cells(28, 3);
            if (app.voice.recording()) {
                if (button(vr[0], TextFormat("Stop + save %.0fs", app.voice.seconds()), {150, 30, 30, 255})) saveVoiceNote(app, sid);
                else {
                    float lv = std::clamp(app.voice.level() * 3.f, 0.f, 1.f);
                    DrawRectangle(static_cast<int>(vr[1].x), static_cast<int>(vr[1].y + 10), static_cast<int>(vr[1].width), 8, {50, 55, 66, 255});
                    DrawRectangle(static_cast<int>(vr[1].x), static_cast<int>(vr[1].y + 10), static_cast<int>(vr[1].width * lv), 8, lv > 0.9f ? kBad : kGood);
                    if (static_cast<int>(GetTime() * 2) % 2) DrawCircle(static_cast<int>(vr[2].x + 10), static_cast<int>(vr[2].y + 14), 6, kBad);
                    T(vr[2].x + 22, vr[2].y + 6, 13.5f, kBad, "REC at %s", mmss(app.voiceAt).c_str());
                }
            } else {
                if (button(vr[0], "Record voice")) {
                    std::string e;
                    app.voiceAt = app.replayT; app.playing = false;
                    if (!app.voice.start(&e)) app.say("Cannot record: " + e, kBad);
                    else app.say("Recording a voice note at " + mmss(app.voiceAt) + ": speak, then press Stop + save", kAccent);
                }
                bool canPlay = selItem && selItem->hasAudio;
                bool playingNow = app.haveNoteSound && IsSoundPlaying(app.noteSound);
                if (button(vr[1], playingNow ? "Stop playing" : "Play voice", canPlay || playingNow ? Color{40, 80, 130, 255} : BLANK)) {
                    if (playingNow) StopSound(app.noteSound);
                    else if (canPlay) playVoiceNote(app, sid, selItem->noteId);
                    else app.say("Pick a [voice] note in the list first", kWarn);
                }
                bool canDel = selItem && selItem->kind == DebriefItem::Kind::DebriefNote;
                if (button(vr[2], "Delete note", canDel ? Color{110, 40, 40, 255} : BLANK)) {
                    std::string e;
                    if (!canDel) app.say("Pick a debrief note in the list first (live notes stay with the session)", kWarn);
                    else if (!app.db.removeDebriefNote(sid, selItem->noteId, &e)) app.say("Not removed: " + e, kBad);
                    else { app.debriefActive = -1; app.say("Debrief note removed", kWarn); }
                }
            }
        } else {
            T(r.x, r.y, 13.5f, kDim, "Notes need a saved session: save the run, then open it"); r.y += 18;
            T(r.x, r.y, 13.5f, kDim, "from SAVED SESSIONS to add debrief notes."); r.y += 22;
        }
        if (button(r.row(28), p->done() ? "Export debrief PDF" : "Export debrief PDF (wait: re-simulating)") && p->done()) {
            SessionRecord tmp = srec ? *srec : SessionRecord::fromReport(p->report(), p->recording());
            Debrief full = buildDebrief(events, tmp.notes, tmp.debrief, &p->samples());
            std::error_code ec; fs::create_directories(app.exportDir, ec);
            std::string name = tmp.id.empty() ? "unsaved_run" : tmp.id;
            for (auto& ch : name) if (!std::isalnum(static_cast<unsigned char>(ch)) && ch != '-' && ch != '_') ch = '-';
            std::string path = (fs::path(app.exportDir) / ("debrief_" + name + "_" + fileStamp() + ".pdf")).string();
            if (exportDebriefPdf(tmp, full, p->samples(), app.db.findTrainee(tmp.traineeId), path)) app.say("Wrote " + path, kGood);
            else app.say("Cannot write " + path, kBad);
        }
    } else { T(r.x, r.y, 14, kDim, "Open a session to debrief it."); r.y += 22; }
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
    std::map<std::string, int> toSign;
    if (app.db.can(Perm::SignOffSessions)) for (auto* s : app.db.awaitingSignoff()) ++toSign[s->traineeId];
    std::vector<std::string> labels;
    for (auto* t : list) labels.push_back(t->displayName() + (t->active ? "" : "  [inactive]") + (toSign.count(t->id) ? "  [" + std::to_string(toSign[t->id]) + " to sign]" : ""));
    std::vector<const char*> lp; for (auto& l : labels) lp.push_back(l.c_str());
    int prev = app.tActive, focus = -1;
    for (std::size_t i = 0; i < list.size(); ++i) if (list[i]->id == app.selectedTrainee) app.tActive = static_cast<int>(i);
    prev = app.tActive;
    GuiListViewEx(c.row(static_cast<float>(H) - 34 - c.y - 80), lp.data(), static_cast<int>(lp.size()), &app.tScroll, &app.tActive, &focus);
    if (app.tActive != prev && app.tActive >= 0 && app.tActive < static_cast<int>(list.size())) loadTraineeForm(app, list[static_cast<std::size_t>(app.tActive)]);
    if (button(c.row(32), "New trainee", {40, 80, 130, 255})) { loadTraineeForm(app, nullptr); app.tActive = -1; }
    T(c.x, c.y, 13, kDim, "%zu trainees, %zu sessions on record", app.db.trainees().size(), app.db.sessions().size());
    if (!toSign.empty()) { int n = 0; for (auto& kv : toSign) n += kv.second; T(c.x, c.y + 17, 13, kWarn, "%d passed session(s) awaiting your sign-off", n); }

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
        bool lockLevel = !app.db.can(Perm::PromoteTrainees);   // levels move by chief instructor sign-off
        if (lockLevel) GuiDisable();
        GuiToggleGroup({r.x + 120, r.y, (r.width - 120) / 4 - 2, 30}, "basic;intermed.;advanced;protected", &app.fLevel);
        if (lockLevel) GuiEnable();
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
    TraineeProgress sp = app.db.syllabusProgress(app.selectedTrainee);
    if (app.db.can(Perm::SignOffSessions)) {   // one comment box for session sign-off, level sign-off and overrides
        auto row = r.row(26);
        T(row.x, row.y + 5, 14, kDim, "Sign-off comment / override reason");
        field({row.x + 250, row.y, row.width - 250, 26}, app.signComment);
    }
    if (!sp.levels.empty()) {
        sectionTitle(r, ("SYLLABUS: " + sp.syllabusTitle).c_str());
        bool canOverride = app.db.can(Perm::OverrideSyllabus), canPromote = app.db.can(Perm::PromoteTrainees);
        for (std::size_t li = 0; li < sp.levels.size(); ++li) {
            const LevelStatus& L = sp.levels[li];
            std::string st = L.credited ? "credited on entry" : L.signedOff ? "signed off by " + L.signedOffBy + " " + L.signedOffAt.substr(0, 10)
                           : sp.readyForLevelSignoff(static_cast<int>(li)) ? "all lessons complete: ready for level sign-off" : L.unlocked ? "in progress" : "locked";
            T(r.x, r.y, 15, L.complete() ? kGood : L.unlocked ? kAccent : kDim, "%s", L.title.c_str());
            T(r.x + 130, r.y + 1, 14, L.complete() ? kGood : sp.readyForLevelSignoff(static_cast<int>(li)) ? kWarn : kDim, "%s", clip(st, 14, r.w - 330).c_str());
            if (sp.readyForLevelSignoff(static_cast<int>(li)) && canPromote &&
                button({r.x + r.w - 190, r.y - 3, 190, 24}, "Sign off level", {40, 110, 60, 255})) {
                std::string e;
                if (app.db.signOffLevel(app.selectedTrainee, L.id, app.signComment.str(), &e)) {
                    app.signComment.set("");
                    const Trainee* t = app.db.findTrainee(app.selectedTrainee);
                    app.say("Level " + L.title + " signed off; trainee now at " + (t ? t->level : std::string("?")), kGood);
                    loadTraineeForm(app, t);
                    return;
                } else app.say("Not signed off: " + e, kBad);
            }
            r.y += 24;
            for (auto& l : L.lessons) {
                Color sc = l.state == LessonState::Complete ? kGood : l.state == LessonState::AwaitingSignoff ? kWarn : l.state == LessonState::Locked ? kDim : kText;
                if (l.state == LessonState::Complete) DrawRectangle(static_cast<int>(r.x - 4), static_cast<int>(r.y - 2), static_cast<int>(r.w + 4), 21, {30, 60, 40, 255});
                T(r.x + 14, r.y, 14, sc, "%s", clip(l.title + (l.optional ? " (optional)" : ""), 14, r.w * 0.5f - 30).c_str());
                std::string state = std::string(lessonStateName(l.state)) + (l.overridden ? " (override)" : "");
                T(r.x + r.w * 0.5f, r.y, 14, sc, "%s", state.c_str());
                T(r.x + r.w * 0.72f, r.y, 14, kDim, "%d/%d%s  best %.0f", l.approved, l.needed, l.qualifying > l.approved ? "+" : "", l.bestScore);
                bool hover = CheckCollisionPointRec(GetMousePosition(), {r.x, r.y - 2, r.w, 20});
                if (l.state == LessonState::Locked && canOverride && hover && button({r.x + r.w - 70, r.y - 2, 70, 20}, "Allow")) {
                    std::string e;
                    if (app.db.overrideLesson(app.selectedTrainee, l.lesson, app.signComment.str(), &e)) { app.signComment.set(""); app.say("Override recorded for " + l.title, kWarn); return; }
                    app.say("Override refused: " + e + " (type the reason in the sign-off comment box)", kBad);
                }
                if (CheckCollisionPointRec(GetMousePosition(), {r.x, r.y - 2, r.w, 20}) && !l.reason.empty()) T(r.x + r.w * 0.5f, r.y - 15, 12, kText, "%s", clip(l.reason, 12, r.w * 0.5f).c_str());
                r.y += 21;
            }
            r.y += 4;
        }
    } else {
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
    }
    sectionTitle(r, "SESSION HISTORY");
    auto hist = app.db.sessionsFor(app.selectedTrainee);
    std::vector<std::string> hl;
    for (auto* s : hist) {
        char b[300];
        std::string so = s->signoff == "approved" ? "  signed" : s->signoff == "rejected" ? "  REJECTED" : (s->passed && s->finished ? "  to sign" : "");
        std::snprintf(b, sizeof b, "%s  %-24s  %5.1f  %s%s  %s%s", s->startedAt.substr(0, 16).c_str(), s->lesson.c_str(), s->score, s->passed ? "PASS" : "FAIL",
                      so.c_str(), s->verified < 0 ? "" : s->verified ? "verified" : "MISMATCH", s->instructor.empty() ? "" : ("  " + s->instructor).c_str());
        hl.push_back(b);
    }
    std::vector<const char*> hp; for (auto& l : hl) hp.push_back(l.c_str());
    int fo = -1;
    GuiListViewEx(r.row(sp.levels.empty() ? 190.f : 130.f), hp.data(), static_cast<int>(hp.size()), &app.hScroll, &app.hActive, &fo);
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
        {   // chief instructor sign-off
            auto row = r.row(26);
            if (!s->signoff.empty())
                T(row.x, row.y + 4, 14, s->signoff == "approved" ? kGood : kBad, "%s", clip((s->signoff == "approved" ? "Approved by " : "REJECTED by ") + s->signoffName + " " +
                  s->signoffAt.substr(0, 16) + (s->signoffComment.empty() ? "" : ": " + s->signoffComment), 14, row.width).c_str());
            else if (app.db.can(Perm::SignOffSessions)) {
                const UserAccount* me = app.db.currentUser();
                bool own = me && s->instructorId == me->username;
                T(row.x, row.y + 5, 14, kWarn, "Awaiting sign-off (comment box above)");
                if (own) T(row.x + row.width - 214, row.y + 5, 13, kDim, "your own session: another chief signs");
                else {
                    std::string sid = s->id;
                    if (button({row.x + row.width - 214, row.y, 104, 26}, "Approve", {40, 110, 60, 255})) {
                        std::string e;
                        if (app.db.signOffSession(sid, true, app.signComment.str(), &e)) { app.signComment.set(""); app.say("Approved " + sid, kGood); }
                        else app.say("Not signed: " + e, kBad);
                        return;
                    }
                    if (button({row.x + row.width - 104, row.y, 104, 26}, "Reject", {140, 30, 30, 255})) {
                        std::string e;
                        if (app.db.signOffSession(sid, false, app.signComment.str(), &e)) { app.signComment.set(""); app.say("Rejected " + sid, kWarn); }
                        else app.say("Not rejected: " + e, kBad);
                        return;
                    }
                }
            } else T(row.x, row.y + 4, 14, kDim, "%s", s->passed && s->finished ? "Awaiting chief instructor sign-off" : "Not signed off");
        }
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

// ----------------------------------------------------------------------------- log-in and accounts

static void afterLogin(App& app) {
    const UserAccount* me = app.db.currentUser();
    app.instructor.set(me ? me->displayName() : "");
    app.loginPw.v.clear(); app.setupPw2.v.clear(); app.loginMsg.clear();
    if (gPwFocus) { gPwFocus->focus = false; gPwFocus = nullptr; }
    loadTraineeForm(app, app.selectedTrainee.empty() ? nullptr : app.db.findTrainee(app.selectedTrainee));
    if (me) app.say("Logged in as " + me->displayName() + " (" + roleTitle(me->role) + ")", kGood);
}

// ----------------------------------------------------------------------------- reports: dashboards and course reports

static const Color kSeries = {51, 140, 237, 255}, kSeries2 = {231, 102, 36, 255}, kGrid = {44, 48, 58, 255};

static void statTile(Rectangle r, const std::string& value, const std::string& label, Color vc = kText) {
    DrawRectangleRec(r, {28, 31, 38, 255});
    DrawRectangleLinesEx(r, 1, {60, 66, 80, 255});
    T(r.x + 10, r.y + 6, 24, vc, "%s", value.c_str());
    T(r.x + 10, r.y + r.height - 20, 13, kDim, "%s", clip(label, 13, r.width - 16).c_str());
}

static void tileRow(Col& c, const std::vector<std::tuple<std::string, std::string, Color>>& t) {
    auto cells = c.cells(58, static_cast<int>(t.size()));
    for (std::size_t i = 0; i < t.size(); ++i) statTile(cells[i], std::get<0>(t[i]), std::get<1>(t[i]), std::get<2>(t[i]));
}

static std::string ddmm(const std::string& ymd) { return ymd.size() >= 10 ? ymd.substr(8, 2) + "/" + ymd.substr(5, 2) : ymd; }

// Line chart, values 0..vmax (negative = no data), optional dashed reference line, pass/fail markers.
static void uiLineChart(Rectangle r, const char* title, const std::vector<double>& v, const std::vector<std::string>& xl, double vmax,
                        double ref, const std::vector<int>& passFail = {}) {
    chartFrame(r, title);
    Rectangle p{r.x + 34, r.y + 34, r.width - 46, r.height - 58};
    for (int i = 0; i <= 4; ++i) T(r.x + 4, p.y + p.height - p.height * i / 4.f - 7, 12, kDim, "%.0f", vmax * i / 4.0);
    if (v.empty()) { T(p.x + 10, p.y + p.height / 2 - 8, 15, kDim, "No sessions in this period"); return; }
    auto X = [&](std::size_t i) { return v.size() == 1 ? p.x + p.width / 2 : p.x + p.width * static_cast<float>(i) / static_cast<float>(v.size() - 1); };
    auto Y = [&](double val) { return p.y + p.height - p.height * static_cast<float>(std::clamp(val / vmax, 0.0, 1.0)); };
    if (ref > 0) {
        for (float sx = p.x; sx < p.x + p.width; sx += 10) DrawLineEx({sx, Y(ref)}, {std::min(sx + 5, p.x + p.width), Y(ref)}, 1.f, kDim);
        T(p.x + p.width - 90, Y(ref) + 4, 12, kDim, "pass mark %.0f", ref);
    }
    for (std::size_t i = 1; i < v.size(); ++i)
        if (v[i - 1] >= 0 && v[i] >= 0) DrawLineEx({X(i - 1), Y(v[i - 1])}, {X(i), Y(v[i])}, 2.f, kSeries);
    for (std::size_t i = 0; i < v.size(); ++i) {
        if (v[i] < 0) continue;
        Color c = passFail.empty() ? kSeries : passFail[i] ? kGood : kBad;
        DrawCircleV({X(i), Y(v[i])}, 5.f, {28, 31, 38, 255});
        DrawCircleV({X(i), Y(v[i])}, 4.f, c);
    }
    // hover: value of the nearest point
    Vector2 m = GetMousePosition();
    if (CheckCollisionPointRec(m, p)) {
        std::size_t best = 0; float bd = 1e9f;
        for (std::size_t i = 0; i < v.size(); ++i) if (v[i] >= 0 && std::fabs(X(i) - m.x) < bd) { bd = std::fabs(X(i) - m.x); best = i; }
        if (bd < 1e8f) {
            DrawLineEx({X(best), p.y}, {X(best), p.y + p.height}, 1.f, {90, 98, 114, 255});
            std::string tip = (best < xl.size() ? xl[best] + "  " : std::string()) + TextFormat("%.1f", v[best]);
            float tw = TW(tip, 14) + 12, tx = std::min(X(best) + 8, r.x + r.width - tw - 4);
            DrawRectangleRec({tx, p.y + 2, tw, 22}, {18, 20, 25, 235});
            T(tx + 6, p.y + 5, 14, kText, "%s", tip.c_str());
        }
    }
    std::size_t step = std::max<std::size_t>(1, (xl.size() + 6) / 7);
    for (std::size_t i = 0; i < xl.size(); i += step) T(X(i) - TW(xl[i], 12) / 2, p.y + p.height + 6, 12, kDim, "%s", xl[i].c_str());
}

static void uiBarChart(Rectangle r, const char* title, const std::vector<double>& v, const std::vector<std::string>& xl) {
    chartFrame(r, title);
    Rectangle p{r.x + 34, r.y + 34, r.width - 46, r.height - 58};
    double vmax = 0; for (double a : v) vmax = std::max(vmax, a);
    double nice = vmax <= 1 ? 1 : vmax <= 2 ? 2 : vmax <= 5 ? 5 : vmax <= 10 ? 10 : std::ceil(vmax / 10) * 10;
    for (int i = 0; i <= 4; ++i) T(r.x + 4, p.y + p.height - p.height * i / 4.f - 7, 12, kDim, nice < 4 ? "%.1f" : "%.0f", nice * i / 4.0);
    if (v.empty()) return;
    float bw = p.width / static_cast<float>(v.size()), gap = std::min(6.f, bw * 0.25f);
    Vector2 m = GetMousePosition();
    for (std::size_t i = 0; i < v.size(); ++i) {
        float bh = p.height * static_cast<float>(v[i] / nice);
        Rectangle b{p.x + i * bw + gap / 2, p.y + p.height - bh, bw - gap, bh};
        if (bh > 0) DrawRectangleRounded(b, 0.15f, 4, kSeries2);
        if (CheckCollisionPointRec(m, {p.x + i * bw, p.y, bw, p.height})) {
            std::string tip = (i < xl.size() ? xl[i] + "  " : std::string()) + TextFormat("%.2f", v[i]);
            float tw = TW(tip, 14) + 12, tx = std::min(p.x + i * bw + bw, r.x + r.width - tw - 4);
            DrawRectangleRec({tx, p.y + 2, tw, 22}, {18, 20, 25, 235});
            T(tx + 6, p.y + 5, 14, kText, "%s", tip.c_str());
        }
    }
    std::size_t step = std::max<std::size_t>(1, (xl.size() + 6) / 7);
    for (std::size_t i = 0; i < xl.size(); i += step) T(p.x + i * bw + bw / 2 - TW(xl[i], 12) / 2, p.y + p.height + 6, 12, kDim, "%s", xl[i].c_str());
}

static void uiFaultBars(Rectangle r, const std::vector<FaultCount>& f, const char* title) {
    chartFrame(r, title);
    std::size_t n = std::min<std::size_t>(f.size(), static_cast<std::size_t>(std::max(1.f, (r.height - 30) / 24)));
    if (f.empty()) { T(r.x + 10, r.y + 34, 15, kDim, "No faults recorded"); return; }
    float labelW = std::min(190.f, r.width * 0.42f), y = r.y + 28, maxV = static_cast<float>(f[0].count);
    for (std::size_t i = 0; i < n; ++i) {
        T(r.x + 8, y + 2, 14, kText, "%s", clip(f[i].label, 14, labelW - 12).c_str());
        float bw = (r.width - labelW - 80) * f[i].count / maxV;
        DrawRectangleRounded({r.x + labelW, y + 3, std::max(2.f, bw), 14}, 0.3f, 4, kSeries2);
        T(r.x + labelW + bw + 6, y + 2, 13, kDim, "%d%s", f[i].count, f[i].critical ? TextFormat("  (%d crit.)", f[i].critical) : "");
        y += 24;
    }
}

static ReportFilter reportFilter(App& app) {
    ReportFilter f;
    f.from = app.repFrom.str(); f.to = app.repTo.str(); f.includeInactive = app.repInactive;
    if (app.repMode == 1 && app.repCourse > 0 && app.repCourse <= static_cast<int>(app.repCourses.size()))
        f.course = app.repCourses[static_cast<std::size_t>(app.repCourse - 1)].first;
    return f;
}

static std::string exportBase(App& app, const std::string& name) {
    std::error_code ec;
    fs::create_directories(app.exportDir, ec);
    std::string s = name;
    for (auto& ch : s) if (!std::isalnum(static_cast<unsigned char>(ch)) && ch != '-' && ch != '_') ch = '-';
    return (fs::path(app.exportDir) / (s + "_" + fileStamp())).string();
}

static void drawDashboard(App& app, Col r, int H) {
    ReportFilter f = reportFilter(app);
    std::string key = app.repTrainee + "|" + f.from + "|" + f.to + "|" + std::to_string(app.db.sessions().size()) + "|" + std::to_string(app.db.testAttempts().size());
    double now = GetTime();
    if (key != app.dashKey || now - app.dashAt > 3) { app.dash = buildTraineeDashboard(app.db, app.repTrainee, f); app.dashKey = key; app.dashAt = now; }
    const TraineeDashboard& d = app.dash;
    T(r.x, r.y, 22, kText, "%s", d.name.c_str());
    T(r.x, r.y + 28, 15, kDim, "Course %s   unit %s   level %s%s", d.course.empty() ? "-" : d.course.c_str(), d.unit.empty() ? "-" : d.unit.c_str(),
      d.level.c_str(), d.firstDate.empty() ? "" : TextFormat("   sessions %s to %s", d.firstDate.c_str(), d.lastDate.c_str()));
    {
        auto b = Rectangle{r.x + r.w - 380, r.y, 185, 30};
        if (button(b, "Progress report (PDF)")) {
            std::string p = exportBase(app, d.traineeId + "_progress") + ".pdf";
            bool ok = exportDashboardPdf(app.db, d, p);
            app.say(ok ? "Wrote " + p : "Export failed", ok ? kGood : kBad);
        }
        if (button({b.x + 195, b.y, 185, 30}, "Open trainee record")) { loadTraineeForm(app, app.db.findTrainee(d.traineeId)); app.view = 2; }
    }
    r.y += 54;
    Color tc = d.trendWord == "improving" ? kGood : d.trendWord == "declining" ? kBad : kText;
    tileRow(r, {{std::to_string(d.sessions), "assessed sessions", kText},
                {TextFormat("%.0f%%", d.passRate * 100), TextFormat("passed (%d)", d.passes), kText},
                {TextFormat("%.1f", d.averageScore), "average score", kText},
                {TextFormat("%.1f", d.recentAverage), "average, last 5", kText},
                {d.trendWord.empty() ? std::string("-") : TextFormat("%+.1f", d.trend), d.trendWord.empty() ? "trend (needs 3 sessions)" : "per session: " + d.trendWord, tc},
                {TextFormat("%.0f%%", d.syllabusPercent), TextFormat("syllabus (%d of %d)", d.lessonsComplete, d.lessonsRequired), kText}});
    float ch = std::max(220.f, (static_cast<float>(H) - r.y - 34) * 0.55f);
    std::vector<double> v; std::vector<std::string> xl; std::vector<int> pf;
    for (auto& s : d.scores) { v.push_back(s.score); xl.push_back(ddmm(s.date)); pf.push_back(s.passed); }
    double pm = d.scores.empty() ? 70 : d.scores.back().passMark;
    float cw = r.w * 0.62f;
    uiLineChart({r.x, r.y, cw - 6, ch}, "SCORE PER SESSION  (green pass, red fail)", v, xl, 100, pm, pf);
    uiFaultBars({r.x + cw + 4, r.y, r.w - cw - 4, ch}, d.faults, "MOST COMMON FAULTS");
    r.y += ch + 10;
    float half = r.w / 2 - 5;
    Col a{r.x, r.y, half}, b{r.x + half + 10, r.y, half};
    sectionTitle(a, "NEEDS ATTENTION");
    if (d.flags.empty()) T(a.x, a.y, 15, kGood, "Nothing flagged");
    for (auto& fl : d.flags) { T(a.x, a.y, 15, kWarn, "!  %s", clip(fl, 15, a.w - 20).c_str()); a.y += 22; }
    sectionTitle(b, d.syllabusTitle.empty() ? "SYLLABUS" : ("SYLLABUS: " + d.syllabusTitle).c_str());
    if (d.syllabusTitle.empty()) T(b.x, b.y, 15, kDim, "No syllabus applies to this trainee");
    else {
        Rectangle bar{b.x, b.y, b.w, 18};
        DrawRectangleRec(bar, {28, 31, 38, 255});
        DrawRectangleRec({bar.x, bar.y, bar.width * static_cast<float>(d.syllabusPercent / 100.0), bar.height}, kSeries);
        DrawRectangleLinesEx(bar, 1, {70, 78, 94, 255});
        b.y += 26;
        T(b.x, b.y, 15, kText, "%d of %d required lessons complete; now at %s", d.lessonsComplete, d.lessonsRequired, d.currentLevel.c_str());
        b.y += 22;
        if (d.awaitingSignoff) T(b.x, b.y, 15, kWarn, "%d lesson(s) awaiting chief instructor sign-off", d.awaitingSignoff);
        b.y += 22;
        T(b.x, b.y, 14, kDim, "%.1f h and %.1f km in the simulator, %d critical errors, %d fault events", d.hours, d.km, d.criticalErrors, d.faultEvents);
        b.y += 22;
    }
    sectionTitle(b, "DRIVING TESTS");
    if (d.tests.empty()) { T(b.x, b.y, 15, kDim, "No driving test taken"); b.y += 22; }
    for (std::size_t i = 0; i < d.tests.size() && i < 3; ++i) {
        const TestLine& tl = d.tests[i];
        Color col = tl.status == "passed" ? kGood : tl.status == "failed" ? kBad : kWarn;
        T(b.x, b.y, 15, col, "%s", clip(ddmm(tl.date) + "  " + tl.title + ": " + tl.summary, 15, b.w - 110).c_str());
        if (button({b.x + b.w - 100, b.y - 4, 100, 24}, "Result PDF")) {
            std::string p = exportBase(app, d.traineeId + "_" + tl.testId) + ".pdf";
            bool ok = app.db.exportTestPdf(tl.attemptId, p);
            app.say(ok ? "Wrote " + p : "Export failed", ok ? kGood : kBad);
        }
        b.y += 26;
    }
}

static void drawCourse(App& app, Col r, int H) {
    ReportFilter f = reportFilter(app);
    std::string key = f.describe() + "|" + std::to_string(app.db.sessions().size()) + "|" + std::to_string(app.db.trainees().size());
    double now = GetTime();
    if (key != app.courseKey || now - app.courseAt > 3) { app.course = buildCourseReport(app.db, f); app.courseKey = key; app.courseAt = now; }
    const CourseReport& c = app.course;
    T(r.x, r.y, 22, kText, "%s", f.course.empty() ? "All courses" : ("Course " + f.course).c_str());
    T(r.x, r.y + 28, 15, kDim, "%s", f.describe().c_str());
    r.y += 54;
    tileRow(r, {{std::to_string(c.trainees), TextFormat("trainees (%d active)", c.activeTrainees), kText},
                {std::to_string(c.sessions), "assessed sessions", kText},
                {TextFormat("%.0f%%", c.passRate * 100), "sessions passed", kText},
                {TextFormat("%.1f", c.averageScore), "average score", kText},
                {std::to_string(c.criticalErrors), "critical errors", c.criticalErrors ? kWarn : kText},
                {std::to_string(c.needingAttention()), "need attention", c.needingAttention() ? kWarn : kGood}});
    float ch = 200;
    std::vector<double> avg, pr, fps; std::vector<std::string> xl;
    for (auto& w : c.weeks) {
        avg.push_back(w.sessions ? w.averageScore : -1);
        pr.push_back(w.sessions ? 100.0 * w.passes / w.sessions : -1);
        fps.push_back(w.sessions ? static_cast<double>(w.faults) / w.sessions : 0);
        xl.push_back(ddmm(w.weekStart));
    }
    float cw = (r.w - 30) / 4;
    uiLineChart({r.x, r.y, cw, ch}, "AVERAGE SCORE BY WEEK", avg, xl, 100, 70);
    uiLineChart({r.x + cw + 10, r.y, cw, ch}, "SESSIONS PASSED BY WEEK (%)", pr, xl, 100, 0);
    uiBarChart({r.x + 2 * (cw + 10), r.y, cw, ch}, "FAULTS PER SESSION BY WEEK", fps, xl);
    uiFaultBars({r.x + 3 * (cw + 10), r.y, cw, ch}, c.faults, "MOST COMMON FAULTS");
    r.y += ch + 10;

    // trainee table: click a row to open that trainee's dashboard
    sectionTitle(r, "TRAINEES  (click a row for the dashboard)");
    struct ColDef { const char* h; float w; };
    const ColDef cols[] = {{"Trainee", 0.25f}, {"Level", 0.09f}, {"Sess.", 0.05f}, {"Passed", 0.06f}, {"Avg", 0.05f}, {"Trend", 0.08f},
                           {"Syllabus", 0.07f}, {"Top fault", 0.13f}, {"Needs attention", 0.22f}};
    float x = r.x;
    for (auto& cd : cols) { T(x + 4, r.y, 14, kDim, "%s", cd.h); x += cd.w * r.w; }
    r.y += 22;
    float rowH = 24, top = r.y, bottom = static_cast<float>(H) - 34;
    int visible = std::max(1, static_cast<int>((bottom - top) / rowH));
    Rectangle area{r.x, top, r.w, bottom - top};
    if (CheckCollisionPointRec(GetMousePosition(), area)) app.rpScroll -= static_cast<int>(GetMouseWheelMove() * 3);
    app.rpScroll = std::clamp(app.rpScroll, 0, std::max(0, static_cast<int>(c.people.size()) - visible));
    for (int i = app.rpScroll; i < static_cast<int>(c.people.size()) && i < app.rpScroll + visible; ++i) {
        const TraineeDashboard& p = c.people[static_cast<std::size_t>(i)];
        Rectangle row{r.x, r.y, r.w, rowH - 2};
        bool hov = CheckCollisionPointRec(GetMousePosition(), row);
        DrawRectangleRec(row, hov ? Color{50, 58, 74, 255} : (i % 2 ? Color{33, 37, 45, 255} : Color{37, 41, 50, 255}));
        if (hov && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { app.repTrainee = p.traineeId; app.repMode = 0; }
        std::string flags;
        for (auto& fl : p.flags) flags += (flags.empty() ? "" : "; ") + fl;
        std::string cells[] = {p.name + (p.active ? "" : " [inactive]"), p.level, std::to_string(p.sessions), TextFormat("%.0f%%", p.passRate * 100),
                               TextFormat("%.1f", p.averageScore), p.trendWord.empty() ? "-" : p.trendWord, TextFormat("%.0f%%", p.syllabusPercent),
                               p.faults.empty() ? "-" : p.faults[0].label, flags.empty() ? "-" : flags};
        x = r.x;
        for (int k = 0; k < 9; ++k) {
            Color col = k == 8 && !flags.empty() ? kWarn : k == 5 && p.trendWord == "declining" ? kBad : k == 5 && p.trendWord == "improving" ? kGood : kText;
            T(x + 4, r.y + 4, 14, col, "%s", clip(cells[k], 14, cols[k].w * r.w - 8).c_str());
            x += cols[k].w * r.w;
        }
        r.y += rowH;
    }
    if (c.people.empty()) T(r.x + 4, r.y + 4, 15, kDim, "No trainees match this filter.");
}

static void drawReports(App& app, int W, int H) {
    const float LW = 320;
    DrawRectangle(0, 48, static_cast<int>(LW), H - 74, kPanel);
    Col c{12, 54, LW - 24};
    sectionTitle(c, "REPORTS");
    bool canCourse = app.db.can(Perm::CourseReports);
    {
        int prevSize = GuiGetStyle(DEFAULT, TEXT_SIZE);
        GuiSetStyle(DEFAULT, TEXT_SIZE, 15);
        int m = app.repMode;
        GuiToggleGroup({c.x, c.y, (c.w - 2) / 2, 30}, "Trainee;Course", &m);
        app.repMode = m;
        GuiSetStyle(DEFAULT, TEXT_SIZE, prevSize);
        c.y += 36;
    }
    auto dateRow = [&](const char* label, Field& fld) {
        auto r = c.row(28);
        T(r.x, r.y + 5, 15, kDim, "%s", label);
        field({r.x + 60, r.y, r.width - 60, 28}, fld);
    };
    dateRow("From", app.repFrom);
    dateRow("To", app.repTo);
    T(c.x, c.y, 13, kDim, "Dates YYYY-MM-DD; leave empty for all sessions"); c.y += 20;
    {
        auto cells = c.cells(26, 3);
        auto setRange = [&](int days) {
            std::time_t t = std::time(nullptr) - static_cast<std::time_t>(days) * 86400;
            char b[16]; std::strftime(b, sizeof b, "%Y-%m-%d", std::localtime(&t));
            app.repFrom.set(days ? b : ""); app.repTo.set("");
        };
        if (button(cells[0], "Last 7 days")) setRange(7);
        if (button(cells[1], "Last 30 days")) setRange(30);
        if (button(cells[2], "All")) setRange(0);
    }
    check({c.x, c.y, 220, 24}, "Include inactive trainees", app.repInactive); c.y += 30;

    float rx = LW + 12;
    Col r{rx, 58, static_cast<float>(W) - rx - 12};
    if (app.repMode == 0) {
        sectionTitle(c, "TRAINEE");
        std::vector<const Trainee*> list;
        for (auto& t : app.db.trainees()) if (t.active || app.repInactive) list.push_back(&t);
        std::vector<std::string> labels; std::vector<const char*> lp;
        int sel = -1;
        for (std::size_t i = 0; i < list.size(); ++i) { labels.push_back(list[i]->displayName()); if (list[i]->id == app.repTrainee) sel = static_cast<int>(i); }
        for (auto& l : labels) lp.push_back(l.c_str());
        int prev = sel, focus = -1;
        GuiListViewEx(c.row(static_cast<float>(H) - 34 - c.y), lp.data(), static_cast<int>(lp.size()), &app.rtScroll, &sel, &focus);
        if (sel != prev && sel >= 0 && sel < static_cast<int>(list.size())) app.repTrainee = list[static_cast<std::size_t>(sel)]->id;
        if (app.repTrainee.empty() || !app.db.findTrainee(app.repTrainee)) { T(rx + 10, 70, 17, kDim, "Select a trainee to see their progress."); return; }
        drawDashboard(app, r, H);
        return;
    }
    if (!canCourse) {
        T(rx + 10, 70, 17, kWarn, "Course reports need a chief instructor or administrator account.");
        T(rx + 10, 96, 15, kDim, "Instructors can open any trainee's dashboard from the Trainee tab on the left.");
        return;
    }
    sectionTitle(c, "COURSE");
    if (GetTime() - app.repCoursesAt > 3) { app.repCourses = listCourses(app.db, app.repInactive); app.repCoursesAt = GetTime(); }
    std::vector<std::string> labels{"All courses"};
    for (auto& cs : app.repCourses) labels.push_back(cs.first + "  (" + std::to_string(cs.second) + ")");
    std::vector<const char*> lp; for (auto& l : labels) lp.push_back(l.c_str());
    int focus = -1;
    if (app.repCourse < 0 || app.repCourse >= static_cast<int>(labels.size())) app.repCourse = 0;
    GuiListViewEx(c.row(static_cast<float>(H) - 34 - c.y - 130), lp.data(), static_cast<int>(lp.size()), &app.rcScroll, &app.repCourse, &focus);
    if (app.repCourse < 0) app.repCourse = 0;
    sectionTitle(c, "EXPORT");
    {
        auto cells = c.cells(32, 2);
        std::string name = reportFilter(app).course.empty() ? "all_courses" : reportFilter(app).course;
        if (button(cells[0], "Course PDF")) {
            std::string p = exportBase(app, "course_" + name) + ".pdf";
            bool ok = exportCoursePdf(app.course, p);
            app.say(ok ? "Wrote " + p : "Export failed", ok ? kGood : kBad);
        }
        if (button(cells[1], "CSV tables")) {
            std::string base = exportBase(app, "course_" + name);
            auto files = exportCourseCsvAll(app.course, base);
            app.say(files.size() == 5 ? "Wrote " + base + "_*.csv (5 tables)" : "Export failed", files.size() == 5 ? kGood : kBad);
        }
        T(c.x, c.y, 13, kDim, "Exports go to %s", clip(app.exportDir, 13, c.w - 110).c_str());
    }
    drawCourse(app, r, H);
}

static void drawLogin(App& app, int W, int H) {
    bool setup = app.db.needsSetup();
    float pw = 520, ph = setup ? 430 : 300;
    Rectangle p{(W - pw) / 2, (H - ph) / 2, pw, ph};
    DrawRectangleRec(p, kPanel);
    DrawRectangleLinesEx(p, 1, {70, 78, 94, 255});
    Col c{p.x + 30, p.y + 24, pw - 60, 8};
    T(c.x, c.y, 24, kText, "IDS Instructor Station"); c.y += 34;
    T(c.x, c.y, 15, kDim, "%s", clip("Records: " + app.recordsWhere + (app.db.isRemote() ? " (shared server)" : ""), 15, c.w).c_str()); c.y += 30;
    auto row = [&](const char* label) { auto r = c.row(32); T(r.x, r.y + 7, 16, kDim, "%s", label); return Rectangle{r.x + 150, r.y, r.width - 150, 32}; };
    bool go = false;
    if (setup) {
        T(c.x, c.y, 16, kWarn, "No accounts yet. Create the administrator account."); c.y += 22;
        T(c.x, c.y, 14, kDim, "Administrators add instructor and chief instructor accounts."); c.y += 26;
        field(row("User name"), app.loginUser);
        field(row("Rank"), app.setupRank);
        field(row("Name"), app.setupName);
        go |= pwfield(row("Password"), app.loginPw);
        go |= pwfield(row("Repeat"), app.setupPw2);
        c.y += 6;
        if (button(c.row(36), "Create administrator and log in", {40, 110, 60, 255}) || go) {
            std::string e;
            UserAccount u; u.username = app.loginUser.str(); u.rank = app.setupRank.str(); u.name = app.setupName.str(); u.role = "admin";
            if (app.loginPw.v.size() < kMinPasswordLength) app.loginMsg = "The password needs at least " + std::to_string(kMinPasswordLength) + " characters";
            else if (app.loginPw.v != app.setupPw2.v) app.loginMsg = "The two passwords differ";
            else if (!app.db.addUser(u, Credentials::derive(app.loginPw.v), &e)) app.loginMsg = e;
            else if (!app.db.login(u.username, app.loginPw.v, &e)) app.loginMsg = e;
            else afterLogin(app);
        }
    } else {
        field(row("User name"), app.loginUser);
        go |= pwfield(row("Password"), app.loginPw);
        c.y += 8;
        if (button(c.row(38), "Log in", {40, 80, 130, 255}) || go) {
            std::string e;
            if (app.db.login(app.loginUser.str(), app.loginPw.v, &e)) afterLogin(app);
            else { app.loginMsg = e; app.loginPw.v.clear(); }
        }
    }
    if (!app.loginMsg.empty()) T(c.x, c.y + 4, 15, kBad, "%s", clip(app.loginMsg, 15, c.w).c_str());
}

static void loadUserForm(App& app, const UserAccount* u) {
    app.uNew = u == nullptr;
    app.uName.set(u ? u->username : ""); app.uRank.set(u ? u->rank : ""); app.uFullName.set(u ? u->name : "");
    app.uRole = 0; if (u) for (int i = 0; i < 3; ++i) if (u->role == kRoles[i]) app.uRole = i;
    app.uActive = u ? u->active : true; app.uPw.v.clear();
}

static void drawAccounts(App& app, int W, int H) {
    const UserAccount* me = app.db.currentUser();
    const float LW = 380, MW = 470;
    // ------------------------------------------------ left: my account
    DrawRectangle(0, 48, static_cast<int>(LW), H - 74, kPanel);
    Col c{14, 54, LW - 28, 7};
    sectionTitle(c, "MY ACCOUNT");
    if (!me) { T(c.x, c.y, 15, kDim, "Not logged in."); return; }
    T(c.x, c.y, 18, kText, "%s", me->displayName().c_str()); c.y += 26;
    T(c.x, c.y, 15, kDim, "%s, user name %s", roleTitle(me->role), me->username.c_str()); c.y += 22;
    if (!me->lastLogin.empty()) { T(c.x, c.y, 14, kDim, "Logged in %s", me->lastLogin.c_str()); c.y += 22; }
    c.y += 8;
    sectionTitle(c, "CHANGE PASSWORD");
    auto row = [&](Col& k, const char* label) { auto r = k.row(30); T(r.x, r.y + 6, 15, kDim, "%s", label); return Rectangle{r.x + 130, r.y, r.width - 130, 30}; };
    pwfield(row(c, "Current"), app.myOld);
    pwfield(row(c, "New"), app.myNew);
    pwfield(row(c, "Repeat new"), app.myNew2);
    if (button(c.row(32), "Change my password")) {
        std::string e;
        if (app.myNew.v.size() < kMinPasswordLength) app.say("A password needs at least " + std::to_string(kMinPasswordLength) + " characters", kBad);
        else if (app.myNew.v != app.myNew2.v) app.say("The new passwords differ", kBad);
        else if (app.db.setPassword(me->username, Credentials::derive(app.myNew.v), app.myOld.v, &e)) { app.say("Password changed", kGood); app.myOld.v.clear(); app.myNew.v.clear(); app.myNew2.v.clear(); }
        else app.say("Not changed: " + e, kBad);
    }
    c.y += 10;
    sectionTitle(c, "ROLES");
    const char* roleText[] = {"Instructor: runs lessons and faults, saves sessions and remarks, adds trainees.",
                              "Chief instructor: also signs sessions off (never their own), signs levels off, overrides prerequisites, reads the audit log.",
                              "Administrator: also adds accounts, changes roles, disables accounts and resets passwords."};
    for (auto* t : roleText) {
        std::string line, word, all = t; std::size_t i = 0;
        while (i <= all.size()) {   // simple word wrap
            std::size_t j = all.find(' ', i); if (j == std::string::npos) j = all.size();
            word = all.substr(i, j - i);
            if (TW(line + " " + word, 14) > c.w && !line.empty()) { T(c.x, c.y, 14, kDim, "%s", line.c_str()); c.y += 18; line = word; }
            else line = line.empty() ? word : line + " " + word;
            i = j + 1;
        }
        T(c.x, c.y, 14, kDim, "%s", line.c_str()); c.y += 24;
    }

    // ------------------------------------------------ middle: account management
    float mx = LW + 10;
    if (app.db.can(Perm::ManageUsers)) {
        DrawRectangle(static_cast<int>(mx), 48, static_cast<int>(MW), H - 74, kPanel2);
        Col m{mx + 14, 54, MW - 28, 6};
        sectionTitle(m, "ACCOUNTS");
        std::vector<std::string> labels;
        for (auto& u : app.db.users()) labels.push_back(u.displayName() + "  (" + u.username + ", " + roleTitle(u.role) + ")" + (u.active ? "" : "  [disabled]"));
        std::vector<const char*> lp; for (auto& l : labels) lp.push_back(l.c_str());
        int prev = app.uActiveIdx, fo = -1;
        GuiListViewEx(m.row(220), lp.data(), static_cast<int>(lp.size()), &app.uScroll, &app.uActiveIdx, &fo);
        if (app.uActiveIdx != prev && app.uActiveIdx >= 0 && app.uActiveIdx < static_cast<int>(app.db.users().size())) loadUserForm(app, &app.db.users()[static_cast<std::size_t>(app.uActiveIdx)]);
        if (button(m.row(30), "New account", {40, 80, 130, 255})) { loadUserForm(app, nullptr); app.uActiveIdx = -1; }
        sectionTitle(m, app.uNew ? "NEW ACCOUNT" : "EDIT ACCOUNT");
        auto frow = [&](const char* label, Field& f, bool enabled = true) {
            Rectangle r = row(m, label);
            if (!enabled) GuiDisable();
            field(r, f);
            if (!enabled) GuiEnable();
        };
        frow("User name", app.uName, app.uNew);
        frow("Rank", app.uRank);
        frow("Name", app.uFullName);
        {
            Rectangle r = row(m, "Role");
            int prevSize = GuiGetStyle(DEFAULT, TEXT_SIZE);
            GuiSetStyle(DEFAULT, TEXT_SIZE, 14);
            GuiToggleGroup({r.x, r.y, r.width / 3 - 2, 30}, "Instructor;Chief instr.;Admin", &app.uRole);
            GuiSetStyle(DEFAULT, TEXT_SIZE, prevSize);
        }
        check({m.x + 130, m.y, 200, 26}, "Active (may log in)", app.uActive); m.y += 30;
        pwfield(row(m, app.uNew ? "Password" : "New password"), app.uPw);
        auto cells = m.cells(32, 2);
        if (button(cells[0], app.uNew ? "Create account" : "Save changes", {40, 110, 60, 255})) {
            std::string e;
            UserAccount u; if (!app.uNew) if (const UserAccount* x = app.db.findUser(app.uName.str())) u = *x;
            u.username = app.uName.str(); u.rank = app.uRank.str(); u.name = app.uFullName.str(); u.role = kRoles[app.uRole]; u.active = app.uActive;
            bool ok;
            if (app.uNew) {
                if (app.uPw.v.size() < kMinPasswordLength) { e = "the password needs at least " + std::to_string(kMinPasswordLength) + " characters"; ok = false; }
                else ok = app.db.addUser(u, Credentials::derive(app.uPw.v), &e);
            } else ok = app.db.updateUser(u, &e);
            if (ok) { app.say("Saved account " + u.username, kGood); app.uPw.v.clear(); app.uNew = false; app.auditAt = -100; }
            else app.say("Not saved: " + e, kBad);
        }
        if (!app.uNew && button(cells[1], "Reset password")) {
            std::string e;
            if (app.uPw.v.size() < kMinPasswordLength) app.say("Type the new password (at least " + std::to_string(kMinPasswordLength) + " characters) first", kBad);
            else if (app.db.setPassword(app.uName.str(), Credentials::derive(app.uPw.v), "", &e)) { app.say("Password reset for " + app.uName.str(), kGood); app.uPw.v.clear(); app.auditAt = -100; }
            else app.say("Not reset: " + e, kBad);
        }
        T(m.x, m.y + 4, 13, kDim, "Accounts are never deleted: untick Active to stop someone logging in.");
        mx += MW + 10;
    }

    // ------------------------------------------------ right: audit log
    if (app.db.can(Perm::ViewAudit)) {
        Col r{mx + 4, 54, static_cast<float>(W) - mx - 14, 6};
        sectionTitle(r, "AUDIT LOG (newest first)");
        if (button({r.x + r.w - 100, r.y - 30, 100, 24}, "Refresh") || GetTime() - app.auditAt > 15) {
            app.auditAt = GetTime();
            std::string e;
            auto log = app.db.auditLog(400, &e);
            app.auditLines.clear();
            for (auto it = log.rbegin(); it != log.rend(); ++it)
                app.auditLines.push_back(it->get("at", "").substr(5, 11) + "  " + it->get("user", "") + "  " + it->get("action", "") + "  " + it->get("target", "") +
                                         (it->get("detail", "").empty() ? "" : "  " + it->get("detail", "")));
            if (!e.empty()) app.auditLines.push_back("(" + e + ")");
        }
        std::vector<const char*> lp; for (auto& l : app.auditLines) lp.push_back(l.c_str());
        int fo = -1;
        int prevSize = GuiGetStyle(DEFAULT, TEXT_SIZE);
        GuiSetStyle(DEFAULT, TEXT_SIZE, 14);
        GuiListViewEx(r.row(static_cast<float>(H) - 34 - r.y), lp.data(), static_cast<int>(lp.size()), &app.aScroll, &app.aActive, &fo);
        GuiSetStyle(DEFAULT, TEXT_SIZE, prevSize);
    }
}

// ----------------------------------------------------------------------------- main

int main(int argc, char** argv) {
    std::vector<std::string> stationArgs;
    std::string recordsDir = "records", openFile, screenshotPath, instructorName;
    int telPort = 9200, width = 1600, height = 900, startView = -1;
    double screenshotAt = -1, seekTo = -1;
    std::string selectTrainee, loginUser, reportCourse;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "--station") stationArgs.push_back(next());
        else if (a == "--records") recordsDir = next();
        else if (a == "--data") gDataDir = next();
        else if (a == "--telemetry-port") telPort = std::atoi(next().c_str());
        else if (a == "--instructor") instructorName = next();
        else if (a == "--user") loginUser = next();
        else if (a == "--replay") openFile = next();
        else if (a == "--seek") seekTo = std::atof(next().c_str());
        else if (a == "--select") selectTrainee = next();
        else if (a == "--course") reportCourse = next();
        else if (a == "--view") { std::string v = next(); startView = v == "replay" ? 1 : v == "trainees" ? 2 : v == "reports" ? 3 : v == "accounts" ? 4 : v == "class" ? 5 : 0; }
        else if (a == "--size") { width = std::atoi(next().c_str()); height = std::atoi(next().c_str()); }
        else if (a == "--screenshot") { screenshotAt = std::atof(next().c_str()); screenshotPath = next(); }
        else {
            std::printf("usage: ids_instructor [--station HOST[:PORT]]... [--records DIR|ids://HOST[:PORT]] [--data DIR] [--telemetry-port N]\n"
                        "                      [--user NAME] [--replay FILE|SESSION_ID] [--view live|class|replay|trainees|reports|accounts] [--seek S] [--select ID] [--course NAME] [--size W H]\n"
                        "Defaults: --station 127.0.0.1:9100 --records records --data data --telemetry-port 9200\n"
                        "--records ids://HOST:9300 uses a shared records server (ids_records_server) instead of a local folder.\n");
            return a == "--help" || a == "-h" ? 0 : 2;
        }
    }
    if (stationArgs.empty()) stationArgs.push_back("127.0.0.1:9100");

    App app;
    std::string err;
    if (!app.db.open(recordsDir, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    app.recordsWhere = recordsDir;
    app.exportDir = RecordsDb::isServerUrl(recordsDir) ? std::string("exports") : (fs::path(recordsDir) / "exports").string();
    {
        std::vector<std::string> problems;
        app.db.loadSyllabi(gDataDir, &problems);
        app.db.loadTests(gDataDir, &problems);
        for (auto& p : problems) std::fprintf(stderr, "syllabus problem: %s\n", p.c_str());
    }
    app.loginUser.set(loginUser);
    // Unattended start (kiosk, demos, screenshots): IDS_PASSWORD with --user logs in straight away.
    if (const char* envPw = std::getenv("IDS_PASSWORD"); envPw && !loginUser.empty() && !app.db.needsSetup()) {
        if (!app.db.login(loginUser, envPw, &err)) std::fprintf(stderr, "log-in failed: %s\n", err.c_str());
    }
    for (std::size_t i = 0; i < stationArgs.size(); ++i) {
        std::string h = stationArgs[i]; int port = 9100;
        auto k = h.find(':');
        if (k != std::string::npos) { port = std::atoi(h.substr(k + 1).c_str()); h = h.substr(0, k); }
        app.stations.push_back(std::make_unique<StationLink>(h, port, telPort + static_cast<int>(i) * 10));
        app.ui.emplace_back();
    }
    app.instructor.set(app.db.currentUser() ? app.db.currentUser()->displayName() : instructorName);
    app.view = startView < 0 ? (openFile.empty() ? 0 : 1) : startView;
    loadTraineeForm(app, selectTrainee.empty() ? nullptr : app.db.findTrainee(selectTrainee));
    app.repTrainee = selectTrainee;
    if (!reportCourse.empty()) {   // --course NAME (or "all") opens the course report in the REPORTS view
        app.repMode = 1;
        app.repCourses = listCourses(app.db); app.repCoursesAt = -100;
        for (std::size_t i = 0; i < app.repCourses.size(); ++i)
            if (app.repCourses[i].first == reportCourse) app.repCourse = static_cast<int>(i) + 1;
    }

    SetConfigFlags(FLAG_MSAA_4X_HINT | FLAG_WINDOW_RESIZABLE | FLAG_VSYNC_HINT);
    InitWindow(width, height, "IDS Instructor Station");
    SetWindowMinSize(1366, 760);
    SetTargetFPS(60);
    SetExitKey(KEY_NULL);
    applyStyle();

    if (!openFile.empty()) {
        const SessionRecord* sr = fs::exists(openFile) ? nullptr : app.db.findSession(openFile);
        if (sr) {   // --replay SESSION_ID: a saved session, opened for debrief
            Json rec = app.db.loadRecording(*sr);
            if (rec.isObject()) openReplay(app, rec, sr->startedAt + "  " + sr->traineeId + "  " + (sr->lessonTitle.empty() ? sr->lesson : sr->lessonTitle), sr->id);
            else app.say("Session " + openFile + " has no stored replay", kWarn);
        } else try { openReplay(app, Json::loadFile(openFile), fs::path(openFile).filename().string(), ""); }
        catch (const std::exception& e) { app.say(std::string("Cannot open replay: ") + e.what(), kBad); }
        if (startView >= 0) app.view = startView;
        app.pendingSeek = seekTo;
    }

    // Optional update check in the background (data/update.json; no internet = nothing shown).
    struct UpdateCheck { std::mutex m; bool done = false; UpdateStatus st; };
    auto upd = std::make_shared<UpdateCheck>();
    {
        UpdateConfig ucfg = UpdateConfig::load(gDataDir);
        const std::string statusPath = updateStatusPath();
        if (checkDue(ucfg, statusPath)) {
            std::thread([upd, ucfg, statusPath]() {
                UpdateStatus st = checkForUpdate(ucfg);
                std::error_code ec;
                fs::create_directories(fs::path(statusPath).parent_path(), ec);
                try { st.toJson().saveFile(statusPath); } catch (...) {}
                std::lock_guard<std::mutex> l(upd->m);
                upd->st = st; upd->done = true;
            }).detach();
        } else if (ucfg.enabled) {
            try {   // last result, if it found something newer than what is installed now
                UpdateStatus last = UpdateStatus::fromJson(Json::loadFile(statusPath));
                if (last.state == "available" && compareVersions(Version::parse(last.latest), Version::parse(currentVersion())) > 0) {
                    std::lock_guard<std::mutex> l(upd->m);
                    upd->st = last; upd->done = true;
                }
            } catch (...) {}
        }
    }

    double startTime = GetTime();
    while (!WindowShouldClose()) {
        double now = GetTime();
        if (upd) {
            bool done = false; UpdateStatus st;
            { std::lock_guard<std::mutex> l(upd->m); done = upd->done; if (done) st = upd->st; }
            if (done) {
                if (st.state == "available") {
                    app.updateNote = "Update " + st.latest + " available (ids_update install)";
                    app.say(st.message + " - see docs/UPDATES.md", kWarn);
                }
                upd.reset();   // the worker thread holds its own reference until it ends
            }
        }
        for (auto& s : app.stations) s->update(now);
        if (!app.needLogin()) for (std::size_t i = 0; i < app.stations.size(); ++i) stationHousekeeping(app, i);
        if (app.db.isRemote() && now >= app.nextSync) {   // pick up what other instructor stations changed
            std::string e;
            app.syncError = app.db.sync(&e) ? "" : e;
            app.nextSync = now + (app.syncError.empty() ? 3.0 : 10.0);
        }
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
        if (app.needLogin()) drawLogin(app, W, H);
        else if (app.view == 0) drawLive(app, W, H);
        else if (app.view == 1) drawReplay(app, W, H);
        else if (app.view == 2) drawTrainees(app, W, H);
        else if (app.view == 3) drawReports(app, W, H);
        else if (app.view == 5) drawClass(app, W, H);
        else drawAccounts(app, W, H);
        drawTopBar(app, W);
        drawStatusBar(app, W, H);
        EndDrawing();
        if (screenshotAt >= 0 && GetTime() - startTime >= screenshotAt) { TakeScreenshot(screenshotPath.c_str()); break; }
    }
    if (app.voice.recording()) app.voice.stop();
    if (app.haveNoteSound) UnloadSound(app.noteSound);
    if (app.audioReady) CloseAudioDevice();
    if (gHaveFont) UnloadFont(gFont);
    CloseWindow();
    return 0;
}
