// IDS Engine - instructor scenarios: catalogue, scenario file and compilation into a lesson.
#include "ids/scenario.h"

#include <cmath>
#include <cstdio>
#include <fstream>
#include <set>
#include <stdexcept>

#include "ids/environment.h"
#include "ids/roadedit.h"
#include "ids/roadnet.h"

namespace ids {

static double r3(double v) { return std::round(v * 1000.0) / 1000.0; }
static double r1(double v) { return std::round(v * 10.0) / 10.0; }
static Json pt2(double x, double y) { Json a = Json::array(); a.push(r3(x)); a.push(r3(y)); return a; }

static Json rectToJson(const OrientedRect& r) {
    Json j = Json::object();
    j["center"] = pt2(r.center.x, r.center.y);
    j["length"] = r3(r.length); j["width"] = r3(r.width);
    j["heading_deg"] = r1(rad2deg(r.heading));
    return j;
}
static OrientedRect rectFromJson(const Json& j, const OrientedRect& def = OrientedRect()) {
    OrientedRect r = def;
    if (j["center"].size() >= 2) r.center = {j["center"][0].num(), j["center"][1].num(), 0};
    r.length = j.get("length", r.length); r.width = j.get("width", r.width);
    r.heading = deg2rad(j.get("heading_deg", rad2deg(r.heading)));
    return r;
}

// ------------------------------------------------------------------------------------- catalogue
ScenarioCatalog ScenarioCatalog::load(const std::string& path) { return fromJson(Json::loadFile(path)); }

ScenarioCatalog ScenarioCatalog::fromJson(const Json& j) {
    ScenarioCatalog c;
    std::set<std::string> seen;
    for (auto& e : j["items"].items()) {
        ScenarioItemType t;
        t.type = e.get("type", "");
        if (t.type.empty()) throw std::runtime_error("scenario catalogue: an item has no \"type\"");
        if (!seen.insert(t.type).second) throw std::runtime_error("scenario catalogue: type '" + t.type + "' is listed twice");
        t.label = e.get("label", t.type.c_str());
        t.category = e.get("category", "other");
        t.help = e.get("help", "");
        t.shape = e.get("shape", "point");
        t.needs = e.get("requires", "");
        t.triggerAhead = e.get("trigger_ahead_m", 0.0);
        t.defaultLength = e.get("default_length_m", 10.0);
        if (e["command"].isString()) t.commands.push_back(e["command"].str());
        for (auto& cmd : e["command"].items()) t.commands.push_back(cmd.str());
        t.mapTpl = e["map"]; t.lessonTpl = e["lesson"];
        t.trigger = e.get("trigger", t.commands.empty() ? "none" : "area");
        if (t.trigger != "none" && t.trigger != "area" && t.trigger != "time" && t.trigger != "start")
            throw std::runtime_error("scenario catalogue: '" + t.type + "' trigger must be none, area, time or start");
        if (t.shape != "point" && t.shape != "line" && t.shape != "none")
            throw std::runtime_error("scenario catalogue: '" + t.type + "' shape must be point, line or none");
        if (t.commands.empty() && !t.mapTpl.isObject() && !t.lessonTpl.isObject())
            throw std::runtime_error("scenario catalogue: '" + t.type + "' needs a \"command\", \"map\" or \"lesson\" template");
        for (auto& p : e["params"].items()) {
            ScenarioParam sp;
            sp.name = p.get("name", "");
            if (sp.name.empty()) throw std::runtime_error("scenario catalogue: '" + t.type + "' has a parameter without a name");
            sp.label = p.get("label", sp.name.c_str());
            sp.kind = p.get("kind", p["options"].isArray() ? "choice" : "number");
            sp.def = p["default"].num(0); sp.min = p.get("min", -1e9); sp.max = p.get("max", 1e9); sp.step = p.get("step", 0.0);
            for (auto& o : p["options"].items()) sp.options.push_back(o.str());
            sp.defText = p["default"].isString() ? p["default"].str() : (sp.options.empty() ? std::string() : sp.options.front());
            if (sp.kind == "choice" && sp.options.empty()) throw std::runtime_error("scenario catalogue: '" + t.type + "' choice '" + sp.name + "' has no options");
            t.params.push_back(sp);
        }
        c.types_.push_back(t);
    }
    return c;
}

const ScenarioItemType* ScenarioCatalog::find(const std::string& type) const {
    for (auto& t : types_) if (t.type == type) return &t;
    return nullptr;
}

std::vector<std::string> ScenarioCatalog::categories() const {
    std::vector<std::string> out;
    for (auto& t : types_) {
        bool have = false;
        for (auto& c : out) have = have || c == t.category;
        if (!have) out.push_back(t.category);
    }
    return out;
}

// ------------------------------------------------------------------------------------- templates
static std::string valueText(const Json& v) {
    if (v.isString()) return v.str();
    if (v.isNumber()) {
        double d = v.num();
        char b[48];
        if (std::fabs(d - std::round(d)) < 1e-9 && std::fabs(d) < 1e15) std::snprintf(b, sizeof b, "%lld", static_cast<long long>(std::llround(d)));
        else { std::snprintf(b, sizeof b, "%.3f", d); std::string s = b; while (!s.empty() && s.back() == '0') s.pop_back(); if (!s.empty() && s.back() == '.') s.pop_back(); return s; }
        return b;
    }
    if (v.type() == Json::Type::Bool) return v.boolean() ? "true" : "false";
    return "";
}

std::string fillScenarioText(const std::string& text, const Json& vars) {
    std::string out;
    for (std::size_t i = 0; i < text.size();) {
        if (text[i] == '{') {
            std::size_t e = text.find('}', i + 1);
            if (e != std::string::npos) {
                std::string key = text.substr(i + 1, e - i - 1);
                if (vars.has(key)) { out += valueText(vars[key]); i = e + 1; continue; }
            }
        }
        out += text[i++];
    }
    return out;
}

Json fillScenarioTemplate(const Json& tpl, const Json& vars) {
    if (tpl.isString()) {
        const std::string& s = tpl.str();
        if (s.size() > 2 && s.front() == '{' && s.back() == '}' && s.find('{', 1) == std::string::npos) {
            std::string key = s.substr(1, s.size() - 2);
            if (vars.has(key)) return vars[key];
        }
        return Json(fillScenarioText(s, vars));
    }
    if (tpl.isArray()) { Json a = Json::array(); for (auto& e : tpl.items()) a.push(fillScenarioTemplate(e, vars)); return a; }
    if (tpl.isObject()) { Json o = Json::object(); for (auto& kv : tpl.members()) o[kv.first] = fillScenarioTemplate(kv.second, vars); return o; }
    return tpl;
}

// ------------------------------------------------------------------------------------- scenario file
Json Scenario::toJson() const {
    Json j = Json::object();
    j["format"] = "ids-scenario-1";
    j["id"] = id; j["title"] = title; j["level"] = level; j["description"] = description;
    j["map"] = map; j["vehicle"] = vehicle; j["payload_kg"] = r1(payloadKg);
    Json st = Json::object(); st["position"] = pt2(startX, startY); st["heading_deg"] = r1(rad2deg(startHeading)); st["engine_running"] = engineRunning;
    j["start"] = st;
    Json rt = Json::array(); for (auto& p : route) rt.push(pt2(p.x, p.y));
    j["route"] = rt; j["cruise_kph"] = r1(cruiseKph);
    if (hasFinish) { Json f = rectToJson(finish); f["handbrake"] = finishHandbrake; j["finish"] = f; }
    j["time_limit_s"] = r1(timeLimit); j["pass_mark"] = r1(passMark); j["speed_limit_kph"] = r1(speedLimitKph);
    Json env = Json::object(); env["preset"] = weather; env["time"] = timeOfDay; j["environment"] = env;
    Json tr = Json::object(); tr["enabled"] = traffic; tr["vehicles"] = trafficVehicles; tr["pedestrians"] = trafficPedestrians; tr["seed"] = trafficSeed; tr["careless_pedestrian_share"] = r3(carelessShare);
    j["traffic"] = tr;
    Json its = Json::array();
    for (auto& it : items) {
        Json o = Json::object();
        o["id"] = it.id; o["type"] = it.type;
        o["position"] = pt2(it.x, it.y); o["heading_deg"] = r1(rad2deg(it.heading));
        if (it.x2 != 0 || it.y2 != 0) o["to"] = pt2(it.x2, it.y2);
        o["params"] = it.params;
        Json tg = Json::object(); tg["kind"] = it.trigger.kind;
        if (it.trigger.kind == "area") tg["area"] = rectToJson(it.trigger.area);
        if (it.trigger.kind == "time") tg["at_time"] = r1(it.trigger.atTime);
        o["trigger"] = tg;
        its.push(o);
    }
    j["items"] = its;
    return j;
}

Scenario Scenario::fromJson(const Json& j) {
    Scenario s;
    s.id = j.get("id", s.id.c_str()); s.title = j.get("title", s.title.c_str()); s.level = j.get("level", s.level.c_str());
    s.description = j.get("description", "");
    s.map = j.get("map", s.map.c_str()); s.vehicle = j.get("vehicle", s.vehicle.c_str());
    s.payloadKg = j.get("payload_kg", 0.0);
    s.startX = j["start"]["position"][0].num(); s.startY = j["start"]["position"][1].num();
    s.startHeading = deg2rad(j["start"].get("heading_deg", 0.0));
    s.engineRunning = j["start"].getBool("engine_running", false);
    for (auto& p : j["route"].items()) s.route.push_back({p[0].num(), p[1].num(), 0});
    s.cruiseKph = j.get("cruise_kph", 0.0);
    if (j.has("finish")) { s.hasFinish = true; OrientedRect d; d.length = 12; d.width = 4; s.finish = rectFromJson(j["finish"], d); s.finishHandbrake = j["finish"].getBool("handbrake", true); }
    s.timeLimit = j.get("time_limit_s", s.timeLimit); s.passMark = j.get("pass_mark", s.passMark); s.speedLimitKph = j.get("speed_limit_kph", s.speedLimitKph);
    s.weather = j["environment"].get("preset", s.weather.c_str()); s.timeOfDay = j["environment"].get("time", s.timeOfDay.c_str());
    const Json& tr = j["traffic"];
    s.traffic = tr.getBool("enabled", false);
    s.trafficVehicles = static_cast<int>(tr.get("vehicles", 20.0)); s.trafficPedestrians = static_cast<int>(tr.get("pedestrians", 20.0));
    s.trafficSeed = static_cast<int>(tr.get("seed", 1.0)); s.carelessShare = tr.get("careless_pedestrian_share", 0.12);
    for (auto& o : j["items"].items()) {
        ScenarioItem it;
        it.id = o.get("id", ""); it.type = o.get("type", "");
        it.x = o["position"][0].num(); it.y = o["position"][1].num(); it.heading = deg2rad(o.get("heading_deg", 0.0));
        if (o["to"].size() >= 2) { it.x2 = o["to"][0].num(); it.y2 = o["to"][1].num(); }
        if (o["params"].isObject()) it.params = o["params"];
        it.trigger.kind = o["trigger"].get("kind", "none");
        OrientedRect d; d.center = {it.x, it.y, 0}; d.length = 8; d.width = 8; d.heading = it.heading;
        it.trigger.area = rectFromJson(o["trigger"]["area"], d);
        it.trigger.atTime = o["trigger"].get("at_time", 0.0);
        s.items.push_back(it);
    }
    return s;
}

std::string Scenario::newItemId(const std::string& type) const {
    for (int n = 1;; ++n) {
        std::string id = type + "_" + std::to_string(n);
        bool used = false;
        for (auto& it : items) used = used || it.id == id;
        if (!used) return id;
    }
}

ScenarioItem makeScenarioItem(const Scenario& s, const ScenarioItemType& t, double x, double y, double heading) {
    ScenarioItem it;
    it.type = t.type; it.id = s.newItemId(t.type);
    it.x = x; it.y = y; it.heading = heading;
    if (t.shape == "line") { it.x2 = x + std::cos(heading) * t.defaultLength; it.y2 = y + std::sin(heading) * t.defaultLength; }
    for (auto& p : t.params) {
        if (p.kind == "number") it.params[p.name] = p.def;
        else it.params[p.name] = p.defText;
    }
    it.trigger.kind = t.trigger;
    it.trigger.area.center = {x - std::cos(heading) * t.triggerAhead, y - std::sin(heading) * t.triggerAhead, 0};
    it.trigger.area.heading = heading;
    it.trigger.area.length = 6; it.trigger.area.width = 8;
    it.trigger.atTime = 30;
    return it;
}

bool loadScenarioFromLesson(const std::string& lessonPath, Scenario& out, std::string* err) {
    try {
        Json j = Json::loadFile(lessonPath);
        if (!j["scenario"].isObject()) { if (err) *err = "this lesson was not made in the Scenario Editor (no \"scenario\" block)"; return false; }
        out = Scenario::fromJson(j["scenario"]);
        return true;
    } catch (const std::exception& e) { if (err) *err = e.what(); return false; }
}

// ------------------------------------------------------------------------------------- compile
static bool fileExists(const std::string& p) { std::ifstream f(p); return f.good(); }

// Rough extent of a map (lanes, roads, zones, obstacles, extent) for "placed off the map" checks.
static bool mapBox(const Json& map, double& x0, double& y0, double& x1, double& y1) {
    x0 = y0 = 1e18; x1 = y1 = -1e18;
    auto add = [&](double x, double y) { x0 = std::min(x0, x); y0 = std::min(y0, y); x1 = std::max(x1, x); y1 = std::max(y1, y); };
    for (auto& l : map["lanes"].items()) for (auto& p : l["points"].items()) add(p[0].num(), p[1].num());
    for (auto& r : map["roads"].items()) for (auto& p : r["points"].items()) add(p[0].num(), p[1].num());
    for (auto& z : map["surface_zones"].items()) { double h = 0.5 * std::max(z.get("length", 0.0), z.get("width", 0.0)); add(z["center"][0].num() - h, z["center"][1].num() - h); add(z["center"][0].num() + h, z["center"][1].num() + h); }
    if (map.has("extent")) { double e = map.get("extent", 0.0); add(-e, -e); add(e, e); }
    if (x1 < x0) return false;
    x0 -= 60; y0 -= 60; x1 += 60; y1 += 60;
    return true;
}

// Distance from (x, y) to the nearest lane centreline; halfWidth gets that lane's half width.
static double laneDistance(const Json& map, double x, double y, double& halfWidth) {
    double best = 1e18; halfWidth = 1.75;
    for (auto& l : map["lanes"].items()) {
        const Json& p = l["points"];
        for (std::size_t i = 1; i < p.size(); ++i) {
            double ax = p[i - 1][0].num(), ay = p[i - 1][1].num(), dx = p[i][0].num() - ax, dy = p[i][1].num() - ay, L2 = dx * dx + dy * dy;
            if (L2 < 1e-9) continue;
            double t = clamp(((x - ax) * dx + (y - ay) * dy) / L2, 0.0, 1.0);
            double d = std::hypot(x - ax - dx * t, y - ay - dy * t);
            if (d < best) { best = d; halfWidth = 0.5 * l.get("width", 3.5); }
        }
    }
    return best;
}

ScenarioCompile compileScenario(const Scenario& s, const ScenarioCatalog& cat, const Json& map, const std::string& dataDir) {
    ScenarioCompile out;
    auto err = [&](const std::string& m) { out.errors.push_back(m); };
    auto warn = [&](const std::string& m) { out.warnings.push_back(m); };
    std::string sid = studioName(s.id);
    if (s.id.find_first_not_of(" \t_") == std::string::npos || sid.empty()) err("Give the scenario a name.");
    if (!dataDir.empty() && !fileExists(dataDir + "/" + s.vehicle)) err("Vehicle file not found: " + s.vehicle);
    const bool hasLanes = map["lanes"].size() > 0;

    Json L;
    double startX = s.startX, startY = s.startY;
    if (s.route.size() >= 2) {
        if (!hasLanes) { err("This map has no lanes, so it cannot have a route. Remove the route points (free drive)."); }
        else {
            RoutePlan plan = planRoute(map, s.route);
            if (!plan.ok) err("No legal route through the route points: " + plan.error + ". Put each point on a lane, in the direction of travel.");
            else {
                L = makeRouteLesson(plan, "scenario_" + sid, s.title, s.map, s.vehicle, s.cruiseKph);
                startX = plan.path.front().x; startY = plan.path.front().y;
            }
        }
    } else if (s.route.size() == 1) err("A route needs a start and an end point (or none at all for a free drive).");
    if (!out.errors.empty()) return out;

    if (L.isNull()) {
        L = Json::object();
        L["id"] = "scenario_" + sid; L["title"] = s.title;
        L["map"] = s.map; L["vehicle"] = s.vehicle;
        Json st = Json::object(); st["position"] = pt2(s.startX, s.startY); st["heading_deg"] = r1(rad2deg(s.startHeading));
        L["start"] = st;
        L["time_limit_s"] = 600.0;
        Json rules = Json::parse(R"([
          { "type": "stall", "name": "stall", "penalty": 5 },
          { "type": "gear_grind", "name": "gear_selection", "penalty": 2 },
          { "type": "harsh_braking", "name": "smooth_braking", "max_decel_g": 0.45, "penalty": 3 },
          { "type": "collision", "name": "collision", "penalty_cone": 5, "penalty_collision": 30, "critical_collision": true }
        ])");
        Json sp = Json::object();
        sp["type"] = "speed_limit"; sp["name"] = "speed_limit"; sp["kph"] = r1(s.speedLimitKph); sp["tolerance_kph"] = 3.0; sp["penalty"] = 5.0;
        sp["critical_margin_kph"] = 40.0;
        if (hasLanes) sp["use_lane_limits"] = true;
        Json r2 = Json::array(); r2.push(sp); for (auto& r : rules.items()) r2.push(r);
        L["rules"] = r2;
        if (s.hasFinish) { Json f = rectToJson(s.finish); f["handbrake"] = s.finishHandbrake; L["finish"] = f; }
        else warn("Free drive without a finish box: the lesson ends at the time limit or when the instructor stops it.");
    }
    L["level"] = s.level;
    L["description"] = s.description.empty()
        ? std::string("Instructor scenario built in the IDS Scenario Editor.") + (s.route.size() >= 2 ? " Drive the route and stop in the finish box with the handbrake applied." : "")
        : s.description;
    L["start"]["engine_running"] = s.engineRunning;
    if (s.timeLimit > 0) L["time_limit_s"] = r1(s.timeLimit);
    L["pass_mark"] = r1(s.passMark);
    if (s.payloadKg > 0) L["payload_kg"] = r1(s.payloadKg);
    // weather and time of day
    {
        Json env = Json::object();
        std::string w = s.weather.empty() ? "clear" : s.weather;
        env["preset"] = w; env["time"] = s.timeOfDay.empty() ? "12:00" : s.timeOfDay;
        try { (void)Environment::fromJson(env); L["environment"] = env; }
        catch (const std::exception& e) { err(std::string("Weather: ") + e.what()); }
    }
    if (s.traffic) {
        if (!hasLanes) warn("This map has no lanes, so there will be no AI traffic.");
        Json tr = Json::object();
        tr["seed"] = s.trafficSeed; tr["vehicles"] = std::max(0, std::min(80, s.trafficVehicles)); tr["pedestrians"] = std::max(0, std::min(120, s.trafficPedestrians));
        tr["careless_pedestrian_share"] = r3(clamp(s.carelessShare, 0.0, 1.0));
        L["traffic"] = tr;
    }

    double bx0, by0, bx1, by1;
    bool haveBox = mapBox(map, bx0, by0, bx1, by1);
    std::set<std::string> ids;
    Json events = L["events"].isArray() ? L["events"] : Json::array();
    Json additions = Json::object();
    for (auto& it : s.items) {
        const ScenarioItemType* t = cat.find(it.type);
        if (!t) { err("'" + it.id + "': unknown item type '" + it.type + "' (not in the catalogue)."); continue; }
        if (it.id.empty() || !ids.insert(it.id).second) { err("Item '" + it.id + "' (" + t->label + "): every item needs its own name."); continue; }
        if (!t->needs.empty()) warn("'" + it.id + "' (" + t->label + ") needs the " + t->needs + " update on every station; older stations ignore it.");
        if (haveBox && t->shape != "none" && (it.x < bx0 || it.x > bx1 || it.y < by0 || it.y > by1)) warn("'" + it.id + "' is off the map.");
        Json vars = Json::object();
        vars["id"] = it.id; vars["event"] = it.id;
        vars["x"] = r3(it.x); vars["y"] = r3(it.y); vars["heading"] = r1(rad2deg(it.heading));
        vars["x2"] = r3(it.x2); vars["y2"] = r3(it.y2);
        vars["length"] = r3(std::hypot(it.x2 - it.x, it.y2 - it.y));
        for (auto& p : t->params) {
            const Json& v = it.params[p.name];
            if (p.kind == "number") {
                double d = v.isNumber() ? v.num() : p.def;
                if (d < p.min || d > p.max) {
                    char b[160]; std::snprintf(b, sizeof b, "'%s': %s must be %g to %g; using %g.", it.id.c_str(), p.label.c_str(), p.min, p.max, clamp(d, p.min, p.max));
                    warn(b); d = clamp(d, p.min, p.max);
                }
                vars[p.name] = d;
            } else {
                std::string sv = v.isString() ? v.str() : p.defText;
                if (p.kind == "choice") {
                    bool okv = false; for (auto& o : p.options) okv = okv || o == sv;
                    if (!okv) { warn("'" + it.id + "': " + p.label + " '" + sv + "' is not one of the choices; using '" + p.defText + "'."); sv = p.defText; }
                }
                vars[p.name] = sv;
            }
        }
        // AI traffic and the demo driver follow lanes and do not steer round objects placed on them
        bool solid = t->mapTpl.has("obstacles") || t->mapTpl.has("cone_rows");
        if (solid && hasLanes && (s.traffic || s.route.size() >= 2)) {
            double hw = 0;
            bool on = laneDistance(map, it.x, it.y, hw) < hw + 0.5 || (t->shape == "line" && laneDistance(map, it.x2, it.y2, hw) < hw + 0.5);
            if (on) warn("'" + it.id + "' is on a lane: AI traffic and the demo driver do not steer round placed obstacles, so keep them off busy lanes.");
        }
        // commands -> scripted events
        if (!t->commands.empty()) {
            std::string kind = it.trigger.kind == "none" ? "start" : it.trigger.kind;
            if (kind == "area" && it.trigger.area.contains(startX, startY))
                warn("'" + it.id + "': its trigger box covers the start, so it fires straight away.");
            for (std::size_t c = 0; c < t->commands.size(); ++c) {
                std::string cmd = fillScenarioText(t->commands[c], vars);
                if (cmd.find('{') != std::string::npos) warn("'" + it.id + "': command '" + cmd + "' has an unfilled {value}.");
                Json e = Json::object();
                e["id"] = c == 0 ? it.id : it.id + "_" + std::to_string(c + 1);
                e["command"] = cmd;
                if (kind == "area") e["area"] = rectToJson(it.trigger.area);
                else e["at_time"] = kind == "time" ? r1(std::max(0.0, it.trigger.atTime)) : 0.0;
                events.push(e);
            }
        }
        auto addTo = [&](Json& dst, const Json& tpl) {
            for (auto& kv : tpl.members()) {
                std::vector<Json> objs;
                if (kv.second.isArray()) objs = kv.second.items(); else objs.push_back(kv.second);
                for (auto& o : objs) dst[kv.first].push(fillScenarioTemplate(o, vars));
            }
        };
        if (t->mapTpl.isObject()) addTo(additions, t->mapTpl);
        if (t->lessonTpl.isObject()) addTo(L, t->lessonTpl);
    }
    if (!out.errors.empty()) return out;
    if (events.size()) L["events"] = events;
    if (additions.size()) L["map_additions"] = additions;
    L["scenario"] = s.toJson();
    L["created_by"] = "IDS Scenario Editor";
    out.lesson = L;
    out.ok = true;
    return out;
}

}  // namespace ids
