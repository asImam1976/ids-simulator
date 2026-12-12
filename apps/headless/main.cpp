// ids_headless - run lessons without graphics: automated acceptance runs, replays, vehicle
// fidelity checks, and a network-controlled station mode for instructor/telemetry integration.
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include "ids/autodriver.h"
#include "ids/beamng.h"
#include "ids/licence.h"
#include "ids/session.h"

using namespace ids;

static void usage() {
    std::puts(
        "ids_headless - Indigenous Driving Simulator engine (headless)\n"
        "\n"
        "  --lesson FILE           lesson JSON to run\n"
        "  --data DIR              data directory (default: ./data)\n"
        "  --auto                  drive the lesson with the reference auto-driver\n"
        "  --replay FILE           re-simulate a recording and verify its score and state hash\n"
        "  --record FILE           write a replay recording (inputs + instructor commands)\n"
        "  --report FILE           write the assessment report JSON\n"
        "  --csv FILE              write 100 Hz telemetry CSV\n"
        "  --log                   print the event log\n"
        "  --telemetry HOST:PORT   stream UDP telemetry packets (motion / dashboards)\n"
        "  --motion CONFIG         drive a motion platform: washout cueing + UDP output (docs/MOTION.md;\n"
        "                          example data/motion/generic_6dof.json). Repeat for several platforms\n"
        "  --instructor-port N     accept instructor commands over UDP\n"
        "  --realtime              run at wall-clock speed (for network stations)\n"
        "  --serve                 network station for the instructor screen: realtime, keeps serving after\n"
        "                          the lesson ends (load/restart from ids_instructor), stop with Ctrl+C.\n"
        "                          With a shared lesson this is the host: driver stations join with\n"
        "                          ids_viewer --join HOST --slot N (UDP port 9100+N); with --auto, slots\n"
        "                          without a station are driven by the reference driver\n"
        "  --weather \"ARGS\"        start in these conditions, as the instructor command \"weather ARGS\"\n"
        "                          (e.g. \"night rain\", \"time 21:30 fog 120\"; recorded for replay)\n"
        "  --validate-vehicle FILE vehicle fidelity checks (turning circle, braking, acceleration, grade)\n"
        "  --beamng CONFIG         optional: use a running, separately licensed BeamNG.tech for the vehicle\n"
        "                          physics (see docs/BEAMNG.md; example config data/beamng/bridge.json)\n"
        "  --beamng-check CONFIG   connect to BeamNG.tech, check the protocol version, list its vehicles\n");
}

static int validateVehicle(const std::string& path) {
    VehicleProfile prof = VehicleProfile::loadFile(path);
    Json flat = Json::object(); flat["extent"] = 2000.0;
    Json out = Json::object();
    out["vehicle"] = prof.id;
    out["validation_status"] = prof.validationStatus;
    out["turning_reference_status"] = prof.raw["reference"].get("turning_convention_status", "");
    out["gear_ratios_status"] = prof.raw["gearbox"].get("ratios_status", "");

    auto startRunning = [](Vehicle& v) {
        auto& st = v.powertrain().state();
        st.running = true; st.ignition = true; st.engineOmega = v.profile().engine.idleRpm * 2 * kPi / 60;
    };

    // 1. Turning circle at full lock, 8 km/h, kerb-to-kerb diameter from the outer front wheel path.
    {
        World w; w.terrain.load(flat);
        w.addVehicle(prof, 0, 0, 0);
        Vehicle& v = *w.vehicles[0];
        startRunning(v);
        // The reference driver handles clutch and gears; steering is overridden to full left lock.
        AutoDriver d;
        AutoDriverPlan p; p.path = {{0, 0, 0}, {5000, 0, 0}}; p.cruiseKph = 7; p.stopAtEnd = false; p.doProcedure = false;
        d.setPlan(p);
        // Kerb-to-kerb: diameter of the outer front tyre's outside edge path.
        // Wall-to-wall: diameter swept by the outermost point of the body (outer clearance).
        std::vector<Vec3> tyrePath, bodyMax;
        double minX = 1e9, maxX = -1e9, minY = 1e9, maxY = -1e9;
        std::vector<std::vector<Vec3>> bodySamples;
        for (int i = 0; i < 9000; ++i) {
            DriverInputs in = d.update(v, World::kControlDt);
            in.steeringWheelDeg = prof.steering.lockToLockDeg / 2;
            w.tick({in});
            if (i > 3000 && i % 5 == 0) {
                // outer front wheel = right front when turning left
                for (const auto& wh : v.wheels()) if ((wh.steer || (v.tracked() && wh.axle == 0)) && wh.side < 0) {
                    Vec3 p = v.body().nodes[static_cast<std::size_t>(wh.hub)].pos;
                    minX = std::min(minX, p.x); maxX = std::max(maxX, p.x); minY = std::min(minY, p.y); maxY = std::max(maxY, p.y);
                }
                std::vector<Vec3> corners;
                for (int c : v.chassisNodes()) corners.push_back(v.body().nodes[static_cast<std::size_t>(c)].pos);
                bodySamples.push_back(corners);
            }
        }
        double tyreW = prof.axles[0].tyre.width * (prof.axles[0].tyre.dual ? 2.0 : 1.0);
        double kerb = 0.5 * ((maxX - minX) + (maxY - minY)) + tyreW;
        Vec3 centre{0.5 * (minX + maxX), 0.5 * (minY + maxY), 0};
        double rmax = 0;
        for (auto& smp : bodySamples) for (auto& p : smp) rmax = std::max(rmax, std::hypot(p.x - centre.x, p.y - centre.y));
        // lattice nodes sit on the body width; mirrors/bumper overhang are not modelled, so this is a lower bound
        double wall = 2 * rmax;
        out["kerb_to_kerb_m"] = std::round(kerb * 100) / 100;
        out["kerb_to_kerb_ref_m"] = prof.turningCircleRef;
        if (prof.turningCircleRef > 0) out["kerb_to_kerb_error_pct"] = std::round((kerb / prof.turningCircleRef - 1) * 1000) / 10;
        out["wall_to_wall_m"] = std::round(wall * 100) / 100;
        out["wall_to_wall_ref_m"] = prof.wallToWallRef;
        if (prof.wallToWallRef > 0) out["wall_to_wall_error_pct"] = std::round((wall / prof.wallToWallRef - 1) * 1000) / 10;
    }
    // 1b. Tracked vehicles: neutral pivot turn (full steer, gearbox in neutral, 60 % throttle).
    if (prof.tracks.enabled) {
        World w; w.terrain.load(flat);
        w.addVehicle(prof, 0, 0, 0);
        Vehicle& v = *w.vehicles[0];
        startRunning(v);
        DriverInputs in; in.ignition = true; in.gear = 0; in.autoSelector = 'N';
        Vec3 p0 = v.position(); double yaw0 = v.telemetry().yaw, turned = 0, prevYaw = yaw0;
        for (int i = 0; i < 1000; ++i) {
            in.steeringWheelDeg = prof.steering.lockToLockDeg / 2;
            in.throttle = i > 100 ? 0.6 : 0.0;
            in.brake = i < 50 ? 1.0 : 0.0;   // automatics: brake-shift interlock out of P into N
            w.tick({in});
            double y = v.telemetry().yaw;
            turned += wrapAngle(y - prevYaw); prevYaw = y;
        }
        Vec3 p1 = v.position();
        out["pivot_capable"] = prof.tracks.pivotInNeutral;
        out["pivot_turn_deg_in_9s"] = std::round(rad2deg(turned) * 10) / 10;
        out["pivot_drift_m"] = std::round(std::hypot(p1.x - p0.x, p1.y - p0.y) * 100) / 100;
        double gp = (prof.curbMass * kGravity) / (2 * prof.tracks.width * prof.tracks.contactLength);
        out["nominal_ground_pressure_kpa"] = std::round(gp / 100) / 10;
    }
    // 2. Braking 50 -> 0 km/h (full pedal, dry asphalt), and 3. acceleration 0 -> 50 km/h.
    {
        World w; w.terrain.load(flat);
        w.addVehicle(prof, 0, 0, 0);
        Vehicle& v = *w.vehicles[0];
        startRunning(v);
        AutoDriver d;
        AutoDriverPlan p; p.path = {{0, 0, 0}, {3000, 0, 0}}; p.cruiseKph = 200; p.stopAtEnd = false; p.doProcedure = false;
        d.setPlan(p);
        double t50 = -1, tStart = -1;
        while (w.time() < 120) {
            DriverInputs in = d.update(v, World::kControlDt);
            in.throttle = in.throttle > 0 ? 1.0 : in.throttle;
            w.tick({in});
            if (tStart < 0 && v.telemetry().speed > 0.3) tStart = w.time();
            if (v.telemetry().speedKph >= 50) { t50 = w.time() - tStart; break; }
        }
        out["accel_0_50_kph_s"] = std::round(t50 * 100) / 100;
        Vec3 p0 = v.position(); double tb = w.time();
        DriverInputs in; in.ignition = true; in.brake = 1; in.clutch = 1; in.gear = 0;
        while (v.telemetry().speed > 0.05 && w.time() - tb < 30) w.tick({in});
        double dist = (v.position() - p0).length();
        out["stopping_distance_50kph_m"] = std::round(dist * 100) / 100;
        out["mean_decel_g"] = std::round((13.889 * 13.889 / (2 * dist) / kGravity) * 100) / 100;
        out["damage_broken_beams"] = v.body().stats.brokenBeams;
    }
    // 4. Handbrake hold on 12 % and 20 % grades.
    for (double grade : {12.0, 20.0}) {
        World w;
        Json m = flat;
        Json ramp = Json::object();
        ramp["center"] = Json::array(); ramp["center"].push(0.0); ramp["center"].push(0.0);
        ramp["width"] = 12.0; ramp["grade_percent"] = grade; ramp["up_length"] = 60.0; ramp["top_length"] = 20.0; ramp["down_length"] = 60.0;
        m["ramps"] = Json::array(); m["ramps"].push(ramp);
        w.terrain.load(m);
        w.addVehicle(prof, -40 + 30, 0, 0);  // on the up-slope, facing uphill
        Vehicle& v = *w.vehicles[0];
        DriverInputs in; in.handbrake = 1;
        Vec3 p0 = v.position();
        for (int i = 0; i < 500; ++i) w.tick({in});
        double roll = (v.position() - p0).length();
        out[std::string("handbrake_hold_") + std::to_string(static_cast<int>(grade)) + "pct_rollback_m"] = std::round(roll * 1000) / 1000;
    }
    // 5. Top speed and high-speed stability (flat out on a long straight, up to 200 km/h scenarios).
    {
        World w; w.terrain.load(flat);
        Json longFlat = Json::object(); longFlat["extent"] = 5000.0;
        w.terrain.load(longFlat);
        w.addVehicle(prof, -4900, 0, 0);
        Vehicle& v = *w.vehicles[0];
        startRunning(v);
        AutoDriver d;
        AutoDriverPlan p; p.path = {{-4900, 0, 0}, {4900, 0, 0}}; p.cruiseKph = 300; p.stopAtEnd = false; p.doProcedure = false;
        d.setPlan(p);
        double vmax = 0; bool finite = true;
        // track the last 10 s to tell whether speed has levelled off and whether the rev limit is reached
        std::vector<double> recent;
        while (w.time() < 240 && v.position().x < 4800) {
            DriverInputs in = d.update(v, World::kControlDt);
            if (in.throttle > 0) in.throttle = 1.0;
            w.tick({in});
            vmax = std::max(vmax, v.telemetry().speedKph);
            finite = finite && std::isfinite(v.position().x);
            recent.push_back(v.telemetry().speedKph);
        }
        const auto& ps = v.powertrain().state();
        double gainLast10s = recent.size() > 1000 ? recent.back() - recent[recent.size() - 1000] : 99;
        out["top_speed_kph"] = std::round(vmax * 10) / 10;
        out["top_speed_gear"] = ps.gear;
        out["top_speed_rpm"] = std::round(ps.engineRpm);
        out["top_speed_limited_by"] = ps.engineRpm > 0.97 * prof.engine.redlineRpm ? "engine speed limit (redline/governor): gearing-limited"
                                     : (gainLast10s < 0.5 ? "power vs road load (levelled off below rev limit)" : "run length (still accelerating)");
        out["high_speed_stable"] = finite && std::fabs(v.position().y) < 1.0 && v.body().stats.brokenBeams == 0;
    }
    std::puts(out.dump(2).c_str());
    return 0;
}

int main(int argc, char** argv) {
    std::string lessonPath, dataDir = "data", replayPath, recordPath, reportPath, csvPath, telemetry, validatePath, weatherArg;
    bool autoDrive = false, printLog = false, realtime = false, serve = false;
    int instructorPort = 0;
    std::string beamngPath, beamngCheckPath;
    std::vector<std::string> motionPaths;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "--lesson") lessonPath = next();
        else if (a == "--data") dataDir = next();
        else if (a == "--auto") autoDrive = true;
        else if (a == "--replay") replayPath = next();
        else if (a == "--record") recordPath = next();
        else if (a == "--report") reportPath = next();
        else if (a == "--csv") csvPath = next();
        else if (a == "--log") printLog = true;
        else if (a == "--telemetry") telemetry = next();
        else if (a == "--instructor-port") instructorPort = std::atoi(next().c_str());
        else if (a == "--realtime") realtime = true;
        else if (a == "--serve") { serve = true; realtime = true; if (instructorPort == 0) instructorPort = 9100; }
        else if (a == "--validate-vehicle") validatePath = next();
        else if (a == "--weather") weatherArg = next();
        else if (a == "--beamng") beamngPath = next();
        else if (a == "--motion") motionPaths.push_back(next());
        else if (a == "--beamng-check") beamngCheckPath = next();
        else { usage(); return a == "--help" || a == "-h" ? 0 : 2; }
    }
    try {
        if (!validatePath.empty()) return validateVehicle(validatePath);
        if (!beamngCheckPath.empty()) {
            BeamngConfig cfg = BeamngConfig::loadFile(beamngCheckPath);
            cfg.lockstep = false;   // a check must not pause the simulator
            BeamngBridge b(cfg);
            std::string err;
            if (!b.connect(&err)) { std::fprintf(stderr, "BeamNG.tech: %s\n", err.c_str()); return 1; }
            std::printf("BeamNG.tech reachable at %s:%d, protocol %s\n", cfg.host.c_str(), cfg.port, cfg.protocolVersion.c_str());
            Json v = b.currentVehicles(&err);
            if (v.isNull()) { std::fprintf(stderr, "cannot list vehicles: %s\n", err.c_str()); return 1; }
            std::printf("%zu vehicle(s) in the running level:\n", v.size());
            for (const auto& kv : v.members()) std::printf("  %-20s model %s\n", kv.first.c_str(), kv.second.get("model", "?").c_str());
            b.close();
            return 0;
        }
        if (!replayPath.empty()) {
            Json rec = Json::loadFile(replayPath);
            if (rec.get("physics", "ids") == std::string("beamng.tech")) {
                std::fprintf(stderr, "this recording was driven with BeamNG.tech physics; IDS cannot re-simulate it (see docs/BEAMNG.md)\n");
                return 1;
            }
            std::uint64_t h = 0;
            Json rep = Session::replay(rec, dataDir, &h);
            bool scoreMatch = rep["score"].num() == rec["report"]["score"].num() && rep["passed"].boolean() == rec["report"]["passed"].boolean();
            bool hashMatch = rep["final_state_hash"].str() == rec["final_state_hash"].str();
            std::printf("replay: score %.1f (recorded %.1f) %s, state hash %s (recorded %s) %s\n",
                        rep["score"].num(), rec["report"]["score"].num(), scoreMatch ? "MATCH" : "MISMATCH",
                        rep["final_state_hash"].str().c_str(), rec["final_state_hash"].str().c_str(), hashMatch ? "MATCH" : "MISMATCH");
            if (!reportPath.empty()) rep.saveFile(reportPath);
            return scoreMatch && hashMatch ? 0 : 1;
        }
        if (lessonPath.empty()) { usage(); return 2; }

        Session s;
        std::string err;
        if (!s.load(lessonPath, dataDir, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
        if (!telemetry.empty()) {
            auto c = telemetry.find(':');
            s.enableTelemetry(telemetry.substr(0, c), std::atoi(telemetry.substr(c + 1).c_str()));
        }
        for (auto& mp : motionPaths) {
            err.clear();
            MotionConfig mc = MotionConfig::loadFile(mp, &err);
            if (!err.empty() || !s.addMotion(mc, &err)) { std::fprintf(stderr, "error: --motion %s: %s\n", mp.c_str(), err.c_str()); return 1; }
            std::fprintf(stderr, "motion platform \"%s\" (tuning %s) follows slot %d, %zu output(s)%s\n", mc.name.c_str(), mc.tuningStatus.c_str(),
                         mc.slot, mc.outputs.size(), realtime ? "" : " - note: without --realtime or --serve the cueing runs in wall-clock time only");
        }
        {   // offline licence (docs/LICENSING.md): only network stations are checked, never test runs
            const LicenceStatus lic = licence::checkInstalled(dataDir);
            Json si = lic.toJson();
            si["role"] = serve ? "network_station" : "headless";
            si["host"] = licence::hostName();
            s.stationInfo = si;
            if (instructorPort && lic.shouldWarn()) std::fprintf(stderr, "licence: %s\n", lic.message.c_str());
            if (instructorPort && lic.shouldBlock()) {
                std::fprintf(stderr, "error: this station is not licensed (site policy \"block\"). Station ID %s.\n"
                                     "Send the output of 'ids_licence request' to the licence issuer, then 'ids_licence install licence.json'.\n", lic.stationId.c_str());
                return 3;
            }
        }
        if (instructorPort && !s.enableInstructorPort(instructorPort)) std::fprintf(stderr, "warning: cannot bind instructor port %d\n", instructorPort);
        if (!weatherArg.empty()) {
            Json r = s.command("weather " + weatherArg);
            if (!r["ok"].boolean()) { std::fprintf(stderr, "error: --weather: %s\n", r["error"].str().c_str()); return 1; }
        }
        std::unique_ptr<BeamngBridge> beamng;
        if (!beamngPath.empty()) {
            beamng.reset(new BeamngBridge(BeamngConfig::loadFile(beamngPath)));
            if (!beamng->connect(&err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
            s.world.external = beamng.get();
            std::fprintf(stderr, "BeamNG.tech bridge: %s, inputs from %s\n", beamng->config().lockstep ? "lockstep" : "realtime",
                         beamng->inputsFromBeamng() ? "BeamNG" : "IDS");
        }

        // Reference drivers, one per driver slot (shared sessions have several). In --serve mode a
        // slot with a joined driver station (ids_viewer --join) takes that station's inputs instead.
        const bool sharedRun = s.slots() > 1 || s.traffic.enabled();
        std::vector<std::vector<AutoDriverPlan>> legs;
        std::vector<AutoDriver> drivers;
        std::vector<std::size_t> leg;
        auto slotLessonFile = [&](int i) { return s.shared ? dataDir + "/lessons/" + s.lessonOf(i).id + ".json" : s.lessonPath; };
        auto loadLegs = [&]() {
            legs.assign(static_cast<std::size_t>(s.slots()), {});
            drivers.assign(static_cast<std::size_t>(s.slots()), AutoDriver{});
            leg.assign(static_cast<std::size_t>(s.slots()), 0);
            for (int i = 0; i < s.slots(); ++i) {
                auto ui = static_cast<std::size_t>(i);
                legs[ui] = AutoDriverPlan::fromLessonJson(Json::loadFile(slotLessonFile(i))["autodriver"]);
                if (!legs[ui].empty()) drivers[ui].setPlan(legs[ui][0]);
            }
        };
        if (autoDrive) {
            loadLegs();
            if (legs[0].empty()) { std::fprintf(stderr, "lesson has no autodriver legs\n"); return 1; }
        }

        std::ofstream csv;
        if (!csvPath.empty()) {
            csv.open(csvPath);
            csv << "t,x,y,z,yaw_deg,pitch_deg,roll_deg,speed_kph,ax,ay,az,rpm,gear,steer_deg,throttle,brake,clutch,ffb_nm,score\n";
        }
        auto wall = std::chrono::steady_clock::now();
        std::uint64_t generation = s.generation();
        double timeLimit = 0;
        for (int i = 0; i < s.slots(); ++i) timeLimit = std::max(timeLimit, s.lessonOf(i).timeLimit);
        while (!s.finished() || serve) {
            if (serve && s.generation() != generation) {   // instructor loaded or restarted a lesson
                generation = s.generation();
                if (autoDrive) loadLegs();
                timeLimit = 0;
                for (int i = 0; i < s.slots(); ++i) timeLimit = std::max(timeLimit, s.lessonOf(i).timeLimit);
            }
            s.pollNetwork();
            std::vector<DriverInputs> ins(static_cast<std::size_t>(s.slots()));
            for (int i = 0; i < s.slots(); ++i) {
                auto ui = static_cast<std::size_t>(i);
                DriverInputs in;
                if (s.stationInput(i, in)) { ins[ui] = in; continue; }   // a trainee at a joined driver station
                if (beamng && beamng->inputsFromBeamng() && !autoDrive) { ins[ui] = beamng->driverInputs(i); continue; }   // trainee drives in BeamNG
                if (autoDrive && ui < legs.size() && !legs[ui].empty()) {
                    AutoDriver& d = drivers[ui];
                    if ((sharedRun || !s.world.terrain.controls().empty() || !s.hazards.empty()) && !d.plan().reverse) {
                        bool urgent = false;
                        double cap = s.advisorySpeed(i, d.plan().path, d.targetIndex(), &urgent);
                        d.setSpeedCap(cap, urgent);
                    }
                    DriverConditions dc = s.driverConditions(i);
                    d.setConditions(dc.headlights, dc.fogLights, dc.wipers, dc.maxKph, dc.blackout, dc.nightVision);
                    for (auto& c : d.takeCommands()) s.command(i > 0 ? "@" + std::to_string(i) + " " + c : c);   // trailer controls
                    in = d.update(*s.world.vehicles[ui], World::kControlDt);
                    if (d.done() && leg[ui] + 1 < legs[ui].size()) d.setPlan(legs[ui][++leg[ui]]);
                } else if (i > 0 || serve) {
                    in.handbrake = 1;   // nobody at this station: parked
                }
                ins[ui] = in;
            }
            s.tickAll(ins);
            if (beamng && !beamng->ok()) { std::fprintf(stderr, "error: BeamNG.tech bridge stopped: %s\n", beamng->error().c_str()); return 1; }
            const DriverInputs& in = ins[0];
            if (csv.is_open() && !s.paused) {
                const auto& t = s.world.vehicles[0]->telemetry();
                const auto& ps = s.world.vehicles[0]->powertrain().state();
                char b[400];
                std::snprintf(b, sizeof b, "%.2f,%.3f,%.3f,%.3f,%.2f,%.2f,%.2f,%.2f,%.3f,%.3f,%.3f,%.0f,%d,%.1f,%.3f,%.3f,%.3f,%.2f,%.1f\n",
                              s.world.time(), t.position.x, t.position.y, t.position.z, rad2deg(t.yaw), rad2deg(t.pitch), rad2deg(t.roll), t.speedKph,
                              t.accelBody.x, t.accelBody.y, t.accelBody.z, ps.engineRpm, ps.gear, t.steeringWheelDeg, in.throttle, in.brake, in.clutch, t.ffbTorqueNm, s.assessor.score());
                csv << b;
            }
            if (realtime) {
                wall += std::chrono::milliseconds(10);
                std::this_thread::sleep_until(wall);
            } else if (s.paused) break;  // nothing will un-pause a non-realtime run
            if (!autoDrive && !realtime && instructorPort == 0 && s.world.time() > timeLimit + 1) break;
        }
        if (s.slots() > 1 || s.shared) {
            Json all = Json::object();
            all["shared_session"] = s.sharedId;
            Json reps = Json::array();
            for (int i = 0; i < s.slots(); ++i) { Json r = s.assessorOf(i).report(); r["slot"] = i; r["label"] = s.slotLabel(i); reps.push(r); }
            all["drivers"] = reps;
            if (printLog) for (auto& l : s.log) std::puts(l.c_str());
            std::puts(all.dump(2).c_str());
            if (!reportPath.empty()) all.saveFile(reportPath);
            if (!recordPath.empty()) { Json rec = s.recording(); if (beamng) rec["physics"] = "beamng.tech"; rec.saveFile(recordPath, -1); }
            return 0;
        }
        Json rep = s.assessor.report();
        if (printLog) for (auto& l : s.log) std::puts(l.c_str());
        std::puts(rep.dump(2).c_str());
        if (!reportPath.empty()) rep.saveFile(reportPath);
        if (!recordPath.empty()) { Json rec = s.recording(); if (beamng) rec["physics"] = "beamng.tech"; rec.saveFile(recordPath, -1); }
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}
