#include "ids/session.h"
#include <cstdio>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <sstream>
#include "ids/station_net.h"

namespace ids {

static double steadyNow() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Resolves a driver's lesson reference in a shared lesson: a plain id from <data>/lessons, or a path.
static std::string driverLessonPath(const std::string& ref, const std::string& dataDir) {
    if (ref.find('/') == std::string::npos && ref.find('\\') == std::string::npos) {
        std::string id = ref;
        if (id.size() > 5 && id.substr(id.size() - 5) == ".json") id = id.substr(0, id.size() - 5);
        return dataDir + "/lessons/" + id + ".json";
    }
    if (!ref.empty() && (ref[0] == '/' || (ref.size() > 1 && ref[1] == ':'))) return ref;
    return dataDir + "/" + ref;
}

bool Session::load(const std::string& path, const std::string& dir, std::string* error) {
    try {
        Json j = Json::loadFile(path);
        std::vector<std::unique_ptr<DriverSlot>> extra;
        std::vector<std::string> labels;
        Lesson first;
        bool isShared = j.has("drivers") && j["drivers"].size() > 0;
        if (isShared) {
            const auto& drivers = j["drivers"].items();
            if (drivers.size() > 16) throw std::runtime_error("a shared session supports at most 16 drivers");
            for (std::size_t i = 0; i < drivers.size(); ++i) {
                const Json& d = drivers[i];
                std::string ref = d.get("lesson", "");
                if (ref.empty()) throw std::runtime_error("shared lesson: driver " + std::to_string(i + 1) + " has no lesson");
                Lesson L = Lesson::loadFile(driverLessonPath(ref, dir), dir);
                if (d.has("vehicle")) L.vehiclePath = dir + "/" + d.get("vehicle", "");
                if (i > 0 && L.mapPath != first.mapPath)
                    throw std::runtime_error("shared lesson: every driver's lesson must use the same map (" + L.id + " uses " + L.mapPath + ")");
                labels.push_back(d.get("label", ("Station " + std::to_string(i + 1)).c_str()));
                if (i == 0) first = std::move(L);
                else { auto ds = std::make_unique<DriverSlot>(); ds->lesson = std::move(L); extra.push_back(std::move(ds)); }
            }
        } else {
            first = Lesson::loadFile(path, dir);
            labels.push_back("Station 1");
        }
        // keep trainee tags of slots that still exist
        for (std::size_t i = 0; i < extra.size() && i < extra_.size(); ++i) { extra[i]->traineeId = extra_[i]->traineeId; extra[i]->traineeName = extra_[i]->traineeName; extra[i]->exam = extra_[i]->exam; }
        lessonPath = path; dataDir = dir;
        lesson = std::move(first);
        extra_ = std::move(extra);
        slotLabels_ = labels;
        shared = isShared;
        sharedId = isShared ? j.get("id", "shared") : std::string();
        sharedTitle = isShared ? j["title"].str(sharedId) : std::string();
        trafficCfg_ = TrafficConfig::fromJson(j["traffic"]);
        interactionRules_ = InteractionRules::fromJson(j["interaction"]);
        convoyCfg_ = ConvoyConfig{};
        if (j.has("convoy")) {
            if (!isShared) throw std::runtime_error("convoy: only a shared lesson (with \"drivers\") can have a convoy block");
            const Json& cj = j["convoy"];
            std::string ref = cj.has("route_lesson") ? cj.get("route_lesson", "") : j["drivers"].items().front().get("lesson", "");
            std::vector<Vec3> route;
            if (!cj.has("path")) {
                Json rl = Json::loadFile(driverLessonPath(ref, dir));
                const Json& legs = rl["autodriver"];
                if (legs.size() > 0) for (auto& p : legs[0]["path"].items()) route.push_back({p[0].num(), p[1].num(), 0});
            }
            convoyCfg_ = ConvoyConfig::fromJson(cj, route);
            int n = 1 + static_cast<int>(extra_.size());
            for (int i = 0; i < n; ++i)
                if (convoyCfg_.memberOfSlot(i) < 0) throw std::runtime_error("convoy: driver " + std::to_string(i + 1) + " (slot " + std::to_string(i) + ") is not a convoy member");
            for (auto& m : convoyCfg_.members)
                if (!m.ai && (m.slot < 0 || m.slot >= n)) throw std::runtime_error("convoy: member slot " + std::to_string(m.slot) + " has no driver");
        }
        sharedEnv_ = isShared ? j["environment"] : Json();
        sharedCond_ = isShared ? j["conditions"] : Json();
        Environment::fromJson(isShared && sharedEnv_.isObject() ? sharedEnv_ : lesson.environment);   // validate before use
        controlRules_ = ControlRules::fromJson(j["controls"]);
        reset();
        return true;
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
}

std::string Session::slotLabel(int slot) const {
    return slot >= 0 && slot < static_cast<int>(slotLabels_.size()) ? slotLabels_[static_cast<std::size_t>(slot)] : "Station " + std::to_string(slot + 1);
}

void Session::reset() {
    const int N = slots();
    ExternalPhysics* external = world.external;   // survives reloads; re-attached once the start state is built
    world = World{};
    world.terrain.load(lesson.map);
    env = Environment::fromJson(sharedEnv_.isObject() ? sharedEnv_ : lesson.environment);
    if (lesson.wet || world.terrain.globalWet()) { env.wetness = 1.0; env.roadDries = false; }   // fixed wet-pad lessons and maps
    applyEnvironmentToWorld();
    std::vector<VehicleProfile> profs;
    for (int i = 0; i < N; ++i) profs.push_back(VehicleProfile::loadFile(lessonOf(i).vehiclePath));
    std::vector<ConvoySystem::Pose> convoyStart;
    if (convoyCfg_.enabled) {
        // convoy: every trainee starts in their place in the line, on the convoy route
        std::vector<double> lengths;
        for (auto& p : profs) lengths.push_back(p.length);
        convoyStart = ConvoySystem::startPoses(convoyCfg_, lengths);
    }
    for (int i = 0; i < N; ++i) {
        const Lesson& L = lessonOf(i);
        if (!convoyStart.empty()) world.addVehicle(profs[static_cast<std::size_t>(i)], convoyStart[static_cast<std::size_t>(i)].x, convoyStart[static_cast<std::size_t>(i)].y, convoyStart[static_cast<std::size_t>(i)].yaw);
        else world.addVehicle(profs[static_cast<std::size_t>(i)], L.startX, L.startY, deg2rad(L.startHeadingDeg));
    }
    bool anyPayload = false;
    for (int i = 0; i < N; ++i) {
        const TrailerSetup& T = lessonOf(i).trailer;
        if (!T.present) continue;
        Vehicle& v = *world.vehicles[static_cast<std::size_t>(i)];
        v.attachTrailer(VehicleProfile::loadFile(T.vehiclePath), world.terrain, T.coupled, T.x, T.y, deg2rad(T.headingDeg), T.kingpinHeight);
        HitchState& h = v.hitch();
        if (T.linesConnected >= 0) h.linesConnected = T.linesConnected == 1;
        if (T.trailerBrake >= 0) h.trailerBrake = T.trailerBrake == 1;
        if (T.legsDown >= 0) h.legs = h.legsTarget = T.legsDown == 1 ? 1.0 : 0.0;
        if (T.payloadKg > 0) { v.trailer()->setPayload(T.payloadKg); anyPayload = true; }
    }
    if (!shared && lesson.recovery.isObject()) {
        std::string e;
        if (!world.recovery.setup(lesson.recovery, world, dataDir, 0, &e)) logLine(0, "recovery setup failed: " + e);
    }
    for (int i = 0; i < N; ++i) if (lessonOf(i).payloadKg > 0) { world.vehicles[static_cast<std::size_t>(i)]->setPayload(lessonOf(i).payloadKg); anyPayload = true; }
    if (anyPayload) {
        // let the suspension settle under the load before the clock starts
        DriverInputs hold; hold.brake = 1; hold.handbrake = 1;
        std::vector<DriverInputs> holds(static_cast<std::size_t>(N), hold);
        for (int i = 0; i < 100; ++i) world.tick(holds);
        for (auto& v : world.vehicles) v->drainHitchEvents();
        world.resetClock();
    }
    for (int i = 0; i < N; ++i) {
        if (!lessonOf(i).engineRunning) continue;
        Vehicle& v = *world.vehicles[static_cast<std::size_t>(i)];
        const VehicleProfile& prof = profs[static_cast<std::size_t>(i)];
        auto& st = v.powertrain().state();
        st.running = true; st.ignition = true; st.engineOmega = prof.engine.idleRpm * 2 * kPi / 60; st.engineRpm = prof.engine.idleRpm;
        if (prof.gearbox.type == TransmissionType::Automatic) st.autoMode = 'P';
    }
    world.external = external;
    for (int i = 0; i < N; ++i) for (auto& s : lessonOf(i).scripted) s.fired = false;
    for (int i = 0; i < N; ++i) { assessorOf(i).setVehicle(i); assessorOf(i).begin(lessonOf(i), world); }
    // AI traffic is placed after the trainee vehicles so it starts clear of them
    if (trafficCfg_.enabled) traffic.init(trafficCfg_, world); else traffic.clear();
    if (convoyCfg_.enabled) convoy.begin(convoyCfg_, world, traffic); else convoy.clear();
    {
        std::vector<const Lesson*> ls;
        for (int i = 0; i < N; ++i) ls.push_back(&lessonOf(i));
        hazards.begin(ls, world);
    }
    // fuel at the start: "fuel": {"fraction": 0.5} or {"litres": 20}, "rate" speeds use up for drills
    for (int i = 0; i < N; ++i) {
        const Json& fj = lessonOf(i).fuel;
        Vehicle& v = *world.vehicles[static_cast<std::size_t>(i)];
        if (fj.has("litres")) v.setFuel(fj.get("litres", v.fuelTankLitres()));
        else if (fj.has("fraction")) v.setFuel(v.fuelTankLitres() * fj.get("fraction", 1.0));
        v.setFuelRate(fj.get("rate", 1.0));
    }
    starved_.assign(static_cast<std::size_t>(N), false);
    std::string predriveErr;
    predrive.clear();
    if (!shared) predrive.setup(lesson.predrive.isObject() ? lesson.predrive : Json::object(), world, dataDir, &predriveErr);
    interact_.assign(static_cast<std::size_t>(N), InteractionAssessor{});
    for (int i = 0; i < N; ++i) interact_[static_cast<std::size_t>(i)].begin(interactionRules_, i);
    cond_.assign(static_cast<std::size_t>(N), ConditionsAssessor{});
    condRules_.clear();
    for (int i = 0; i < N; ++i) {
        condRules_.push_back(ConditionsRules::fromJson(sharedCond_.isObject() ? sharedCond_ : lessonOf(i).conditions));
        cond_[static_cast<std::size_t>(i)].begin(condRules_.back(), i);
    }
    // four-wheel drive: selector position at the start ("four_wd": {"start": "4H"}) and its scoring
    fourWd_.assign(static_cast<std::size_t>(N), FourWdMonitor{});
    for (int i = 0; i < N; ++i) {
        FourWdRules fr = FourWdRules::fromJson(lessonOf(i).fourWd);
        Vehicle& v = *world.vehicles[static_cast<std::size_t>(i)];
        if (!fr.start.empty() && v.profile().transfer.present) {
            int m = v.profile().transfer.modeFromName(fr.start);
            if (m >= 0) v.setTransferMode(m);
        }
        fourWd_[static_cast<std::size_t>(i)].begin(fr, i);
    }
    controlMon_.assign(static_cast<std::size_t>(N), ControlMonitor{});
    for (int i = 0; i < N; ++i) controlMon_[static_cast<std::size_t>(i)].begin(controlRules_, i);
    paused = false; emergencyStop = false; inputFault = false;
    for (auto& e : extra_) e->inputFault = false;
    log.clear(); recCommands_.clear(); seq_ = 0;
    recInputs_.assign(static_cast<std::size_t>(N), {});
    lastRecorded_.assign(static_cast<std::size_t>(N), std::string());
    lastIn_.assign(static_cast<std::size_t>(N), DriverInputs{});
    recordingCache_.assign(static_cast<std::size_t>(N), std::string());
    stations_.resize(static_cast<std::size_t>(N));
    ++generation_;
    if (shared) {
        logLine(0, "shared session '" + sharedId + "' loaded with " + std::to_string(N) + " driver" + (N > 1 ? "s" : ""));
        for (int i = 0; i < N; ++i)
            logLine(0, "[" + slotLabel(i) + "] lesson '" + lessonOf(i).id + "' with vehicle '" + profs[static_cast<std::size_t>(i)].id + "'");
    } else {
        logLine(0, "lesson '" + lesson.id + "' loaded with vehicle '" + profs[0].id + "' (" + profs[0].validationStatus.substr(0, 40) + ")");
    }
    if (!env.isDefault()) logLine(0, "conditions: " + env.summary());
    if (!world.terrain.controls().empty()) {
        const auto& tc = world.terrain.controls();
        logLine(0, "road controls: " + std::to_string(tc.count(ControlKind::Signal)) + " signal heads in " + std::to_string(tc.groups().size()) +
                   " groups, " + std::to_string(tc.count(ControlKind::Stop)) + " STOP, " + std::to_string(tc.count(ControlKind::GiveWay)) + " GIVE WAY, " +
                   std::to_string(tc.count(ControlKind::NoEntry)) + " NO ENTRY, " + std::to_string(tc.count(ControlKind::SpeedLimit)) + " speed-limit signs, " +
                   std::to_string(tc.count(ControlKind::PedCrossing)) + " crossings");
    }
    if (convoy.enabled()) {
        const auto& cc = convoy.config();
        int ai = 0; for (auto& m : cc.members) ai += m.ai;
        char b[200]; std::snprintf(b, sizeof b, "convoy: %d vehicles (%d AI), %.0f m route, %g km/h (max %g), spacing %g-%g m, %d halts, moves off at %g s",
                                   static_cast<int>(cc.members.size()), ai, convoy.routeLength(), cc.speedKph, cc.maxKph, cc.minGap, cc.maxGap, static_cast<int>(cc.halts.size()), cc.startDelay);
        logLine(0, b);
    }
    if (!hazards.empty()) {
        int n[5] = {0, 0, 0, 0, 0};
        for (auto& h : hazards.hazards()) {
            const std::string& ty = h.spec.type;
            ++n[ty == "pedestrian" ? 0 : ty == "goats" ? 1 : ty == "cattle" ? 2 : ty == "pothole" ? 3 : 4];
        }
        char b[200]; std::snprintf(b, sizeof b, "hazards: %d pedestrian, %d goats, %d cattle, %d pothole, %d checkpoint", n[0], n[1], n[2], n[3], n[4]);
        logLine(0, b);
    }
    if (!world.terrain.water().empty()) logLine(0, "water crossings: " + std::to_string(world.terrain.water().size()));
    if (env.floodM > 0 && !world.terrain.hasDrainage()) logLine(0, "flood stage set, but this map has no drainage data (rebuild it from OpenStreetMap with SRTM): no flood water");
    if (!predriveErr.empty()) logLine(0, predriveErr);
    if (predrive.required()) logLine(0, "first parade check required before driving (" + predrive.drill() + ", " + std::to_string(predrive.items().size()) + " items)");
    if (traffic.enabled() && trafficCfg_.enabled)
        logLine(0, "traffic: " + std::to_string(traffic.vehicles().size()) + " vehicles, " + std::to_string(traffic.pedestrians().size()) + " pedestrians (seed " + std::to_string(trafficCfg_.seed) + ")");
}

bool Session::finished() const {
    for (int i = 0; i < slots(); ++i) if (!assessorOf(i).finished()) return false;
    return true;
}

// Pushes the environment into the physics (grip, standing water) and the AI traffic.
void Session::applyEnvironmentToWorld() {
    world.terrain.setWetness(env.wetness);
    world.terrain.setWaterFilm(env.waterFilmMm());
    world.terrain.setSeason(env.season);
    world.terrain.setFloodStage(env.floodM);
    TrafficConditions tc;
    double vis = env.visibilityM(), day = env.daylight();
    double seeing = vis;
    if (day < 0.4) { double k = day / 0.4; seeing = std::min(seeing, 70.0 + (2000.0 - 70.0) * k * k); }   // dipped headlights
    double w = clamp(env.wetness * 1.25, 0.0, 1.0);
    if (seeing < 5000) tc.maxSpeed = Environment::stoppingSpeedKph(seeing, lerp(6.0, 4.0, w), 1.2) / 3.6;
    tc.speedScale = 1.0 - 0.18 * clamp(env.rain, 0.0, 1.0);
    if (env.floodM > 0 && world.terrain.hasDrainage()) tc.speedScale *= 0.8;   // flood season: traffic goes carefully
    tc.headwayScale = 1.0 + 0.5 * w + (vis < 300 ? 0.5 : 0.0);
    tc.cornerScale = 1.0 - 0.3 * w;
    tc.decelScale = 1.0 - 0.2 * w;
    tc.headlights = env.headlightsRequired() || day < 0.6 || vis < 1000;
    traffic.setConditions(tc);
}

DriverConditions Session::driverConditions(int slot) const {
    if (slot < 0 || slot >= slots()) return DriverConditions{};
    DriverConditions d = condRules_.empty() ? DriverConditions{} : ConditionsAssessor::recommended(conditionsRulesOf(slot), env, world, slot);
    // Water on the road ahead (fords, flood water): slow gently (1.2 m/s2) to walking pace before it,
    // so there is no bow wave over the air intake (docs/OFFROAD.md, docs/SEASONS.md).
    if (world.terrain.hasWater() && slot < static_cast<int>(world.vehicles.size())) {
        const Vehicle& v = *world.vehicles[static_cast<std::size_t>(slot)];
        Vec3 p = v.position(), f = v.frame().c0;
        double fl = std::hypot(f.x, f.y);
        if (fl > 1e-6) {
            f.x /= fl; f.y /= fl;
            double spd = std::max(0.0, v.telemetry().forwardSpeed);
            double look = std::max(30.0, spd * spd / (2 * 1.2) + 15.0);
            for (double a = -2.0; a <= look; a += 2.0)
                if (world.terrain.waterDepth(p.x + f.x * a, p.y + f.y * a) > 0.05) { d.maxKph = std::min(d.maxKph, 7.0); break; }
        }
    }
    return d;
}

void Session::logLine(double t, const std::string& s) {
    char b[32]; std::snprintf(b, sizeof b, "[%8.2f] ", t);
    log.push_back(b + s);
}

void Session::applyScripted() {
    double t = world.time();
    for (int i = 0; i < slots(); ++i) {
        Vec3 p = world.vehicles[static_cast<std::size_t>(i)]->position();
        for (auto& s : lessonOf(i).scripted) {
            if (s.fired) continue;
            bool go = (s.atTime >= 0 && t >= s.atTime) || (s.hasArea && s.area.contains(p.x, p.y));
            if (go) {
                s.fired = true;
                logLine(t, (shared ? "[" + slotLabel(i) + "] " : std::string()) + "scripted event '" + s.id + "': " + s.command);
                // Scripted commands are deterministic functions of state, so they are not recorded.
                command(std::string(i > 0 ? "@" + std::to_string(i) + " " : "") + "__scripted " + s.command);
            }
        }
    }
}

void Session::tick(const DriverInputs& rawIn) {
    std::vector<DriverInputs> in = lastIn_;
    if (in.empty()) in.resize(1);
    in[0] = rawIn;
    tickAll(in);
}

void Session::tickAll(const std::vector<DriverInputs>& rawIn) {
    if (paused || finished()) return;
    // Apply instructor commands queued from the network at a tick boundary (deterministic).
    for (auto& c : pending_) command(c);
    pending_.clear();

    const int N = slots();
    std::vector<DriverInputs> in(static_cast<std::size_t>(N));
    for (int i = 0; i < N; ++i) {
        auto ui = static_cast<std::size_t>(i);
        DriverInputs d = ui < rawIn.size() ? rawIn[ui] : lastIn_[ui];
        if (N > 1 && assessorOf(i).finished()) {
            // a trainee who has finished stays parked while the others carry on
            d.throttle = 0; d.brake = 1; d.handbrake = 1; d.clutch = 1;
        }
        if (inputFaultOf(i)) { d.throttle = 0; d.brake = std::max(d.brake, 0.5); d.clutch = 1; }
        // Record only changed inputs.
        Json ij = d.toJson();
        std::string dump = ij.dump();
        if (dump != lastRecorded_[ui]) { recInputs_[ui].push_back({world.tickCount(), ij}); lastRecorded_[ui] = dump; }
        lastIn_[ui] = d;
        in[ui] = d;
    }

    applyScripted();
    env.step(World::kControlDt);
    applyEnvironmentToWorld();
    if (!hazards.empty()) hazards.readHits(world);
    if (convoy.enabled()) {
        const std::string before = convoy.state();
        convoy.step(world, traffic);
        const std::string now = convoy.state();
        if (now != before) {
            const char* text = now == "moving" ? (before == "forming_up" ? "convoy moving off" : "convoy moving on")
                             : now == "at_halt" ? "convoy halted at a halt point" : now == "halted" ? "convoy halted by order" : "convoy lead at the debus point";
            logLine(world.time(), text);
        }
    }
    traffic.update(world);
    if (!hazards.empty()) hazards.step(world);
    world.tick(in);
    auto ev = world.drainEvents();
    for (auto& e : ev) {
        if (e.type == "fault") continue;   // already logged as the instructor or scripted command
        char b[200]; std::snprintf(b, sizeof b, "%s%s: %s (%.2f)", shared ? ("[" + slotLabel(e.vehicle) + "] ").c_str() : "", e.type.c_str(), e.detail.c_str(), e.value);
        logLine(e.time, b);
    }
    // an engine starved of fuel stops like a fault (fault_response rules with "event": "any" score the stop)
    for (int i = 0; i < N && static_cast<std::size_t>(i) < starved_.size(); ++i) {
        const Vehicle& v = *world.vehicles[static_cast<std::size_t>(i)];
        bool st = v.fuelStarved();
        if (st && !starved_[static_cast<std::size_t>(i)]) {
            logLine(world.time(), (shared ? "[" + slotLabel(i) + "] " : std::string()) + (v.fuelLitres() <= 0 ? "out of fuel: the engine stopped" : "fuel system airlocked: bleed it before restarting"));
            world.pushEvent({world.time(), "fault", "fuel_starvation", 0, i});
        }
        starved_[static_cast<std::size_t>(i)] = st;
    }
    std::vector<TrafficNotice> notices = traffic.drainNotices();
    bool interactions = traffic.enabled() || N > 1;
    for (int i = 0; i < N; ++i) {
        Assessor& a = assessorOf(i);
        bool wasFinished = a.finished();
        std::size_t before = a.events().size();
        if (i == 0 && predrive.enabled()) {
            std::vector<std::string> pl;
            predrive.step(world, a, pl);
            for (auto& l : pl) logLine(world.time(), l);
        }
        if (!hazards.empty()) {
            // before the rule list, so a checkpoint run or a struck pedestrian is named before the collision ends the lesson
            std::vector<std::string> hl;
            hazards.assess(world, i, a, hl);
            for (auto& l : hl) log.push_back(shared ? l.substr(0, 11) + "[" + slotLabel(i) + "] " + l.substr(11) : l);
        }
        a.update(world, ev);
        if (interactions) {
            interact_[static_cast<std::size_t>(i)].setHeadwayScale(ConditionsAssessor::headwayScale(condRules_[static_cast<std::size_t>(i)], env));
            interact_[static_cast<std::size_t>(i)].update(world, traffic, notices, a);
        }
        cond_[static_cast<std::size_t>(i)].update(world, traffic, env, a);
        if (interactions) interact_[static_cast<std::size_t>(i)].update(world, traffic, notices, a);
        controlMon_[static_cast<std::size_t>(i)].update(world, a);
        fourWd_[static_cast<std::size_t>(i)].update(world, ev, a);
        if (convoy.enabled()) convoy.assess(world, i, a, lessonOf(i).timeLimit);
        for (std::size_t k = before; k < a.events().size(); ++k) {
            const auto& e = a.events()[k];
            char b[260]; std::snprintf(b, sizeof b, "%sSCORE %s: %s (-%.1f%s)", shared ? ("[" + slotLabel(i) + "] ").c_str() : "", e.rule.c_str(), e.message.c_str(), e.penalty, e.critical ? ", CRITICAL" : "");
            logLine(e.time, b);
        }
        if (shared && !wasFinished && a.finished()) logLine(world.time(), "[" + slotLabel(i) + "] lesson finished: " + a.finishReason());
    }
    if (finished()) logLine(world.time(), shared ? "shared session finished" : "lesson finished: " + assessor.finishReason());
}

double Session::advisorySpeed(int slot, const std::vector<Vec3>& path, std::size_t from, bool* urgent) const {
    if (urgent) *urgent = false;
    double cap = 1e9;
    if (traffic.enabled()) cap = traffic.advisorySpeed(world, slot, path, from, urgent);
    if (convoy.enabled()) cap = std::min(cap, convoy.advisorySpeed(world, slot));
    if (!hazards.empty()) {
        bool u = false;
        double c = hazards.advisorySpeed(world, slot, &u);
        if (c < cap) { cap = c; if (urgent) *urgent = u; }
    }
    if (slot >= 0 && static_cast<std::size_t>(slot) < controlMon_.size()) {
        bool u = false;
        double c2 = controlMon_[static_cast<std::size_t>(slot)].advisorySpeed(world, path, from, &u);
        if (c2 < cap) { cap = c2; if (urgent) *urgent = u; }
    }
    return cap;
}

void Session::setInputFault(int slot, bool lost) {
    if (slot < 0 || slot >= slots()) return;
    bool& f = slot == 0 ? inputFault : extra_[static_cast<std::size_t>(slot - 1)]->inputFault;
    if (lost != f) logLine(world.time(), (shared ? "[" + slotLabel(slot) + "] " : std::string()) + (lost ? "input device lost: controlled stop engaged" : "input device restored"));
    f = lost;
}

Json Session::command(const std::string& rawCmd) {
    // "@N <command>" addresses driver slot N of a shared session
    if (!rawCmd.empty() && rawCmd[0] == '@') {
        std::size_t sp = rawCmd.find(' ');
        int slot = std::atoi(rawCmd.substr(1, sp == std::string::npos ? std::string::npos : sp - 1).c_str());
        std::string rest = sp == std::string::npos ? std::string() : rawCmd.substr(sp + 1);
        if (slot < 0 || slot >= slots()) { Json r = Json::object(); r["ok"] = false; r["error"] = "no such driver slot"; return r; }
        return commandForSlot(rest, slot);
    }
    return commandForSlot(rawCmd, 0);
}

Json Session::commandForSlot(const std::string& rawCmd, int slot) {
    std::string cmdLine = rawCmd;
    bool scripted = false;
    if (cmdLine.rfind("__scripted ", 0) == 0) { scripted = true; cmdLine = cmdLine.substr(11); }
    std::istringstream is(cmdLine);
    std::string c; is >> c;
    Json r = Json::object(); r["ok"] = true; r["command"] = cmdLine;
    Vehicle& v = *world.vehicles[static_cast<std::size_t>(slot)];
    Assessor& as = assessorOf(slot);
    double t = world.time();
    bool affectsSim = true;
    if (c == "pause") { paused = true; affectsSim = false; }
    else if (c == "resume") { paused = false; emergencyStop = false; affectsSim = false; }
    else if (c == "estop") { paused = true; emergencyStop = true; affectsSim = false; }
    else if (c == "status") { affectsSim = false; }
    else if (c == "reset") { reset(); r["reset"] = true; return r; }
    else if (c == "fault") {
        std::string f; is >> f;
        if (f == "brake_fade") {
            // brake_fade K [RAMP_S]: brakes keep K of their effect, at once or growing over RAMP_S seconds
            double k = 0.4, ramp = 0; is >> k; if (!(is >> ramp)) ramp = 0;
            Faults& F = v.faults();
            F.brakeFadeTarget = clamp(k, 0.0, 1.0); F.brakeFadeRamp = std::max(0.0, ramp);
            if (F.brakeFadeRamp <= 0) F.brakeFade = F.brakeFadeTarget;
        }
        else if (f == "blowout") { int i = 0; is >> i; if (i < 0 || i >= static_cast<int>(v.wheels().size())) { r["ok"] = false; r["error"] = "no such wheel"; } else v.blowout(i); }
        else if (f == "engine_failure") v.faults().engineFailure = true;
        else if (f == "stuck_throttle") { double k = 0.5; if (!(is >> k)) k = 0.5; v.faults().stuckThrottle = clamp(k, 0.05, 1.0); }
        else if (f == "power_loss") { double k = 0.4; if (!(is >> k)) k = 0.4; v.faults().powerFactor = clamp(k, 0.0, 1.0); }
        else if (f == "brake_failure") v.faults().brakeFailure = true;
        else if (f == "engine_stall") v.faults().engineStall = true;
        else if (f == "puncture") { int i = 0; is >> i; v.puncture(i); }
        else if (f == "assist_loss") v.faults().steeringAssistLoss = true;
        else if (f == "abs_failure") v.faults().absFailure = true;
        else if (f == "oil_warning") v.faults().oilPressureWarning = true;
        else if (f == "overheat") v.faults().overheatWarning = true;
        else { r["ok"] = false; r["error"] = "unknown fault " + f; }
        // lets "fault_response" rules with "event": "any" score faults the instructor injects
        if (r["ok"].boolean()) world.pushEvent({t, "fault", cmdLine.substr(6), 0, slot});
    }
    else if (c == "clear_faults") { v.repair(); if (slot == 0) predrive.repairAll(world); }
    else if (c == "fuel") {
        // fuel LITRES | full | N% | rate K | bleed  (docs/PREDRIVE.md)
        std::string a; is >> a;
        if (a == "full") v.setFuel(v.fuelTankLitres());
        else if (a == "bleed") v.bleedFuel();
        else if (a == "rate") { double k = 1; if (!(is >> k) || k < 0) { r["ok"] = false; r["error"] = "fuel rate K"; } else v.setFuelRate(k); }
        else if (!a.empty() && a.back() == '%') v.setFuel(v.fuelTankLitres() * std::atof(a.c_str()) / 100.0);
        else if (!a.empty() && (std::isdigit(static_cast<unsigned char>(a[0])) || a[0] == '.')) v.setFuel(std::atof(a.c_str()));
        else { r["ok"] = false; r["error"] = "fuel LITRES|full|N%|rate K|bleed"; }
        if (r["ok"].boolean()) { r["fuel_l"] = std::round(v.fuelLitres() * 10) / 10; r["tank_l"] = v.fuelTankLitres(); }
    }
    else if (c == "predrive" || c == "check") {
        // first parade check (docs/PREDRIVE.md): instructor "predrive ...", trainee "check ..."
        std::string rest, logText; std::getline(is, rest);
        std::size_t nev = as.events().size();
        if (slot != 0) { r["ok"] = false; r["error"] = "the pre-drive check is for driver slot 1 only"; affectsSim = false; }
        else if (!predrive.command(c, rest, world, as, r, logText)) { r["ok"] = false; affectsSim = false; }
        else if (logText.empty()) return r;   // status query
        else {
            std::istringstream ls(logText); std::string line;
            while (std::getline(ls, line)) logLine(t, (c == "check" ? "" : (scripted ? "event " : "instructor ")) + line);
            for (std::size_t k = nev; k < as.events().size(); ++k) {
                const auto& e = as.events()[k];
                char b[300]; std::snprintf(b, sizeof b, "SCORE %s: %s (-%.1f%s)", e.rule.c_str(), e.message.c_str(), e.penalty, e.critical ? ", CRITICAL" : "");
                logLine(e.time, b);
            }
            if (!scripted) recCommands_.push_back({world.tickCount(), cmdLine});
            r["predrive"] = predrive.status(world);
            r["time"] = std::round(t * 100) / 100; r["score"] = as.score(); r["finished"] = finished();
            return r;
        }
    }
    else if (c == "wet") { std::string on; is >> on; env.applyPreset(on != "off" ? "wet" : "dry"); applyEnvironmentToWorld(); }
    else if (c == "weather" || c == "season" || c == "flood") {
        // "season rainy flood 0.6" and "flood 0.6" are shorthands for the same weather settings
        std::string rest, e; std::getline(is, rest);
        if (c != "weather") rest = c + " " + rest;
        if (!env.apply(rest, &e)) { r["ok"] = false; r["error"] = e; }
        else { applyEnvironmentToWorld(); r["environment"] = env.toJson(); }
    }
    else if (c == "signals") {
        // signals auto|off|flashing : instructor override for every traffic signal (signal failure drills)
        std::string m; is >> m;
        if (m == "auto" || m == "on") world.terrain.controls().setMode(SignalMode::Auto);
        else if (m == "off" || m == "dark") world.terrain.controls().setMode(SignalMode::Off);
        else if (m == "flashing" || m == "amber") world.terrain.controls().setMode(SignalMode::FlashingAmber);
        else { r["ok"] = false; r["error"] = "signals auto|off|flashing"; }
    }
    else if (c == "winch" || c == "tow") {
        // recovery drills (docs/RECOVERY.md): winch attach [ANCHOR] [block]|in|out|stop|detach, tow attach|detach
        std::string rest, why; std::getline(is, rest);
        if (slot != 0 || !world.recovery.command(c, rest, world, &why)) { r["ok"] = false; r["error"] = slot != 0 ? "recovery is for driver slot 1 only" : why; }
        else r["recovery"] = world.recovery.status(world);
    }
    else if (c == "transfer" || c == "four_wd") {
        // instructor sets the 4x4 selector: "transfer 4H" | "transfer 2H" | "transfer 4L" (H4/H4L/L4L on full-time)
        std::string m; is >> m;
        const TransferSpec& T = v.profile().transfer;
        int mode = T.present ? T.modeFromName(m) : -1;
        if (!T.present) { r["ok"] = false; r["error"] = "this vehicle has no four-wheel-drive selector"; }
        else if (mode < 0) { r["ok"] = false; r["error"] = std::string("unknown mode '") + m + "' (use " + T.modeName(0) + ", " + T.modeName(1) + " or " + T.modeName(2) + ")"; }
        else v.setTransferMode(mode);
    }
    else if (c == "difflock") {
        std::string on; is >> on;
        if (!v.profile().transfer.rearDiffLock) { r["ok"] = false; r["error"] = "this vehicle has no rear differential lock"; }
        else v.setRearDiffLock(on != "off");
    }
    else if (c == "payload") { double kg = 0; is >> kg; v.setPayload(kg); }
    else if (c == "tyres") {
        // tyres KPA : inflation pressure of every tyre (central tyre inflation; docs/OFFROAD.md)
        double kpa = 0;
        if (!(is >> kpa) || kpa <= 0) { r["ok"] = false; r["error"] = "tyres KPA"; }
        else { v.setTyrePressure(kpa); r["tyre_kpa"] = v.tyrePressure(); }
    }
    else if (c == "hazard") {
        // hazard [list] | TYPE [DIST_M] [left|right] | TYPE at X Y HEADING | wave | clear (docs/HAZARDS.md)
        std::string rest; std::getline(is, rest);
        std::string logText;
        if (!hazards.command(rest, world, slot, r, logText)) { r["ok"] = false; r["error"] = "hazard [list] | pedestrian|goats|cattle|pothole|checkpoint [DIST_M] [left|right] | TYPE at X Y HEADING | wave | clear"; }
        if (logText.empty()) affectsSim = false;
    }
    else if (c == "trailer") {
        // coupling controls: release | legs up|down | lines connect|disconnect | brake on|off | payload KG
        std::string a, b; is >> a >> b;
        std::string action = a == "release" ? a : a + "_" + b;
        std::string why;
        if (!v.trailer()) { r["ok"] = false; r["error"] = "no trailer"; }
        else if (a == "payload") { v.trailer()->setPayload(std::atof(b.c_str())); }
        else if (!v.trailerCommand(action, &why)) { r["ok"] = false; r["error"] = why; }
    }
    else if (c == "penalty") {
        double pts = 0; is >> pts; std::string reason; std::getline(is, reason);
        as.instructorPenalty(t, pts, reason.empty() ? "instructor penalty" : reason.substr(1), false);
    }
    else if (c == "critical") { std::string reason; std::getline(is, reason); as.instructorPenalty(t, 0, reason.empty() ? "instructor critical" : reason.substr(1), true); }
    else if (c == "note") { affectsSim = false; }
    else if (c == "convoy") {
        // convoy [status] | halt | go | speed KPH | max KPH | spacing MIN MAX (docs/CONVOY.md)
        std::string rest; std::getline(is, rest);
        std::string logText;
        if (!convoy.command(rest, t, r, logText)) { r["ok"] = false; r["error"] = "convoy status|halt|go|speed KPH|max KPH|spacing MIN MAX"; }
        if (logText.empty()) affectsSim = false;
        else c = "convoy_order";
    }
    else if (c == "info" || c == "log" || c == "lessons" || c == "trainee" || c == "load" || c == "fetch_recording" || c == "traffic" || c == "exam") {
        Json sr = stationCommand(cmdLine, c, is, slot);
        if ((c == "trainee" || c == "exam") && sr["ok"].boolean()) logLine(t, (shared ? "[" + slotLabel(slot) + "] " : std::string()) + "instructor " + cmdLine);
        return sr;
    }
    else { r["ok"] = false; r["error"] = "unknown command"; affectsSim = false; }

    if (r["ok"].boolean() && c == "hazard" && !affectsSim) return r;   // status query
    if (r["ok"].boolean() && c != "status" && c != "convoy") {
        bool global = c == "pause" || c == "resume" || c == "estop" || c == "wet" || c == "weather" || c == "season" || c == "flood" || c == "convoy_order";
        std::string tag = shared && !global ? "[" + slotLabel(slot) + "] " : std::string();
        logLine(t, tag + (scripted ? "event " : (c == "trailer" || c == "winch" || c == "tow" ? "control " : "instructor ")) + cmdLine);
        std::string rec = slot > 0 ? "@" + std::to_string(slot) + " " + cmdLine : cmdLine;
        if (!scripted && affectsSim) recCommands_.push_back({world.tickCount(), rec});
        if (!scripted && c == "note") recCommands_.push_back({world.tickCount(), rec});
        if (c == "weather" || c == "wet" || c == "season" || c == "flood") logLine(t, "conditions now: " + env.summary());
    }
    const auto& tel = v.telemetry();
    r["time"] = std::round(t * 100) / 100; r["paused"] = paused; r["speed_kph"] = std::round(tel.speedKph * 10) / 10; r["score"] = as.score();
    r["finished"] = shared ? as.finished() : finished(); r["lesson"] = lessonOf(slot).id;
    return r;
}

// Instructor-station commands: queries and session management that never change the running
// simulation (load starts a new session and recording, exactly like reset).
Json Session::stationCommand(const std::string& cmdLine, const std::string& c, std::istringstream& is, int slot) {
    Json r = Json::object(); r["ok"] = true; r["command"] = cmdLine;
    const Vehicle& v = *world.vehicles[static_cast<std::size_t>(slot)];
    const Lesson& L = lessonOf(slot);
    const Assessor& as = assessorOf(slot);
    if (c == "info") {
        r["engine"] = kVersion;
        if (stationInfo.isObject()) r["station"] = stationInfo;
        r["generation"] = static_cast<double>(generation_);
        r["lesson"] = L.id; r["title"] = L.title; r["level"] = L.level;
        r["lesson_file"] = shared ? driverLessonPath(L.id, dataDir) : lessonPath;
        r["pass_mark"] = L.passMark; r["time_limit_s"] = L.timeLimit;
        r["vehicle"] = v.profile().id; r["vehicle_name"] = v.profile().name;
        r["validation_status"] = v.profile().validationStatus;
        r["map"] = world.terrain.name();
        r["trainee_id"] = traineeIdOf(slot); r["trainee_name"] = traineeNameOf(slot);
        r["exam"] = examOf(slot);
        r["time"] = world.time(); r["paused"] = paused; r["estop"] = emergencyStop; r["input_fault"] = inputFaultOf(slot);
        r["finished"] = as.finished(); r["finish_reason"] = as.finishReason();
        r["score"] = as.score(); r["passed"] = as.passed();
        r["wet"] = world.terrain.globalWet(); r["payload_kg"] = v.payload();
        r["environment"] = env.toJson();
        {   // the trainee's lamps as lit, for the instructor (light discipline on blackout drives)
            const DriverInputs& li = v.lastInputs();
            Json l = Json::object();
            l["headlights"] = li.headlights; l["high_beam"] = li.highBeam; l["fog"] = li.fogLights;
            l["blackout"] = li.blackout; l["night_vision"] = li.nightVision;
            r["lights"] = l;
        }
        if (v.profile().transfer.present) {   // four-wheel drive selector, for the instructor
            const TransferSpec& T = v.profile().transfer; const TransferState& x = v.transfer();
            Json d = Json::object();
            d["mode"] = T.modeName(x.mode); d["selector"] = T.modeName(x.requested); d["pending"] = x.pending;
            d["low_range"] = x.low; d["front_driven"] = x.frontDriven; d["centre_locked"] = x.centreLocked;
            d["rear_diff_lock_fitted"] = T.rearDiffLock; d["rear_diff_locked"] = x.rearLocked;
            d["type"] = T.fullTime ? "full_time" : "part_time";
            r["four_wd"] = d;
        }
        Json f = Json::object();
        f["brake_fade"] = v.faults().brakeFade; f["assist_loss"] = v.faults().steeringAssistLoss;
        f["abs_failure"] = v.faults().absFailure; f["oil_warning"] = v.faults().oilPressureWarning;
        f["overheat"] = v.faults().overheatWarning;
        f["engine_failure"] = v.faults().engineFailure; f["stuck_throttle"] = v.faults().stuckThrottle;
        f["power_factor"] = v.faults().powerFactor; f["brake_failure"] = v.faults().brakeFailure;
        f["servo_reserve"] = std::round(v.servoReserve() * 100) / 100;
        Json pw = Json::array(), bw = Json::array();
        for (std::size_t i = 0; i < v.wheels().size(); ++i) {
            if (v.wheels()[i].punctured) pw.push(static_cast<int>(i));
            if (v.wheels()[i].blownOut) bw.push(static_cast<int>(i));
        }
        f["punctured"] = pw; f["blown_out"] = bw;
        f["battery_flat"] = v.faults().batteryFlat; f["lights_failed"] = v.faults().lightsFailed;
        f["indicators_failed"] = v.faults().indicatorsFailed; f["horn_failed"] = v.faults().hornFailed;
        f["fuel_starved"] = v.fuelStarved(); f["fuel_airlock"] = v.fuelAirlocked();
        r["faults"] = f;
        r["fuel_l"] = std::round(v.fuelLitres() * 10) / 10; r["tank_l"] = v.fuelTankLitres(); r["fuel_rate"] = v.fuelRate();
        if (slot == 0 && predrive.enabled()) r["predrive"] = predrive.status(world);
        if (v.trailer()) {
            const HitchState& h = v.hitch();
            Json tj = Json::object();
            tj["vehicle"] = v.trailer()->profile().id; tj["vehicle_name"] = v.trailer()->profile().name;
            tj["coupled"] = h.coupled; tj["legs"] = h.legs > 0.99 ? "down" : (h.legs < 0.01 ? "up" : "moving");
            tj["lines_connected"] = h.linesConnected; tj["trailer_brake"] = h.trailerBrake;
            tj["articulation_deg"] = std::round(rad2deg(h.articulation) * 10) / 10;
            tj["kingpin_load_kg"] = std::round(h.forceVert / kGravity);
            tj["payload_kg"] = v.trailer()->payload();
            r["trailer"] = tj;
        }
        if (world.recovery.enabled() && slot == 0) r["recovery"] = world.recovery.status(world);
        r["log_size"] = static_cast<double>(log.size());
        // shared session and traffic
        r["shared"] = shared;
        r["slot"] = slot; r["slots"] = slots(); r["slot_label"] = slotLabel(slot);
        if (shared) { r["shared_id"] = sharedId; r["shared_title"] = sharedTitle; }
        r["station_connected"] = slot < static_cast<int>(stations_.size()) && stations_[static_cast<std::size_t>(slot)].port != 0;
        {
            const auto& tcs = world.terrain.controls();
            if (!tcs.empty()) {
                r["signals"] = tcs.count(ControlKind::Signal);
                r["signs"] = static_cast<int>(tcs.controls().size()) - tcs.count(ControlKind::Signal);
                SignalMode m = tcs.mode();
                r["signal_mode"] = m == SignalMode::Off ? "off" : m == SignalMode::FlashingAmber ? "flashing" : "auto";
            }
        }
        if (convoy.enabled()) {
            r["convoy"] = convoy.status();
            r["convoy_hud"] = convoy.hudLine(world, slot);
        }
        if (!hazards.empty()) {
            r["hazards"] = hazards.status();
            r["hazard_hud"] = hazards.hudLine(world, slot);
        }
        {
            const WaterState& ws = world.vehicles[static_cast<std::size_t>(slot)]->water();
            if (ws.inWater || ws.hydrolocked || ws.brakeWet > 0) {
                Json w = Json::object(); w["depth_m"] = ws.depth; w["hydrolocked"] = ws.hydrolocked; w["brakes_wet"] = ws.brakeWet;
                r["water"] = w;
            }
            r["tyre_kpa"] = world.vehicles[static_cast<std::size_t>(slot)]->tyrePressure();
        }
        if (traffic.enabled()) {
            int cars = 0, peds = 0;
            for (auto& tv : traffic.vehicles()) cars += tv.active;
            for (auto& p : traffic.pedestrians()) peds += p.active;
            r["traffic_vehicles"] = cars; r["pedestrians"] = peds;
        }
    } else if (c == "log") {
        // log <since> : event-log lines from index <since> (at most 60 per reply)
        long long since = 0; is >> since;
        if (since < 0 || since > static_cast<long long>(log.size())) since = 0;
        std::size_t end = std::min(log.size(), static_cast<std::size_t>(since) + 60);
        Json lines = Json::array();
        for (std::size_t i = static_cast<std::size_t>(since); i < end; ++i) lines.push(log[i]);
        r["from"] = static_cast<double>(since); r["next"] = static_cast<double>(end);
        r["size"] = static_cast<double>(log.size()); r["generation"] = static_cast<double>(generation_);
        r["lines"] = lines;
    } else if (c == "lessons") {
        Json list = Json::array();
        std::vector<std::string> files;
        std::error_code ec;
        for (auto& e : std::filesystem::directory_iterator(dataDir + "/lessons", ec))
            if (e.path().extension() == ".json") files.push_back(e.path().string());
        std::sort(files.begin(), files.end());
        for (auto& f : files) {
            try {
                Json lj = Json::loadFile(f);
                Json e = Json::object();
                e["id"] = lj.get("id", std::filesystem::path(f).stem().string().c_str());
                e["title"] = lj.get("title", ""); e["level"] = lj.get("level", "");
                if (lj.has("drivers")) { e["vehicle"] = "shared: " + std::to_string(lj["drivers"].size()) + " drivers"; e["drivers"] = static_cast<double>(lj["drivers"].size()); }
                else e["vehicle"] = lj.get("vehicle", "");
                list.push(e);
            } catch (const std::exception&) {}
        }
        r["lessons"] = list;
    } else if (c == "trainee") {
        // trainee <id> [name...]   (id "-" clears)
        std::string id, name; is >> id; std::getline(is, name);
        if (!name.empty() && name[0] == ' ') name = name.substr(1);
        if (id == "-") { id.clear(); name.clear(); }
        if (slot == 0) { traineeId = id; traineeName = name; }
        else { extra_[static_cast<std::size_t>(slot - 1)]->traineeId = id; extra_[static_cast<std::size_t>(slot - 1)]->traineeName = name; }
        r["trainee_id"] = id; r["trainee_name"] = name;
    } else if (c == "exam") {
        // exam <label...> : driving test conditions on this station (label shown to the trainee); "exam -" ends them
        std::string label; std::getline(is, label);
        while (!label.empty() && label[0] == ' ') label = label.substr(1);
        if (label == "-" || label == "off") label.clear();
        if (label.size() > 80) label = label.substr(0, 80);
        if (slot == 0) examLabel = label; else extra_[static_cast<std::size_t>(slot - 1)]->exam = label;
        r["exam"] = label;
    } else if (c == "load") {
        // load <lesson id> : only ids from <data>/lessons, never arbitrary paths
        std::string id; is >> id;
        bool valid = !id.empty() && std::all_of(id.begin(), id.end(), [](char ch) { return std::isalnum(static_cast<unsigned char>(ch)) || ch == '_' || ch == '-'; });
        std::string path = dataDir + "/lessons/" + id + ".json";
        if (!valid) { r["ok"] = false; r["error"] = "invalid lesson id"; }
        else if (!std::filesystem::exists(path)) { r["ok"] = false; r["error"] = "no such lesson: " + id; }
        else {
            // Validate the lesson and its vehicles before touching the running session.
            try {
                Session probe;
                std::string err;
                if (!probe.load(path, dataDir, &err)) throw std::runtime_error(err);
            } catch (const std::exception& e) { r["ok"] = false; r["error"] = e.what(); }
            std::string err;
            if (r["ok"].boolean() && !load(path, dataDir, &err)) { r["ok"] = false; r["error"] = err; }
            if (r["ok"].boolean()) { r["lesson"] = lessonOf(std::min(slot, slots() - 1)).id; r["generation"] = static_cast<double>(generation_); r["slots"] = slots(); }
        }
    } else if (c == "fetch_recording") {
        // fetch_recording <offset> : the recording JSON in chunks (offset 0 takes a fresh snapshot)
        long long off = 0; is >> off;
        std::string& cache = recordingCache_[static_cast<std::size_t>(slot)];
        if (off <= 0 || cache.empty()) { cache = recording(slot).dump(); off = std::max(0LL, off); }
        constexpr std::size_t kChunk = 8000;
        std::size_t o = std::min(static_cast<std::size_t>(off), cache.size());
        r["offset"] = static_cast<double>(o); r["total"] = static_cast<double>(cache.size());
        r["data"] = cache.substr(o, kChunk);
    } else if (c == "traffic") {
        // traffic : AI vehicles, pedestrians and trainee vehicles for the instructor's map
        Json cars = Json::array(), peds = Json::array(), tr = Json::array();
        auto r1 = [](double x) { return std::round(x * 10) / 10; };
        for (auto& tv : traffic.vehicles()) {
            if (!tv.active) continue;
            Json e = Json::array();
            e.push(tv.id); e.push(tv.kind); e.push(r1(tv.pos.x)); e.push(r1(tv.pos.y)); e.push(std::round(tv.yaw * 100) / 100);
            e.push(r1(tv.speed * 3.6)); e.push(tv.crashed ? 1 : 0);
            cars.push(e);
        }
        for (auto& p : traffic.pedestrians()) {
            if (!p.active) continue;
            Json e = Json::array();
            e.push(p.id); e.push(static_cast<int>(p.state)); e.push(r1(p.pos.x)); e.push(r1(p.pos.y));
            peds.push(e);
        }
        for (int i = 0; i < slots(); ++i) {
            const Vehicle& tv = *world.vehicles[static_cast<std::size_t>(i)];
            Json e = Json::array();
            e.push(i); e.push(r1(tv.position().x)); e.push(r1(tv.position().y)); e.push(std::round(tv.telemetry().yaw * 100) / 100);
            e.push(r1(tv.profile().length)); e.push(r1(tv.profile().width)); e.push(slotLabel(i)); e.push(traineeIdOf(i));
            tr.push(e);
        }
        // signal heads: [x, y, heading, aspect 0 green 1 amber 2 red 3 dark 4 flashing]
        Json sig = Json::array();
        const auto& tcs = world.terrain.controls();
        for (std::size_t k = 0; k < tcs.controls().size(); ++k) {
            const auto& tcc = tcs.controls()[k];
            if (tcc.kind != ControlKind::Signal) continue;
            Json e = Json::array();
            e.push(r1(tcc.pos.x)); e.push(r1(tcc.pos.y)); e.push(std::round(tcc.heading * 100) / 100);
            e.push(static_cast<int>(tcs.aspect(static_cast<int>(k), world.time())));
            sig.push(e);
        }
        r["signals"] = sig;
        r["vehicles"] = cars; r["pedestrians"] = peds; r["trainees"] = tr; r["slot"] = slot;
        r["time"] = world.time();
    }
    return r;
}

bool Session::enableTelemetry(const std::string& host, int port) {
    telHost_ = host; telPort_ = port;
    return telemetrySock_.open();
}

bool Session::addMotion(const MotionConfig& cfg, std::string* error) {
    if (cfg.slot >= slots()) { if (error) *error = "motion config follows driver slot " + std::to_string(cfg.slot) + " but the lesson has " + std::to_string(slots()); return false; }
    auto link = std::make_unique<MotionLink>(cfg);
    if (!link->open(error)) return false;
    motion_.push_back(std::move(link));
    motionTrack_.emplace_back();
    return true;
}

MotionFrame Session::motionFrame(int slot) const {
    MotionFrame f;
    if (slot < 0 || slot >= slots() || static_cast<std::size_t>(slot) >= world.vehicles.size()) return f;
    const Vehicle& v = *world.vehicles[static_cast<std::size_t>(slot)];
    const auto& t = v.telemetry();
    f.status = (paused ? 1u : 0u) | (emergencyStop ? 2u : 0u) | (assessorOf(slot).finished() ? 4u : 0u) | (inputFaultOf(slot) ? 8u : 0u);
    f.time = world.time();
    f.input.specificForce[0] = t.accelBody.x; f.input.specificForce[1] = t.accelBody.y; f.input.specificForce[2] = t.accelBody.z;
    f.input.angularVelocity[0] = t.angVelBody.x; f.input.angularVelocity[1] = t.angVelBody.y; f.input.angularVelocity[2] = t.angVelBody.z;
    double c = 0; std::size_t n = 0;
    for (const auto& w : v.wheels()) { c += w.compression; ++n; }
    f.input.suspension = n ? c / static_cast<double>(n) : 0.0;
    f.attitude[0] = t.roll; f.attitude[1] = t.pitch; f.attitude[2] = t.yaw;
    f.speed = t.speed; f.engineRpm = v.powertrain().state().engineRpm; f.gear = v.powertrain().state().gear;
    return f;
}

void Session::stepMotion(double dt) {
    for (std::size_t i = 0; i < motion_.size(); ++i) {
        MotionLink& m = *motion_[i];
        MotionTrack& tr = motionTrack_[i];
        int slot = m.config().slot;
        MotionFrame f = motionFrame(slot);
        bool haveVehicle = slot < slots() && static_cast<std::size_t>(slot) < world.vehicles.size();
        Vec3 pos = haveVehicle ? world.vehicles[static_cast<std::size_t>(slot)]->position() : Vec3{};
        // A lesson load/reset or a teleport (instructor move) settles the vehicle on its suspension:
        // hold the platform at neutral until that has passed.
        if (!tr.started || tr.generation != generation_ || (pos - tr.lastPos).length() > 3.0) tr.settle = m.config().settleS;
        tr.started = true; tr.generation = generation_; tr.lastPos = pos;
        if (tr.settle > 0) tr.settle -= dt;
        bool active = haveVehicle && !paused && !emergencyStop && !inputFaultOf(slot) && tr.settle <= 0;
        m.step(dt, f, active);
    }
}

bool Session::enableInstructorPort(int port) {
    instructorPort_ = port;
    slotSocks_.clear();
    bool ok = instructorSock_.bind(port);
    for (int i = 1; i < slots(); ++i) slotSocket(i);
    return ok;
}

UdpSocket& Session::slotSocket(int slot) {
    if (slot == 0) return instructorSock_;
    while (static_cast<int>(slotSocks_.size()) < slot) {
        auto s = std::make_unique<UdpSocket>();
        int p = instructorPort_ + static_cast<int>(slotSocks_.size()) + 1;
        if (instructorPort_ > 0 && !s->bind(p)) std::fprintf(stderr, "warning: cannot bind port %d for driver slot %zu\n", p, slotSocks_.size() + 1);
        slotSocks_.push_back(std::move(s));
    }
    return *slotSocks_[static_cast<std::size_t>(slot - 1)];
}

TelemetryPacketV1 Session::buildPacket(int slot) const {
    TelemetryPacketV1 p{};
    std::memcpy(p.magic, "IDS1", 4);
    p.sequence = seq_;
    p.status = (paused ? 1u : 0u) | (emergencyStop ? 2u : 0u) | (assessorOf(slot).finished() ? 4u : 0u) | (inputFaultOf(slot) ? 8u : 0u);
    const Vehicle& v = *world.vehicles[static_cast<std::size_t>(slot)];
    const auto& t = v.telemetry();
    const auto& ps = v.powertrain().state();
    static const DriverInputs none;
    const DriverInputs& li = static_cast<std::size_t>(slot) < lastIn_.size() ? lastIn_[static_cast<std::size_t>(slot)] : none;
    p.time = static_cast<float>(world.time());
    p.position[0] = float(t.position.x); p.position[1] = float(t.position.y); p.position[2] = float(t.position.z);
    p.velocity[0] = float(t.velocity.x); p.velocity[1] = float(t.velocity.y); p.velocity[2] = float(t.velocity.z);
    p.yaw = float(t.yaw); p.pitch = float(t.pitch); p.roll = float(t.roll);
    // When paused or stopped, motion platforms receive neutral cues (wash-out to rest).
    bool neutral = paused || emergencyStop;
    p.accelBody[0] = neutral ? 0.f : float(t.accelBody.x); p.accelBody[1] = neutral ? 0.f : float(t.accelBody.y);
    p.accelBody[2] = neutral ? float(kGravity) : float(t.accelBody.z);
    p.angVelBody[0] = neutral ? 0.f : float(t.angVelBody.x); p.angVelBody[1] = neutral ? 0.f : float(t.angVelBody.y); p.angVelBody[2] = neutral ? 0.f : float(t.angVelBody.z);
    p.speed = float(t.speed); p.engineRpm = float(ps.engineRpm); p.gear = ps.gear;
    p.steeringWheelDeg = float(t.steeringWheelDeg);
    p.throttle = float(li.throttle); p.brake = float(li.brake); p.clutch = float(li.clutch);
    p.ffbTorqueNm = neutral ? 0.f : float(t.ffbTorqueNm);
    for (std::size_t i = 0; i < 4 && i < v.wheels().size(); ++i) {
        p.wheelSlipRatio[i] = float(v.wheels()[i].ts.kappa);
        p.wheelSlipAngle[i] = float(v.wheels()[i].ts.alpha);
        p.suspensionCompression[i] = float(v.wheels()[i].compression);
    }
    p.score = float(assessorOf(slot).score());
    return p;
}

bool Session::stationInput(int slot, DriverInputs& out) const {
    if (slot < 0 || slot >= static_cast<int>(stations_.size())) return false;
    const StationClient& sc = stations_[static_cast<std::size_t>(slot)];
    if (sc.port == 0 || !sc.hasInput) return false;
    out = sc.in;
    return true;
}

int Session::stationCount() const {
    int n = 0;
    for (auto& s : stations_) n += s.port != 0;
    return n;
}

void Session::handleDatagram(int slot, const char* buf, int n, const std::string& host, int port) {
    UdpSocket& sock = slotSocket(slot);
    double now = steadyNow();
    if (n >= static_cast<int>(sizeof(StationInputPacket)) && std::memcmp(buf, "IDSI", 4) == 0) {
        // driver station inputs for this slot (renews the join)
        StationInputPacket p; std::memcpy(&p, buf, sizeof p);
        StationClient& sc = stations_[static_cast<std::size_t>(slot)];
        if (sc.port == 0 || sc.host != host || sc.port != port) {
            if (sc.port != 0 && now - sc.lastSeen < 2.0) return;   // slot taken by another live station
            sc = StationClient{}; sc.host = host; sc.port = port;
            logLine(world.time(), "[" + slotLabel(slot) + "] driver station connected from " + host);
        }
        if (p.sequence < sc.seq && sc.seq - p.sequence < 1000) return;   // late duplicate
        sc.seq = p.sequence; sc.lastSeen = now;
        sc.in = decodeInputs(p); sc.hasInput = true;
        if (inputFaultOf(slot)) setInputFault(slot, false);
        return;
    }
    std::string cmd(buf, static_cast<std::size_t>(n));
    while (!cmd.empty() && (cmd.back() == '\n' || cmd.back() == '\r' || cmd.back() == '\0')) cmd.pop_back();
    std::string head = cmd.substr(0, cmd.find(' '));
    Json reply;
    std::string target = slot > 0 ? "@" + std::to_string(slot) + " " + cmd : cmd;
    // Clock control and status act immediately; anything that changes the simulation is applied
    // at the next tick boundary so that it can be replayed exactly.
    if (head == "join") {
        StationClient& sc = stations_[static_cast<std::size_t>(slot)];
        if (sc.port != 0 && (sc.host != host || sc.port != port) && now - sc.lastSeen < 2.0) {
            reply = Json::object(); reply["ok"] = false; reply["error"] = "slot " + std::to_string(slot) + " is in use by " + sc.host;
        } else {
            if (sc.host != host || sc.port != port) { sc = StationClient{}; logLine(world.time(), "[" + slotLabel(slot) + "] driver station joined from " + host); }
            sc.host = host; sc.port = port; sc.lastSeen = now;
            reply = commandForSlot("info", slot);
            reply["command"] = "join";
            reply["lesson_id"] = shared ? sharedId : lesson.id;   // what the station loads to draw the world
        }
    } else if (head == "leave") {
        StationClient& sc = stations_[static_cast<std::size_t>(slot)];
        if (sc.host == host && sc.port == port) { sc = StationClient{}; logLine(world.time(), "[" + slotLabel(slot) + "] driver station left"); }
        reply = Json::object(); reply["ok"] = true; reply["command"] = cmd;
    } else if (head == "subscribe" || head == "unsubscribe") {
        // subscribe <port>: also stream telemetry to the sender's host on <port> for 10 s (renewable).
        // Separate from --telemetry, so an instructor screen never takes over the motion platform feed.
        std::istringstream is(cmd); std::string h; int p = 0; is >> h >> p;
        subscribers_.erase(std::remove_if(subscribers_.begin(), subscribers_.end(),
            [&](const Subscriber& s) { return (s.host == host && s.port == p && s.slot == slot) || s.expires < now; }), subscribers_.end());
        reply = Json::object(); reply["ok"] = p > 0 && p < 65536; reply["command"] = cmd;
        if (head == "subscribe" && p > 0 && p < 65536 && subscribers_.size() < 8u * static_cast<std::size_t>(slots())) subscribers_.push_back({host, p, now + 10.0, slot});
    }
    else if (head == "pause" || head == "resume" || head == "estop" || head == "status" || head == "reset" || head == "note" ||
        head == "info" || head == "log" || head == "lessons" || head == "trainee" || head == "load" || head == "fetch_recording" ||
        head == "exam" || head == "report" || head == "traffic" || paused) reply = command(target);
    else { pending_.push_back(target); reply = Json::object(); reply["ok"] = true; reply["queued"] = cmd; }
    if (head == "report") {
        int sl = std::min(slot, slots() - 1);
        reply = assessorOf(sl).report(); reply["trainee_id"] = traineeIdOf(sl); reply["trainee_name"] = traineeNameOf(sl);
    }
    std::string out = reply.dump();
    sock.sendTo(host, port, out.data(), out.size());
}

void Session::sendStationSnapshots() {
    double now = steadyNow();
    for (int i = 0; i < static_cast<int>(stations_.size()); ++i) {
        StationClient& sc = stations_[static_cast<std::size_t>(i)];
        if (sc.port == 0) continue;
        if (now - sc.lastSeen > 0.5 && sc.hasInput && i < slots() && !inputFaultOf(i)) setInputFault(i, true);   // station went silent: controlled stop
        if (now - sc.lastSeen > 10.0) { logLine(world.time(), "[" + slotLabel(i) + "] driver station timed out"); sc = StationClient{}; continue; }
        if (i >= slots()) continue;
        UdpSocket& sock = slotSocket(i);
        std::string w = encodeWorldSnapshot(*this, i, seq_);
        sock.sendTo(sc.host, sc.port, w.data(), w.size());
        for (int k = 0; k < slots(); ++k) {
            std::string b = encodeVehicleState(*this, k, seq_);
            sock.sendTo(sc.host, sc.port, b.data(), b.size());
        }
    }
}

void Session::pollNetwork() {
    if (instructorSock_.valid()) {
        if (static_cast<int>(stations_.size()) < slots()) stations_.resize(static_cast<std::size_t>(slots()));
        static thread_local char buf[2048];
        for (int slot = 0; slot < slots(); ++slot) {
            UdpSocket& sock = slotSocket(slot);
            if (!sock.valid()) continue;
            std::string host; int port = 0;
            for (int n; (n = sock.receive(buf, sizeof buf - 1, &host, &port)) > 0;) {
                buf[n] = 0;
                handleDatagram(slot, buf, n, host, port);
                if (slot >= slots()) break;   // a load changed the number of slots
            }
        }
        sendStationSnapshots();
    }
    if (!motion_.empty()) {
        // the cueing runs at a fixed 100 Hz in wall-clock time, also while the lesson is paused
        double now = steadyNow();
        if (motionWall_ < 0) motionWall_ = now;
        motionAccum_ = std::min(motionAccum_ + (now - motionWall_), 0.1);
        motionWall_ = now;
        while (motionAccum_ >= World::kControlDt) { stepMotion(World::kControlDt); motionAccum_ -= World::kControlDt; }
    }
    bool toMotion = telemetrySock_.valid() && telPort_ > 0;
    if (toMotion || !subscribers_.empty()) {
        if (toMotion) { TelemetryPacketV1 p = buildPacket(0); telemetrySock_.sendTo(telHost_, telPort_, &p, sizeof p); }
        if (!subscribers_.empty()) {
            double now = steadyNow();
            subscribers_.erase(std::remove_if(subscribers_.begin(), subscribers_.end(), [&](const Subscriber& s) { return s.expires < now || s.slot >= slots(); }), subscribers_.end());
            for (auto& sub : subscribers_) { TelemetryPacketV1 p = buildPacket(sub.slot); slotSocket(sub.slot).sendTo(sub.host, sub.port, &p, sizeof p); }
        }
        ++seq_;
    } else if (stationCount() > 0) ++seq_;
}

std::uint64_t Session::stateHash() const {
    if (world.vehicles.empty()) return 0;
    if (world.vehicles.size() == 1 && !traffic.enabled() && env.isDefault() && hazards.empty() && !world.recovery.enabled() && !predrive.active()) return world.vehicles[0]->stateHash();
    std::uint64_t h = 1469598103934665603ULL;
    auto mix = [&](std::uint64_t u) { for (int i = 0; i < 8; ++i) { h ^= (u >> (i * 8)) & 0xFF; h *= 1099511628211ULL; } };
    for (auto& v : world.vehicles) mix(v->stateHash());
    if (traffic.enabled()) mix(traffic.stateHash());
    if (convoy.enabled()) mix(convoy.stateHash());
    if (!hazards.empty()) mix(hazards.stateHash());
    if (!env.isDefault()) mix(env.hash());
    if (world.recovery.enabled()) mix(world.recovery.stateHash());
    if (predrive.active()) mix(predrive.stateHash());
    return h;
}

Json Session::recording(int slot) const {
    slot = std::max(0, std::min(slot, slots() - 1));
    Json r = Json::object();
    r["format"] = "ids-replay-1";
    r["engine"] = kVersion;
    r["lesson_file"] = lessonPath;
    r["lesson"] = shared ? sharedId : lesson.id;
    if (!traineeIdOf(slot).empty()) { r["trainee_id"] = traineeIdOf(slot); r["trainee_name"] = traineeNameOf(slot); }
    r["ticks"] = static_cast<double>(world.tickCount());
    auto inputsJson = [&](int s) {
        Json inp = Json::array();
        for (auto& [tk, j] : recInputs_[static_cast<std::size_t>(s)]) { Json e = Json::array(); e.push(static_cast<double>(tk)); e.push(j); inp.push(e); }
        return inp;
    };
    r["inputs"] = inputsJson(slot);
    if (shared || slots() > 1) {
        // shared session: every driver's inputs are needed to re-simulate the world
        r["slot"] = slot; r["slot_label"] = slotLabel(slot); r["slot_lesson"] = lessonOf(slot).id;
        Json all = Json::array(), drivers = Json::array();
        for (int i = 0; i < slots(); ++i) {
            all.push(inputsJson(i));
            Json d = Json::object();
            d["slot"] = i; d["label"] = slotLabel(i); d["lesson"] = lessonOf(i).id;
            d["trainee_id"] = traineeIdOf(i); d["trainee_name"] = traineeNameOf(i);
            d["score"] = assessorOf(i).score(); d["passed"] = assessorOf(i).passed();
            drivers.push(d);
        }
        r["driver_inputs"] = all; r["drivers"] = drivers;
    }
    Json cmds = Json::array();
    for (auto& [tk, c] : recCommands_) { Json e = Json::array(); e.push(static_cast<double>(tk)); e.push(c); cmds.push(e); }
    r["commands"] = cmds;
    char h[32]; std::snprintf(h, sizeof h, "%016llx", static_cast<unsigned long long>(stateHash()));
    r["final_state_hash"] = std::string(h);
    r["report"] = assessorOf(slot).report();
    if (shared) { r["report"]["shared_session"] = sharedId; r["report"]["slot"] = slot; }
    return r;
}

void Session::ReplayFeed::begin(int slots) {
    ci_ = 0;
    ii_.assign(static_cast<std::size_t>(std::max(1, slots)), 0);
    cur_.assign(static_cast<std::size_t>(std::max(1, slots)), DriverInputs{});
}

void Session::ReplayFeed::step(Session& s, const Json& rec) {
    long long tk = s.world.tickCount();
    const auto& cmds = rec["commands"].items();
    while (ci_ < cmds.size() && static_cast<long long>(cmds[ci_][0].num()) == tk) { s.command(cmds[ci_][1].str()); ++ci_; }
    bool multi = rec.has("driver_inputs");
    for (std::size_t k = 0; k < cur_.size(); ++k) {
        if (!multi && k > 0) break;
        const auto& inputs = multi ? rec["driver_inputs"][k].items() : rec["inputs"].items();
        while (ii_[k] < inputs.size() && static_cast<long long>(inputs[ii_[k]][0].num()) <= tk) { cur_[k] = DriverInputs::fromJson(inputs[ii_[k]][1]); ++ii_[k]; }
    }
    s.paused = false;
    s.tickAll(cur_);
}

Json Session::replay(const Json& rec, const std::string& dataDir, std::uint64_t* hashOut) {
    Session s;
    std::string err;
    if (!s.load(rec["lesson_file"].str(), dataDir, &err)) {
        // Recordings made on another PC carry that PC's path: fall back to <data>/lessons/<id>.json.
        std::string err2;
        if (!s.load(dataDir + "/lessons/" + rec["lesson"].str() + ".json", dataDir, &err2)) throw std::runtime_error("replay: " + err);
    }
    long long ticks = static_cast<long long>(rec["ticks"].num());
    ReplayFeed feed; feed.begin(s.slots());
    while (s.world.tickCount() < ticks && !s.finished()) feed.step(s, rec);
    if (hashOut) *hashOut = s.stateHash();
    int slot = static_cast<int>(rec.get("slot", 0.0));
    Json out = s.assessorOf(std::max(0, std::min(slot, s.slots() - 1))).report();
    char h[32]; std::snprintf(h, sizeof h, "%016llx", static_cast<unsigned long long>(s.stateHash()));
    out["final_state_hash"] = std::string(h);
    return out;
}

}  // namespace ids
