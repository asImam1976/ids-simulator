// IDS Engine - tests for convoy driving (docs/CONVOY.md): line-up on the route, AI lead and
// followers, contact keeping, spacing / speed / order scoring, halts, the debus point, instructor
// commands and exact replay. On the shipped Kaduna map (real OpenStreetMap data).
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>
#include "ids/autodriver.h"
#include "ids/session.h"

using namespace ids;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, ...) do { if (cond) { ++g_pass; } else { ++g_fail; std::printf("  FAIL %s:%d: %s  ", __FILE__, __LINE__, #cond); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static const std::string D = IDS_DATA_DIR;
static const std::string kLoop = D + "/lessons/convoy_kaduna_town_loop.json";
static const std::string kSingle = D + "/lessons/convoy_kaduna_single.json";
static const bool kTrace = std::getenv("CONVOY_TRACE") != nullptr;

static int countEvents(const Assessor& a, const std::string& rule, const std::string& text = "") {
    int n = 0;
    for (auto& e : a.events()) if (e.rule == rule && (text.empty() || e.message.find(text) != std::string::npos)) ++n;
    return n;
}

// Reference drivers for every slot (as ids_headless --auto); `capped` false drives without advice.
struct Drivers {
    std::vector<AutoDriver> d;
    std::vector<bool> parked;
    bool convoyAdvice = true;
    explicit Drivers(const Session& s) {
        for (int i = 0; i < s.slots(); ++i) {
            auto legs = AutoDriverPlan::fromLessonJson(Json::loadFile(D + "/lessons/" + s.lessonOf(i).id + ".json")["autodriver"]);
            d.emplace_back(); d.back().setPlan(legs[0]);
        }
        parked.assign(d.size(), false);
    }
    std::vector<DriverInputs> inputs(Session& s) {
        std::vector<DriverInputs> in(d.size());
        for (std::size_t i = 0; i < d.size(); ++i) {
            if (parked[i]) { in[i].handbrake = 1; continue; }
            bool urgent = false;
            double cap = convoyAdvice ? s.advisorySpeed(static_cast<int>(i), d[i].plan().path, d[i].targetIndex(), &urgent)
                                      : s.traffic.advisorySpeed(s.world, static_cast<int>(i), d[i].plan().path, d[i].targetIndex(), &urgent);
            d[i].setSpeedCap(cap, urgent);
            in[i] = d[i].update(*s.world.vehicles[i], World::kControlDt);
        }
        return in;
    }
};

static void trace(const Session& s) {
    if (!kTrace || s.world.tickCount() % 500 != 0) return;
    std::printf("  t=%6.1f %-10s", s.world.time(), s.convoy.state().c_str());
    for (int k = 0; k < s.convoy.members(); ++k) std::printf(" | s=%6.1f gap=%6.1f", s.convoy.memberS(k), k ? s.convoy.gapAhead(k) : 0.0);
    std::printf("\n");
}

static void testLoadErrors() {
    std::printf("load errors\n");
    Json j = Json::loadFile(kLoop);
    auto tryLoad = [&](const Json& doc, const std::string& expect) {
        // the system temp folder: "/tmp" does not exist on Windows (an uncaught write error aborted the test there)
        std::string path = (std::filesystem::temp_directory_path() / "ids_convoy_bad.json").string();
        Session s; std::string err;
        bool ok = true;
        try { doc.saveFile(path); ok = s.load(path, D, &err); } catch (const std::exception& e) { err = e.what(); CHECK(false, "%s", err.c_str()); return; }
        CHECK(!ok && err.find(expect) != std::string::npos, "expected '%s', got '%s'", expect.c_str(), err.c_str());
    };
    Json a = j; a["convoy"]["spacing"]["min_m"] = 80.0;
    tryLoad(a, "spacing");
    Json b = j; Json mem = Json::array();
    for (std::size_t i = 0; i < j["convoy"]["members"].size(); ++i) if (!(j["convoy"]["members"][i].has("slot") && j["convoy"]["members"][i]["slot"].num() == 2)) mem.push(j["convoy"]["members"][i]);
    b["convoy"]["members"] = mem;
    tryLoad(b, "not a convoy member");
    Json c = j; c["convoy"]["speed_kph"] = 250.0;
    tryLoad(c, "speed_kph");
}

static void testLineUp() {
    std::printf("line-up and forming up\n");
    Session s; std::string err;
    CHECK(s.load(kLoop, D, &err), "%s", err.c_str());
    CHECK(s.convoy.enabled() && s.convoy.members() == 6, "members %d", s.convoy.members());
    CHECK(s.traffic.enabled(), "traffic carries the AI members");
    int ext = 0; for (auto& c : s.traffic.vehicles()) ext += c.external;
    CHECK(ext == 3, "AI members in traffic: %d", ext);
    // front to back, start gap between bumpers, on the route
    for (int k = 1; k < s.convoy.members(); ++k) {
        CHECK(s.convoy.memberS(k) < s.convoy.memberS(k - 1), "member %d behind %d", k, k - 1);
        CHECK(std::fabs(s.convoy.gapAhead(k) - 12.0) < 1.5, "start gap %d = %.2f", k, s.convoy.gapAhead(k));
    }
    // nobody (AI) moves before the start delay, a trainee waiting is not scored
    std::vector<DriverInputs> hold(3); for (auto& h : hold) h.handbrake = 1;
    for (int i = 0; i < 2000; ++i) s.tickAll(hold);
    CHECK(s.convoy.state() == "forming_up", "state %s", s.convoy.state().c_str());
    double lead0 = s.convoy.memberS(0);
    for (int i = 0; i < 400; ++i) s.tickAll(hold);
    CHECK(std::fabs(s.convoy.memberS(0) - lead0) < 1e-9, "lead held while forming up");
    CHECK(s.assessorOf(0).events().empty(), "no faults while forming up");
    // the instructor can send it off early
    Json r = s.command("convoy go");
    CHECK(r["ok"].boolean() && s.convoy.started(), "convoy go");
    for (int i = 0; i < 1000; ++i) s.tickAll(hold);
    CHECK(s.convoy.memberS(0) > lead0 + 10, "lead moving: %.1f m", s.convoy.memberS(0) - lead0);
}

static void testReferenceRun() {
    std::printf("reference convoy run (3 stations)\n");
    Session s; std::string err;
    CHECK(s.load(kLoop, D, &err), "%s", err.c_str());
    Drivers dr(s);
    bool halted = false; double haltLeadFront = 0;
    double minGapRolling = 1e9;
    while (!s.finished() && s.world.time() < 470) {
        s.tickAll(dr.inputs(s));
        trace(s);
        if (s.convoy.state() == "at_halt" && !halted) { halted = true; haltLeadFront = s.convoy.memberS(0) + 2.25; }
        for (int k = 1; k < s.convoy.members(); ++k) if (s.convoy.started()) minGapRolling = std::min(minGapRolling, s.convoy.gapAhead(k));
    }
    CHECK(s.finished(), "session finished by t=%.0f", s.world.time());
    CHECK(halted && std::fabs(haltLeadFront - 560) < 4, "halted at %.1f m", haltLeadFront);
    CHECK(s.convoy.arrived(), "lead at the debus point");
    CHECK(minGapRolling > 3.0, "no member ran into the one ahead (min gap %.1f m)", minGapRolling);
    for (int i = 0; i < 3; ++i) {
        const Assessor& a = s.assessorOf(i);
        CHECK(a.finishReason() == "completed", "slot %d: %s", i, a.finishReason().c_str());
        CHECK(countEvents(a, "collision") == 0, "slot %d collided", i);
        CHECK(countEvents(a, "convoy_order") == 0 && countEvents(a, "convoy_contact") == 0 && countEvents(a, "convoy_speed") == 0,
              "slot %d: order/contact/speed faults", i);
        CHECK(countEvents(a, "convoy_spacing", "closed up") == 0, "slot %d closed up", i);
        CHECK(countEvents(a, "convoy_spacing") <= 2, "slot %d: %d spacing faults", i, countEvents(a, "convoy_spacing"));
        CHECK(a.score() >= 90, "slot %d score %.0f", i, a.score());
        Json m = a.metrics();
        CHECK(m["convoy_position"].num() == (i == 0 ? 2 : i == 1 ? 4 : 5), "slot %d position %g", i, m["convoy_position"].num());
        CHECK(m["convoy_time_in_band_pct"].num() > 75, "slot %d in band %.1f%%", i, m["convoy_time_in_band_pct"].num());
    }
    // finishing order: front to back is not required, but everyone stopped in their place
    for (int k = 1; k < s.convoy.members(); ++k) CHECK(s.convoy.gapAhead(k) > 3.0 && s.convoy.gapAhead(k) < 61, "final gap %d = %.1f", k, s.convoy.gapAhead(k));
}

static void testContactKeeping() {
    std::printf("contact keeping: the lead waits for a trainee who does not move\n");
    Session s; std::string err;
    CHECK(s.load(kSingle, D, &err), "%s", err.c_str());
    std::vector<DriverInputs> hold(1); hold[0].handbrake = 1;
    double truck0 = s.convoy.memberS(2);
    for (int i = 0; i < 100 * 120; ++i) s.tickAll(hold);
    double gap = s.convoy.gapAhead(1);
    const auto& cc = s.convoy.config();
    CHECK(gap > cc.maxGap && gap < cc.lostGap + 10, "lead waits near the lost-contact distance: gap %.1f", gap);
    CHECK(std::fabs(s.convoy.memberS(2) - truck0) < 0.5, "AI truck behind the stopped trainee stays put");
    const Assessor& a = s.assessorOf(0);
    CHECK(countEvents(a, "convoy_spacing", "dropped back") >= 1, "dropped back scored");
}

static void testIndiscipline() {
    std::printf("speed and spacing faults: driving at 55 km/h without convoy discipline\n");
    Session s; std::string err;
    CHECK(s.load(kSingle, D, &err), "%s", err.c_str());
    s.command("convoy go");
    Drivers dr(s);
    dr.convoyAdvice = false;   // traffic advice only: follows the lead at a normal road gap
    AutoDriverPlan p = dr.d[0].plan(); p.cruiseKph = 55; dr.d[0].setPlan(p);
    while (!s.finished() && s.world.time() < 120) { s.tickAll(dr.inputs(s)); trace(s); }
    const Assessor& a = s.assessorOf(0);
    CHECK(countEvents(a, "convoy_spacing", "closed up") >= 1, "closed up scored");
    CHECK(countEvents(a, "collision") == 0, "no collision with the lead");
    Json m = a.metrics();
    CHECK(m["convoy_min_gap_m"].num() < s.convoy.config().minGap, "min gap %.1f", m["convoy_min_gap_m"].num());
}

static void testCommandsAndReplay() {
    std::printf("instructor commands and exact replay\n");
    Session s; std::string err;
    CHECK(s.load(kSingle, D, &err), "%s", err.c_str());
    Json st = s.command("convoy");
    CHECK(st["ok"].boolean() && st["convoy"]["members"].size() == 4, "status");
    CHECK(!s.command("convoy speed 500")["ok"].boolean(), "speed range");
    CHECK(!s.command("convoy spacing 50 20")["ok"].boolean(), "spacing order");
    CHECK(!s.command("convoy dance")["ok"].boolean(), "unknown sub-command");
    Json info = s.command("info");
    CHECK(info.has("convoy") && info["convoy_hud"].str().find("2nd of 4") != std::string::npos, "info: %s", info["convoy_hud"].str().c_str());
    Drivers dr(s);
    while (s.world.time() < 45) s.tickAll(dr.inputs(s));
    CHECK(s.command("convoy speed 20")["ok"].boolean() && s.convoy.config().speedKph == 20, "speed 20");
    CHECK(s.command("convoy spacing 20 50")["ok"].boolean() && s.convoy.config().maxGap == 50, "spacing 20 50");
    while (s.world.time() < 60) s.tickAll(dr.inputs(s));
    CHECK(s.command("convoy halt")["ok"].boolean(), "halt");
    while (s.world.time() < 80) s.tickAll(dr.inputs(s));
    CHECK(s.convoy.state() == "halted" && s.traffic.vehicles()[s.traffic.vehicles().size() - 3].speed < 0.01, "lead stopped on order (%s)", s.convoy.state().c_str());
    double leadAtHalt = s.convoy.memberS(0);
    s.command("convoy go");
    while (s.world.time() < 100) s.tickAll(dr.inputs(s));
    CHECK(s.convoy.memberS(0) > leadAtHalt + 20, "moving again");
    std::uint64_t h = s.stateHash();
    Json rec = s.recording();
    std::uint64_t h2 = 0;
    Session::replay(rec, D, &h2);
    CHECK(h == h2, "replay hash %llx vs %llx", static_cast<unsigned long long>(h), static_cast<unsigned long long>(h2));
}

int main() {
    testLoadErrors();
    testLineUp();
    testReferenceRun();
    testContactKeeping();
    testIndiscipline();
    testCommandsAndReplay();
    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
