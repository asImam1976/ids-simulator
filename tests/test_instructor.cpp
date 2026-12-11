// IDS Engine - tests for the instructor-station protocol additions, step replay and trainee records.
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include <vector>
#include "ids/autodriver.h"
#include "ids/records.h"
#include "ids/replay_player.h"
#include "ids/session.h"

using namespace ids;
namespace fs = std::filesystem;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, ...) do { if (cond) { ++g_pass; } else { ++g_fail; std::printf("  FAIL %s:%d: %s  ", __FILE__, __LINE__, #cond); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static const std::string D = IDS_DATA_DIR;
static const std::string kLesson = "basic_moveoff_stop";

// Drive a lesson with the reference driver, with instructor actions part-way through.
static void driveWithInstructor(Session& s) {
    auto legs = AutoDriverPlan::fromLessonJson(Json::loadFile(s.lessonPath)["autodriver"]);
    AutoDriver d; std::size_t leg = 0; d.setPlan(legs[0]);
    while (!s.finished()) {
        if (s.world.tickCount() == 300) { s.command("note trainee hesitated at move-off"); s.command("penalty 2 late mirror check"); }
        DriverInputs in = d.update(*s.world.vehicles[0], World::kControlDt);
        if (d.done() && leg + 1 < legs.size()) d.setPlan(legs[++leg]);
        s.tick(in);
    }
}

static void testStationCommands() {
    Session s;
    CHECK(s.load(D + "/lessons/" + kLesson + ".json", D), "load");
    Json info = s.command("info");
    CHECK(info["lesson"].str() == kLesson, "info lesson id");
    CHECK(!info["vehicle"].str().empty() && info["faults"].isObject(), "info carries vehicle and faults");
    Json ls = s.command("lessons");
    CHECK(ls["lessons"].size() >= 5, "lessons lists the data folder (%zu)", ls["lessons"].size());
    Json tr = s.command("trainee NA/12345 Cpl Amina Bello");
    CHECK(tr["trainee_id"].str() == "NA/12345" && s.traineeName == "Cpl Amina Bello", "trainee tag");
    CHECK(!s.command("load ../../etc/passwd")["ok"].boolean(), "load refuses paths");
    CHECK(!s.command("load no_such_lesson")["ok"].boolean(), "load refuses unknown lessons");
    CHECK(s.lesson.id == kLesson, "failed load keeps the running lesson");
    std::uint64_t g0 = s.generation();
    Json ld = s.command("load basic_hill_start");
    CHECK(ld["ok"].boolean() && s.lesson.id == "basic_hill_start" && s.generation() == g0 + 1, "load switches lesson");
    CHECK(s.traineeId == "NA/12345", "trainee survives a lesson change");
    Json lg = s.command("log 0");
    CHECK(lg["lines"].size() >= 1 && lg["next"].num() == lg["lines"].size(), "log returns lines");
    Json lg2 = s.command("log 99999");
    CHECK(lg2["from"].num() == 0, "log with a stale index restarts from 0");
    CHECK(s.command("fault oil_warning")["ok"].boolean() && s.command("info")["faults"]["oil_warning"].boolean(), "fault visible in info");
}

static void testFetchRecordingAndReplayPlayer() {
    Session s;
    s.load(D + "/lessons/" + kLesson + ".json", D);
    s.command("trainee NA/777 Pte Musa");
    driveWithInstructor(s);
    // Reassemble the recording from chunks, as the instructor station does over UDP.
    std::string all;
    long long off = 0, total = -1;
    int chunks = 0; bool offsetsOk = true;
    while (total < 0 || off < total) {
        Json r = s.command("fetch_recording " + std::to_string(off));
        total = static_cast<long long>(r["total"].num());
        offsetsOk = offsetsOk && static_cast<long long>(r["offset"].num()) == off;
        all += r["data"].str(); off += static_cast<long long>(r["data"].str().size());
        if (++chunks > 100000 || r["data"].str().empty()) break;
    }
    CHECK(offsetsOk, "chunk offsets");
    CHECK(all == s.recording().dump(), "chunked recording reassembles exactly (%zu bytes, %d chunks)", all.size(), chunks);
    Json rec = Json::parse(all);
    CHECK(rec["trainee_id"].str() == "NA/777", "recording carries trainee");

    std::uint64_t h = 0;
    Json rep = Session::replay(rec, D, &h);
    ReplayPlayer p;
    std::string err;
    CHECK(p.load(rec, D, &err), "player load %s", err.c_str());
    int guard = 0;
    while (p.step(97) && ++guard < 100000) {}
    CHECK(p.done() && p.hashMatches(), "step replay matches recorded hash (%s vs %s)", p.replayHash().c_str(), p.recordedHash().c_str());
    char hb[32]; std::snprintf(hb, sizeof hb, "%016llx", static_cast<unsigned long long>(h));
    CHECK(p.replayHash() == hb, "step replay equals Session::replay");
    CHECK(p.report()["events"].dump() == rec["report"]["events"].dump(), "step replay reproduces events");
    CHECK(p.samples().size() > 100 && p.sampleAt(5.0) && std::fabs(p.sampleAt(5.0)->t - 5.0) < 0.011, "samples indexed by time");

    // A tampered recording must not verify.
    Json bad = Json::parse(all);
    Json inputs = Json::array();
    const std::size_t mid = bad["inputs"].size() / 2;
    for (std::size_t i = 0; i < bad["inputs"].size(); ++i) {
        const Json& e = bad["inputs"][i];
        if (i != mid) { inputs.push(e); continue; }
        Json in = e[static_cast<std::size_t>(1)];
        in["sw"] = in["sw"].num() + 90.0;
        Json ne = Json::array(); ne.push(e[static_cast<std::size_t>(0)]); ne.push(in);
        inputs.push(ne);
    }
    bad["inputs"] = inputs;
    ReplayPlayer q; q.load(bad, D);
    while (q.step(500)) {}
    CHECK(!q.hashMatches(), "altered inputs fail verification");
}

static void testRecords() {
    fs::path dir = fs::temp_directory_path() / ("ids_records_test_" + std::to_string(std::rand()));
    fs::remove_all(dir);
    RecordsDb db;
    std::string err;
    CHECK(db.open(dir.string(), &err), "open %s", err.c_str());
    Trainee t; t.id = "NA/12345"; t.rank = "Cpl"; t.name = "Amina Bello"; t.unit = "NASST"; t.course = "Basic driver 1/26";
    CHECK(db.saveTrainee(t, &err), "save trainee %s", err.c_str());
    Trainee bad; bad.id = "x y";
    CHECK(!db.saveTrainee(bad), "invalid service number refused");
    t.unit = "NASST Ojo"; CHECK(db.saveTrainee(t) && db.trainees().size() == 1 && db.findTrainee("NA/12345")->unit == "NASST Ojo", "update in place");

    Session s; s.load(D + "/lessons/" + kLesson + ".json", D);
    s.command("trainee NA/12345 Cpl Amina Bello");
    driveWithInstructor(s);
    Json rep = s.assessor.report(); rep["trainee_id"] = s.traineeId;
    Json info = s.command("info");
    SessionRecord r = SessionRecord::fromReport(rep, s.recording(), info);
    r.instructor = "Sgt Okafor"; r.station = "127.0.0.1:9100"; r.remarks = "Good stop line control.";
    CHECK(r.traineeId == "NA/12345" && r.notes.size() == 1 && r.penaltyEvents >= 1, "record from report (notes %zu)", r.notes.size());
    std::string id1 = db.addSession(r, s.recording(), &err);
    CHECK(!id1.empty(), "add session %s", err.c_str());
    SessionRecord r2 = r; r2.score = 40; r2.passed = false;
    std::string id2 = db.addSession(r2, Json(), &err);
    CHECK(!id2.empty() && id2 != id1, "second session gets a distinct id");

    RecordsDb db2; db2.open(dir.string());
    CHECK(db2.trainees().size() == 1 && db2.sessions().size() == 2, "records persist (%zu sessions)", db2.sessions().size());
    auto hist = db2.sessionsFor("NA/12345");
    CHECK(hist.size() == 2, "history for trainee");
    auto prog = db2.progress("NA/12345");
    CHECK(prog.size() == 1 && prog[0].attempts == 2 && prog[0].passes == 1 && prog[0].bestScore == r.score, "lesson progress");
    const SessionRecord* s1 = db2.findSession(id1);
    Json rec = s1 ? db2.loadRecording(*s1) : Json();
    CHECK(rec.isObject() && rec["final_state_hash"].str() == s1->stateHash, "replay stored with session");
    ReplayPlayer p; p.load(rec, D); while (p.step(1000)) {}
    SessionRecord upd = *s1; upd.verified = p.hashMatches() ? 1 : 0;
    CHECK(db2.updateSession(upd) && db2.findSession(id1)->verified == 1, "stored replay verifies");

    std::string csv = (dir / "all.csv").string(), ev = (dir / "events.csv").string(), htm = (dir / "t.html").string(), pdf = (dir / "t.pdf").string();
    CHECK(db2.exportCsv(csv) && db2.exportEventsCsv(ev, "NA/12345") && db2.exportHtml("NA/12345", htm) && db2.exportPdf("NA/12345", pdf), "exports written");
    auto slurp = [](const std::string& f) { std::ifstream i(f, std::ios::binary); std::stringstream ss; ss << i.rdbuf(); return ss.str(); };
    std::string c = slurp(csv);
    CHECK(std::count(c.begin(), c.end(), '\n') == 3 && c.find("Amina Bello") != std::string::npos, "csv rows");
    CHECK(slurp(ev).find("trainee hesitated") != std::string::npos, "events csv includes notes");
    CHECK(slurp(htm).find("Good stop line control.") != std::string::npos, "html remarks");
    std::string pd = slurp(pdf);
    CHECK(pd.rfind("%PDF-1.4", 0) == 0 && pd.find("%%EOF") != std::string::npos && pd.find("Amina Bello") != std::string::npos, "pdf structure");
    // xref offsets must point at objects
    std::size_t sx = pd.rfind("startxref\n");
    long long xo = std::atoll(pd.c_str() + sx + 10);
    CHECK(pd.compare(static_cast<std::size_t>(xo), 4, "xref") == 0, "pdf startxref valid");
    std::size_t first = pd.find("0000000000 65535 f \n") + 20;
    long long o1 = std::atoll(pd.c_str() + first);
    CHECK(pd.compare(static_cast<std::size_t>(o1), 7, "1 0 obj") == 0, "pdf xref entries valid");
    fs::remove_all(dir);
}

// UDP loopback: instructor commands and the telemetry subscription used by ids_instructor.
static void testUdpLoopback() {
    Session s;
    s.load(D + "/lessons/" + kLesson + ".json", D);
    int port = 0;
    for (int p = 19100; p < 19150 && !port; ++p) if (s.enableInstructorPort(p)) port = p;
    CHECK(port != 0, "bind instructor port");
    UdpSocket cli, tel;
    int telPort = 0;
    for (int p = 19200; p < 19250 && !telPort; ++p) if (tel.bind(p)) telPort = p;
    CHECK(cli.open() && telPort != 0, "client sockets");
    auto ask = [&](const std::string& cmd) {
        cli.sendTo("127.0.0.1", port, cmd.data(), cmd.size());
        char buf[65536];
        for (int i = 0; i < 200; ++i) {
            s.pollNetwork();
            int n = cli.receive(buf, sizeof buf - 1);
            if (n > 0) return Json::parse(std::string(buf, static_cast<std::size_t>(n)));
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return Json();
    };
    CHECK(ask("subscribe " + std::to_string(telPort))["ok"].boolean(), "subscribe");
    Json info = ask("info");
    CHECK(info["lesson"].str() == kLesson, "info over UDP");
    Json q = ask("penalty 4 test");
    CHECK(q["queued"].str() == "penalty 4 test", "simulation commands are queued for the next tick");
    s.tick(DriverInputs{});
    CHECK(s.assessor.score() == 96, "queued penalty applied at the tick boundary (score %.1f)", s.assessor.score());
    s.pollNetwork();
    char buf[512]; int n = 0;
    for (int i = 0; i < 200 && n <= 0; ++i) { n = tel.receive(buf, sizeof buf); if (n <= 0) { s.pollNetwork(); std::this_thread::sleep_for(std::chrono::milliseconds(1)); } }
    CHECK(n == static_cast<int>(sizeof(TelemetryPacketV1)) && std::memcmp(buf, "IDS1", 4) == 0, "subscriber receives telemetry (%d bytes)", n);
    Json rep = ask("report");
    CHECK(rep.has("score") && rep.has("trainee_id"), "report over UDP");
}

int main() {
    std::vector<std::pair<const char*, std::function<void()>>> tests = {
        {"instructor station commands", testStationCommands},
        {"chunked recording and step replay", testFetchRecordingAndReplayPlayer},
        {"trainee records and exports", testRecords},
        {"udp loopback (commands, telemetry subscription)", testUdpLoopback},
    };
    for (auto& [name, fn] : tests) {
        int before = g_fail;
        fn();
        std::printf("%-40s %s\n", name, g_fail == before ? "ok" : "FAILED");
    }
    std::printf("\n%d checks passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
