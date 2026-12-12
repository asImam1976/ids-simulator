// IDS Engine - pre-drive vehicle check (first parade). See predrive.h and docs/PREDRIVE.md.
#include "ids/predrive.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <sstream>

namespace ids {

namespace {
std::string joinDir(const std::string& a, const std::string& b) { return a.empty() ? b : (a.back() == '/' || a.back() == '\\' ? a + b : a + "/" + b); }

CheckItemDef itemFromJson(const Json& j) {
    CheckItemDef d;
    d.id = j.get("id", ""); d.group = j.get("group", ""); d.label = j.get("label", d.id.c_str());
    d.where = j.get("where", "body"); d.needs = j.get("needs", "");
    d.timeS = j.get("time_s", 5.0); d.underX = j.get("under_x", 0.0);
    d.airBrakesOnly = j.getBool("air_brakes_only", false);
    for (auto& s : j["states"].items()) d.states.push_back({s.get("id", "ok"), s.get("severity", "ok"), s.get("label", s.get("id", "ok").c_str())});
    if (d.states.empty() || d.states[0].id != "ok") d.states.insert(d.states.begin(), CheckState{"ok", "ok", "ok"});
    return d;
}

std::string base(const std::string& id) {
    if (id.rfind("tyre_", 0) == 0) return "tyre";
    if (id.rfind("track_", 0) == 0) return "track";
    return id;
}

// PROVISIONAL times for defects to take effect (seconds of engine running / distance) - docs/PREDRIVE.md
constexpr double kOilWarnS = 240, kOilSeizeS = 600;          // oil below MIN
constexpr double kCoolWarnS = 300, kCoolLimpS = 480, kCoolFailS = 900;   // coolant below MIN
constexpr double kCutBurstM = 600, kCutBurstFastM = 150;     // cut sidewall: distance to burst (fast: over 50 km/h)
constexpr double kLeakFuelLps = 0.5 / 60.0;                  // fuel leak [L/s]
}  // namespace

const CheckState* CheckItemDef::state(const std::string& s) const {
    for (auto& x : states) if (x.id == s) return &x;
    return nullptr;
}

PreDriveScoring PreDriveScoring::fromJson(const Json& j, const PreDriveScoring& b) {
    PreDriveScoring s = b;
    s.notChecked = j.get("not_checked", b.notChecked); s.notCheckedCap = j.get("not_checked_cap", b.notCheckedCap);
    s.noCheck = j.get("no_check", b.noCheck); s.noCheckCritical = j.getBool("no_check_critical", b.noCheckCritical);
    s.missed = j.get("missed", b.missed); s.missedUnfit = j.get("missed_unfit", b.missedUnfit);
    s.missedUnfitCritical = j.getBool("missed_unfit_critical", b.missedUnfitCritical);
    s.falseReport = j.get("false_report", b.falseReport); s.notTopped = j.get("not_topped_up", b.notTopped);
    s.droveUnfit = j.get("drove_unfit", b.droveUnfit); s.droveUnfitCritical = j.getBool("drove_unfit_critical", b.droveUnfitCritical);
    s.startedEarly = j.get("started_early", b.startedEarly);
    s.moveOffKph = j.get("move_off_speed_kph", b.moveOffKph); s.moveOffM = j.get("move_off_distance_m", b.moveOffM);
    return s;
}

void PreDriveCheck::clear() { *this = PreDriveCheck{}; }

int PreDriveCheck::findItem(const std::string& id) const {
    for (std::size_t i = 0; i < items_.size(); ++i) if (items_[i].id == id) return static_cast<int>(i);
    return -1;
}

std::string PreDriveCheck::letter(const CheckItemDef& d) const {
    for (auto& l : drills_[drill_].items())
        for (auto& g : l["groups"].items()) if (g.str() == d.group) return l.get("letter", "?");
    return "?";
}

bool PreDriveCheck::setup(const Json& block, World& world, const std::string& dataDir, std::string* err) {
    clear();
    if (world.vehicles.empty()) return false;
    Json f;
    try { f = Json::loadFile(joinDir(dataDir, block.get("items_file", "predrive/first_parade.json"))); }
    catch (const std::exception& e) { if (err) *err = e.what(); return false; }
    drills_ = f["drills"];
    const Vehicle& v = *world.vehicles[0];
    std::vector<CheckItemDef> all;
    for (auto& j : f["items"].items()) all.push_back(itemFromJson(j));
    if (v.tracked()) {
        for (int side = 0; side < 2; ++side) {
            CheckItemDef d = itemFromJson(f["track"]);
            d.id = side == 0 ? "track_left" : "track_right"; d.where = d.id;
            d.label += side == 0 ? " (left)" : " (right)";
            all.push_back(d);
        }
    } else {
        for (std::size_t i = 0; i < v.wheels().size(); ++i) {
            CheckItemDef d = itemFromJson(f["tyre"]);
            d.id = "tyre_" + std::to_string(i); d.wheel = static_cast<int>(i);
            const Wheel& w = v.wheels()[i];
            d.label += " axle " + std::to_string(w.axle + 1) + (w.side > 0 ? " left" : " right") + (w.tyre.dual ? " (twin)" : "");
            all.push_back(d);
        }
    }
    // a lesson may leave items out ("skip": ["washer", ...]) or check only some ("only": [...])
    auto listed = [](const Json& a, const std::string& id) { for (auto& x : a.items()) if (x.str() == id || x.str() == base(id)) return true; return false; };
    drill_ = block.get("drill", "");
    if (!drills_.has(drill_)) drill_ = drills_.members().empty() ? std::string("FIRST_PARADE") : drills_.members().begin()->first;
    // order by drill letter, then file order
    std::vector<std::string> order;
    for (auto& l : drills_[drill_].items()) for (auto& g : l["groups"].items()) order.push_back(g.str());
    auto rank = [&](const CheckItemDef& d) { for (std::size_t k = 0; k < order.size(); ++k) if (order[k] == d.group) return static_cast<int>(k); return 99; };
    std::stable_sort(all.begin(), all.end(), [&](const CheckItemDef& a, const CheckItemDef& b) { return rank(a) < rank(b); });
    for (auto& d : all) {
        if (d.airBrakesOnly && !v.profile().brakes.airBrakes) continue;
        if (block["skip"].isArray() && listed(block["skip"], d.id)) continue;
        if (block["only"].isArray() && !listed(block["only"], d.id)) continue;
        items_.push_back(d);
    }
    st_.assign(items_.size(), ItemState{});
    cutDist_.assign(items_.size(), 0.0);
    scoring_ = PreDriveScoring::fromJson(block["scoring"], PreDriveScoring::fromJson(f["scoring"], PreDriveScoring{}));
    required_ = block.getBool("required", false);
    finishOnDone_ = block.getBool("finish_on_done", false);
    active_ = required_;
    startPos_ = v.position();
    prevRunning_ = v.powertrain().state().running;
    // defects the lesson plants: "defects": [{"item": "engine_oil", "state": "low"}, ...]
    for (auto& d : block["defects"].items()) {
        int i = findItem(d.get("item", ""));
        if (i < 0) { if (err) *err = "predrive: no item '" + d.get("item", "") + "' on this vehicle"; continue; }
        std::string state = d.get("state", items_[static_cast<std::size_t>(i)].states.size() > 1 ? items_[static_cast<std::size_t>(i)].states[1].id.c_str() : "ok");
        if (!items_[static_cast<std::size_t>(i)].state(state)) { if (err) *err = "predrive: " + d.get("item", "") + " has no state '" + state + "'"; continue; }
        plant(world, i, state);
    }
    return true;
}

static std::pair<std::string, std::string> split1(const std::string& s) {
    std::istringstream is(s); std::string a, rest; is >> a; std::getline(is, rest);
    std::size_t p = rest.find_first_not_of(' ');
    return {a, p == std::string::npos ? std::string() : rest.substr(p)};
}

void PreDriveCheck::plant(World& world, int i, const std::string& state) {
    Vehicle& v = *world.vehicles[0];
    ItemState& s = st_[static_cast<std::size_t>(i)];
    const CheckItemDef& d = items_[static_cast<std::size_t>(i)];
    const std::string b = base(d.id);
    s.state = state; s.planted = world.time(); s.rectified = false;
    if (d.id == "fuel_level") v.setFuel(state == "ok" ? v.fuelTankLitres() : v.fuelTankLitres() * 0.06);
    if (b == "tyre") {
        v.setWheelPressureFactor(d.wheel, state == "low" ? 0.55 : 1.0);
        v.setWheelGripFactor(d.wheel, state == "worn" ? 0.75 : 1.0);
        cutDist_[static_cast<std::size_t>(i)] = 0;
    }
    if (d.id == "engine_oil") { oilRunS_ = 0; seized_ = false; }
    if (d.id == "coolant" || d.id == "fan_belt") { coolRunS_ = 0; cooked_ = false; }
    if (d.id == "brake_fluid") brakeRunS_ = 0;
    if (d.id == "steering_test" && state == "ok") v.faults().steeringAssistLoss = false;
}

// What the driver would find: the fuel gauge reads the real tank, and the look under the vehicle
// finds any fresh leak (fuel, oil, coolant or brake fluid).
std::string PreDriveCheck::effState(std::size_t i, const World& world) const {
    const CheckItemDef& d = items_[i];
    const Vehicle& v = *world.vehicles[0];
    if (d.id == "fuel_level") return v.fuelLitres() < 0.25 * v.fuelTankLitres() ? "low" : "ok";
    if (d.id == "fuel_leak") for (auto& s : st_) if (s.state == "leak") return "leak";
    return st_[i].state;
}

std::string PreDriveCheck::refuse(const CheckItemDef& d, const World& world) const {
    const Vehicle& v = *world.vehicles[0];
    const DriverInputs& in = v.lastInputs();
    const bool running = v.powertrain().state().running;
    if (d.needs == "rolling") {   // brake and steering test at walking pace in a safe area
        if (!running) return "engine_running";
        if (v.telemetry().speed > 3.5) return "too_fast";
        return "";
    }
    if (v.telemetry().speed > 0.3) return "moving";
    if (d.where != "cab" && in.handbrake < 0.5) return "handbrake";
    if (d.needs == "engine_off" && running) return "engine_off";
    if (d.needs == "ignition_on" && !in.ignition) return "ignition_on";
    if (d.needs == "engine_running" && !running) {
        // a flat battery is found by trying to start: the lamps dim and the starter only clicks
        const bool flat = d.id == "battery" && v.faults().batteryFlat;
        if (!(flat && in.ignition)) return "engine_running";
    }
    if (d.needs == "seatbelt" && !in.seatbelt) return "seatbelt";
    return "";
}

static const char* refuseText(const std::string& k) {
    if (k == "moving") return "stop the vehicle first";
    if (k == "handbrake") return "apply the handbrake before leaving the cab";
    if (k == "engine_off") return "stop the engine first (dipsticks and the radiator are checked with the engine off)";
    if (k == "ignition_on") return "switch the ignition on to check this";
    if (k == "not_inspected") return "inspect the item first";
    if (k == "scored") return "the check has already been scored";
    if (k == "not_needed") return "nothing to top up";
    if (k == "fitter") return "a driver cannot fix this: report it and do not drive the vehicle";
    if (k == "not_marked") return "mark the item as a defect first";
    if (k == "engine_running") return "start the engine to check this";
    if (k == "seatbelt") return "adjust the seat and mirrors and fasten the seat belt first";
    if (k == "too_fast") return "test the brakes and steering at walking pace";
    return k.c_str();
}

double PreDriveCheck::inspectProgress(int i, double now) const {
    if (i < 0 || i >= static_cast<int>(st_.size())) return 0;
    const ItemState& s = st_[static_cast<std::size_t>(i)];
    if (s.inspected) return 1;
    if (s.inspectStart < 0) return 0;
    if (items_[static_cast<std::size_t>(i)].needs == "rolling") return std::clamp(s.rollS / std::max(0.1, items_[static_cast<std::size_t>(i)].timeS), 0.0, 0.99);
    return std::clamp((now - s.inspectStart) / std::max(0.1, items_[static_cast<std::size_t>(i)].timeS), 0.0, 1.0);
}

bool PreDriveCheck::command(const std::string& word, const std::string& args, World& world, Assessor& as, Json& r, std::string& log) {
    if (!enabled()) { r["error"] = "no pre-drive check for this vehicle"; return false; }
    Vehicle& v = *world.vehicles[0];
    const double t = world.time();
    auto [a, rest] = split1(args);
    auto [b, rest2] = split1(rest);
    if (word == "predrive") {
        if (a.empty() || a == "status") { r["predrive"] = status(world); return true; }
        if (a == "start") {
            active_ = true; if (b == "required") required_ = true;
            if (startTime_ < 0) startTime_ = t;
            log = "first parade check started (" + drill_ + ")"; return true;
        }
        if (a == "stop") { active_ = false; required_ = false; log = "first parade check stopped by the instructor"; return true; }
        if (a == "drill") {
            if (!drills_.has(b)) { r["error"] = "no drill '" + b + "' in the item file"; return false; }
            drill_ = b; log = "drill " + b; return true;
        }
        if (a == "defect") {
            int i = findItem(b);
            std::string state = rest2.empty() ? std::string() : split1(rest2).first;
            if (i < 0) { r["error"] = "no item '" + b + "' on this vehicle"; return false; }
            const CheckItemDef& d = items_[static_cast<std::size_t>(i)];
            if (state.empty()) state = d.states.size() > 1 ? d.states[1].id : "ok";
            if (!d.state(state)) {
                std::string opts; for (auto& s : d.states) opts += (opts.empty() ? "" : "|") + s.id;
                r["error"] = b + " can be " + opts; return false;
            }
            plant(world, i, state);
            log = "defect planted: " + d.label + " " + d.state(state)->label;
            return true;
        }
        if (a == "repair") {
            if (b == "all" || b.empty()) { bool broke = seized_ || cooked_; repairAll(world); if (broke) v.repair(); log = "all pre-drive defects repaired by the fitter"; return true; }
            int i = findItem(b);
            if (i < 0) { r["error"] = "no item '" + b + "'"; return false; }
            bool broke = seized_ || cooked_;
            plant(world, i, "ok");
            if (broke && !seized_ && !cooked_) v.repair();   // the fitter replaced the engine-killing part
            log = items_[static_cast<std::size_t>(i)].label + " repaired by the fitter";
            return true;
        }
        r["error"] = "predrive start [required]|stop|status|defect ITEM [STATE]|repair ITEM|all";
        return false;
    }
    // trainee actions: check inspect|ok|defect|topup ITEM, check done
    if (a == "status" || a.empty()) { r["predrive"] = status(world); return true; }
    if (!active_) { active_ = true; if (startTime_ < 0) startTime_ = t; }
    if (a == "done") {
        if (!evaluated_) { std::vector<std::string> l; evaluate(world, as, "check declared complete", l); for (auto& x : l) log += (log.empty() ? "" : "\n") + x; }
        done_ = true; doneTime_ = t;
        if (log.empty()) log = "first parade check declared complete";
        if (finishOnDone_) as.finishNow("first parade check completed");
        return true;
    }
    int i = findItem(b);
    if (i < 0) { r["error"] = "no item '" + b + "'"; return false; }
    const CheckItemDef& d = items_[static_cast<std::size_t>(i)];
    ItemState& s = st_[static_cast<std::size_t>(i)];
    auto no = [&](const std::string& k) { r["refused"] = k; r["error"] = refuseText(k); return false; };
    if (a == "inspect") {
        if (s.inspected) { r["already"] = true; return true; }
        std::string why = refuse(d, world);
        if (!why.empty()) return no(why);
        for (auto& o : st_) if (!o.inspected) o.inspectStart = -1;   // one item at a time
        s.inspectStart = t; s.rollS = 0; s.rolled = false;
        log = "check: inspecting " + d.label;
        return true;
    }
    if (a == "ok" || a == "defect") {
        if (!s.inspected) return no("not_inspected");
        if (evaluated_) return no("scored");
        s.mark = a == "ok" ? 1 : 2;
        log = "check: " + d.label + (a == "ok" ? " serviceable" : " DEFECT reported");
        return true;
    }
    if (a == "topup") {
        if (!s.inspected) return no("not_inspected");
        if (s.mark != 2) return no("not_marked");
        std::string state = effState(static_cast<std::size_t>(i), world);
        const CheckState* cs = d.state(state);
        if (!cs || cs->severity == "ok") return no("not_needed");
        if (cs->severity != "topup") return no("fitter");
        if (d.id == "fuel_level") v.setFuel(v.fuelTankLitres());
        plant(world, i, "ok");
        s.rectified = true;
        log = "check: " + d.label + (d.id == "fuel_level" ? " refuelled" : base(d.id) == "tyre" ? " inflated" : " topped up");
        return true;
    }
    r["error"] = "check inspect|ok|defect|topup ITEM, check done";
    return false;
}

void PreDriveCheck::repairAll(World& world) {
    for (std::size_t i = 0; i < items_.size(); ++i) if (st_[i].state != "ok" && items_[i].id != "fuel_level") plant(world, static_cast<int>(i), "ok");
    seized_ = cooked_ = false; oilRunS_ = coolRunS_ = brakeRunS_ = 0;
}

void PreDriveCheck::applyEffects(World& world, double dt, std::vector<std::string>& log) {
    Vehicle& v = *world.vehicles[0];
    Faults& F = v.faults();
    const bool running = v.powertrain().state().running;
    const double speed = v.telemetry().speed;
    // the flags only pre-drive defects set are worked out afresh every tick
    F.batteryFlat = F.lightsFailed = F.indicatorsFailed = F.hornFailed = F.wipersFailed = F.chargingFault = false;
    F.brakeFluidFactor = 1.0; F.handbrakeFactor = 1.0;
    auto has = [&](const char* id, const char* state) { int i = findItem(id); return i >= 0 && st_[static_cast<std::size_t>(i)].state == state; };
    // engine oil: warning lamp, then the engine seizes
    bool oilLow = has("engine_oil", "low"), oilLeak = has("engine_oil", "leak");
    if ((oilLow || oilLeak) && running) oilRunS_ += dt * (oilLeak ? 1.5 : 1.0);
    if (oilLow || oilLeak || seized_) {
        if (oilRunS_ >= kOilWarnS) F.oilPressureWarning = true;
        if (oilRunS_ >= kOilSeizeS && !seized_) {
            seized_ = true;
            world.pushEvent({world.time(), "fault", "engine_seized (run without oil)", 0, 0});
            log.push_back("engine seized: it was run with the oil below MIN");
        }
        if (seized_) F.engineFailure = true;
    }
    // coolant / fan belt: overheating, limp, then a failed head gasket
    bool coolLow = has("coolant", "low"), coolLeak = has("coolant", "leak"), belt = has("fan_belt", "slack");
    if ((coolLow || coolLeak || belt) && running) coolRunS_ += dt * (coolLeak ? 2.0 : belt ? 0.8 : 1.0);
    if (coolLow || coolLeak || belt || cooked_) {
        if (coolRunS_ >= kCoolWarnS) F.overheatWarning = true;
        if (coolRunS_ >= kCoolLimpS) F.powerFactor = std::min(F.powerFactor, 0.5);
        if (coolRunS_ >= kCoolFailS && !cooked_) {
            cooked_ = true;
            world.pushEvent({world.time(), "fault", "engine_failure (overheated)", 0, 0});
            log.push_back("engine failed: it overheated (coolant or fan belt defect)");
        }
        if (cooked_) F.engineFailure = true;
    }
    // brake fluid: a spongy pedal; a leak gets worse while driving
    if (has("brake_fluid", "low")) F.brakeFluidFactor = 0.85;
    if (has("brake_fluid", "leak")) {
        if (speed > 0.5) brakeRunS_ += dt;
        F.brakeFluidFactor = std::max(0.25, 0.8 - 0.55 * brakeRunS_ / 300.0);
    }
    if (has("fuel_leak", "leak")) v.drainFuel(kLeakFuelLps * dt);
    if (has("battery", "flat")) F.batteryFlat = true;
    if (has("battery", "charging")) F.chargingFault = true;
    if (has("brake_test", "pulls")) F.brakeFluidFactor = std::min(F.brakeFluidFactor, 0.6);
    if (has("steering_test", "heavy")) F.steeringAssistLoss = true;
    if (has("parking_brake", "weak")) F.handbrakeFactor = 0.25;
    if (has("lights", "failed")) F.lightsFailed = true;
    if (has("indicators", "failed")) F.indicatorsFailed = true;
    if (has("horn", "failed")) F.hornFailed = true;
    if (has("wipers", "failed")) F.wipersFailed = true;
    // tyres: a cut sidewall bursts after some distance (sooner at speed)
    for (std::size_t i = 0; i < items_.size(); ++i) {
        if (items_[i].wheel < 0 || st_[i].state != "cut") continue;
        cutDist_[i] += speed * dt * (speed > 50 / 3.6 ? kCutBurstM / kCutBurstFastM : 1.0);
        int w = items_[i].wheel;
        if (cutDist_[i] >= kCutBurstM && !v.wheels()[static_cast<std::size_t>(w)].blownOut) {
            v.blowout(w);
            world.pushEvent({world.time(), "fault", "blowout " + std::to_string(w) + " (cut sidewall)", 0, 0});
            log.push_back("tyre burst: " + items_[i].label + " had a cut sidewall");
        }
    }
}

void PreDriveCheck::step(World& world, Assessor& as, std::vector<std::string>& log) {
    if (!enabled()) return;
    const double t = world.time();
    const double dt = std::max(0.0, t - lastT_);
    lastT_ = t;
    Vehicle& v = *world.vehicles[0];
    // inspections in progress complete after their time; moving off cancels them
    for (std::size_t i = 0; i < items_.size(); ++i) {
        ItemState& s = st_[i];
        if (s.inspected || s.inspectStart < 0) continue;
        const double sp = v.telemetry().speed;
        if (items_[i].needs == "rolling") {
            // walking pace for the test time, then a stop: brakes stop promptly and evenly, steering answers
            if (sp > 3.5) { s.inspectStart = -1; continue; }
            if (sp > 0.4) s.rollS += dt;
            if (s.rollS >= items_[i].timeS && sp < 0.2) s.inspected = true;
            continue;
        }
        if (sp > 0.3) { s.inspectStart = -1; continue; }
        if (t - s.inspectStart >= items_[i].timeS) s.inspected = true;
    }
    applyEffects(world, dt, log);
    // the engine started before the checks made with the engine off and cold (stage 3)
    const bool running = v.powertrain().state().running;
    if (running && !prevRunning_ && !startedEarlyScored_ && !evaluated_ && (active_ || required_)) {
        std::string list;
        for (std::size_t i = 0; i < items_.size(); ++i) if (items_[i].needs == "engine_off" && !st_[i].inspected) list += (list.empty() ? "" : ", ") + items_[i].label;
        if (!list.empty()) {
            startedEarlyScored_ = true;
            as.addEvent(t, "predrive", "engine started before the cold-engine checks (" + list + ")", scoring_.startedEarly, false);
        }
    }
    prevRunning_ = running;
    // move-off: the check is scored if it was running, required, or defects were planted
    if (!movedOff_ && (v.telemetry().speed > scoring_.moveOffKph / 3.6 || (v.position() - startPos_).length() > scoring_.moveOffM)) {
        movedOff_ = true;
        bool planted = false;
        for (auto& s : st_) planted = planted || s.state != "ok";
        if (!evaluated_ && (active_ || required_ || planted)) evaluate(world, as, "moved off", log);
        if (!droveUnfitScored_) {
            std::string list;
            for (std::size_t i = 0; i < items_.size(); ++i) {
                const CheckState* cs = items_[i].state(st_[i].state);
                if (cs && cs->severity == "unfit" && st_[i].mark == 2) list += (list.empty() ? "" : ", ") + items_[i].label;
            }
            if (!list.empty()) {
                droveUnfitScored_ = true;
                as.addEvent(t, "predrive", "drove a vehicle reported unfit (" + list + ")", scoring_.droveUnfit, scoring_.droveUnfitCritical);
            }
        }
    }
}

void PreDriveCheck::evaluate(World& world, Assessor& as, const std::string& why, std::vector<std::string>& log) {
    if (evaluated_) return;
    evaluated_ = true;
    const double t = world.time();
    int inspected = 0, notInspected = 0, found = 0, missed = 0, falseReports = 0, notTopped = 0, defects = 0;
    std::string missedList;
    for (std::size_t i = 0; i < items_.size(); ++i) {
        const CheckItemDef& d = items_[i];
        const ItemState& s = st_[i];
        std::string state = effState(i, world);
        // a fresh leak under the vehicle that comes from another item (oil, coolant, brake fluid) is scored on that item;
        // spotting it here is right, never a false report, and missing it is not penalised twice
        if (d.id == "fuel_leak" && s.state == "ok" && state != "ok") {
            if (s.inspected) ++inspected; else ++notInspected;
            continue;
        }
        const CheckState* cs = d.state(state);
        std::string sev = cs ? cs->severity : "ok";
        bool defect = sev != "ok" || s.rectified;   // a topped-up item was a defect the trainee found
        if (defect) ++defects;
        if (s.inspected) ++inspected; else ++notInspected;
        if (defect && s.mark == 2) {
            ++found;
            if (sev == "topup" && !s.rectified) {
                ++notTopped;
                as.addEvent(t, "predrive", d.label + " reported but not topped up before driving", scoring_.notTopped, false);
            }
        } else if (defect) {
            ++missed; missedList += (missedList.empty() ? "" : ", ") + d.label;
            bool unfit = sev == "unfit";
            as.addEvent(t, "predrive", "defect missed on the first parade check: " + d.label + " " + (cs ? cs->label : state),
                        unfit ? scoring_.missedUnfit : scoring_.missed, unfit && scoring_.missedUnfitCritical);
        } else if (s.mark == 2) {
            ++falseReports;
            as.addEvent(t, "predrive", "reported a defect that is not there: " + d.label, scoring_.falseReport, false);
        }
    }
    if (required_) {
        if (inspected == 0) as.addEvent(t, "predrive", "moved off without a first parade check", scoring_.noCheck, scoring_.noCheckCritical);
        else if (notInspected > 0)
            as.addEvent(t, "predrive", std::to_string(notInspected) + " item(s) not checked on the first parade",
                        std::min(scoring_.notCheckedCap, scoring_.notChecked * notInspected), false);
    }
    Json m = Json::object();
    m["drill"] = drill_; m["items"] = static_cast<int>(items_.size()); m["inspected"] = inspected;
    m["defects"] = defects; m["found"] = found; m["missed"] = missed; m["false_reports"] = falseReports; m["not_topped_up"] = notTopped;
    m["duration_s"] = std::round((t - std::max(0.0, startTime_)) * 10) / 10;
    m["scored_when"] = why;
    as.setMetric("predrive", m);
    char b[300];
    std::snprintf(b, sizeof b, "first parade check scored (%s): %d of %d items checked, %d of %d defects found%s%s", why.c_str(), inspected,
                  static_cast<int>(items_.size()), found, defects, missed ? ", missed: " : "", missedList.c_str());
    log.push_back(b);
}

Json PreDriveCheck::status(const World& world) const {
    Json j = Json::object();
    j["enabled"] = enabled(); j["active"] = active_; j["required"] = required_; j["drill"] = drill_;
    j["evaluated"] = evaluated_; j["done"] = done_;
    if (world.vehicles.empty()) return j;
    const Vehicle& v = *world.vehicles[0];
    const double t = world.time();
    Json items = Json::array();
    int planted = 0;
    for (std::size_t i = 0; i < items_.size(); ++i) {
        const CheckItemDef& d = items_[i];
        const ItemState& s = st_[i];
        Json o = Json::object();
        std::string state = effState(i, world);
        const CheckState* cs = d.state(state);
        o["id"] = d.id; o["label"] = d.label; o["letter"] = letter(d); o["group"] = d.group; o["where"] = d.where;
        o["state"] = state; o["severity"] = cs ? cs->severity : "ok"; o["state_label"] = cs ? cs->label : state;
        o["inspected"] = s.inspected; o["progress"] = std::round(inspectProgress(static_cast<int>(i), t) * 100) / 100;
        o["mark"] = s.mark == 1 ? "ok" : s.mark == 2 ? "defect" : "";
        o["rectified"] = s.rectified;
        if (d.wheel >= 0) o["wheel"] = d.wheel;
        Json sts = Json::array();
        for (std::size_t k = 1; k < d.states.size(); ++k) sts.push(d.states[k].id);
        o["states"] = sts;
        if (d.underX != 0) o["under_x"] = d.underX;
        if (state != "ok") ++planted;
        items.push(o);
    }
    j["items"] = items;
    j["defects"] = planted;
    j["fuel_l"] = std::round(v.fuelLitres() * 10) / 10; j["tank_l"] = v.fuelTankLitres();
    j["fuel_rate"] = v.fuelRate(); j["airlock"] = v.fuelAirlocked();
    return j;
}

std::pair<std::string, std::vector<std::string>> PreDriveCheck::reading(const std::string& id, const World& world) const {
    int i = findItem(id);
    if (i < 0 || world.vehicles.empty()) return {"", {}};
    const CheckItemDef& d = items_[static_cast<std::size_t>(i)];
    const Vehicle& v = *world.vehicles[0];
    std::string state = effState(static_cast<std::size_t>(i), world);
    if (d.id == "fuel_leak" && state == "leak" && st_[static_cast<std::size_t>(i)].state != "leak") return {"check.read.fuel_leak.fluid", {}};
    char a[32], b2[32], c[32];
    if (d.id == "fuel_level") {
        double f = v.fuelLitres() / std::max(1.0, v.fuelTankLitres());
        state = f < 0.25 ? "low" : "ok";
        int eighths = static_cast<int>(std::round(f * 8));
        if (eighths <= 0) std::snprintf(a, sizeof a, "E"); else if (eighths >= 8) std::snprintf(a, sizeof a, "F");
        else if (eighths % 4 == 0) std::snprintf(a, sizeof a, "%d/2", eighths / 4);
        else if (eighths % 2 == 0) std::snprintf(a, sizeof a, "%d/4", eighths / 2);
        else std::snprintf(a, sizeof a, "%d/8", eighths);
        std::snprintf(b2, sizeof b2, "%.0f", v.fuelLitres()); std::snprintf(c, sizeof c, "%.0f", v.fuelTankLitres());
        return {"check.read.fuel_level." + state, {a, b2, c}};
    }
    if (d.wheel >= 0) {
        std::snprintf(a, sizeof a, "%.0f", v.wheelPressureKpa(d.wheel)); std::snprintf(b2, sizeof b2, "%.0f", v.wheelSpecKpa(d.wheel));
        return {"check.read.tyre." + state, {a, b2}};
    }
    return {"check.read." + base(d.id) + "." + state, {}};
}

std::uint64_t PreDriveCheck::stateHash() const {
    std::uint64_t h = 1469598103934665603ull;
    auto mix = [&](std::uint64_t x) { h ^= x; h *= 1099511628211ull; };
    for (auto& s : st_) { for (char ch : s.state) mix(static_cast<unsigned char>(ch)); mix(static_cast<std::uint64_t>(s.mark)); mix(s.inspected); mix(s.rectified); }
    mix(evaluated_); mix(seized_); mix(cooked_);
    return h;
}

}  // namespace ids
