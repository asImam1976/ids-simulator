// IDS Engine - tests for the session debrief (ids/debrief.h): numbered faults with positions from the
// replay, debrief notes with voice recordings (local folder and records server), the PDF handout.
#include <atomic>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include "ids/autodriver.h"
#include "ids/debrief.h"
#include "ids/records.h"
#include "ids/replay_player.h"
#include "ids/session.h"

using namespace ids;
namespace fs = std::filesystem;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, ...) do { if (cond) { ++g_pass; } else { ++g_fail; std::printf("  FAIL %s:%d: %s  ", __FILE__, __LINE__, #cond); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static const std::string D = IDS_DATA_DIR;
static const int kIt = 1000;   // fast PBKDF2 for tests

static fs::path freshDir(const std::string& name) {
    fs::path p = fs::temp_directory_path() / ("ids_test_" + name + "_" + std::to_string(std::random_device{}()));
    fs::remove_all(p);
    return p;
}
static std::string slurp(const fs::path& p) { std::ifstream f(p, std::ios::binary); std::stringstream ss; ss << f.rdbuf(); return ss.str(); }

static Json ev(double t, const std::string& rule, double penalty, bool critical = false) {
    Json e = Json::object(); e["t"] = t; e["rule"] = rule; e["message"] = rule + " message"; e["penalty"] = penalty; e["critical"] = critical;
    return e;
}

static std::vector<std::int16_t> tone(double seconds, int rate = 16000) {
    std::vector<std::int16_t> v(static_cast<std::size_t>(seconds * rate));
    for (std::size_t i = 0; i < v.size(); ++i) v[i] = static_cast<std::int16_t>(8000 * std::sin(i * 2 * 3.14159265 * 440 / rate));
    return v;
}

static void testBuild() {
    Json events = Json::array();
    events.push(ev(30, "stall", 5));
    events.push(ev(10, "lane_departure", 10));
    events.push(ev(20, "mirror_info", 0));            // advisory: not numbered
    events.push(ev(40, "collision", 0, true));
    events.push(ev(50, "lane_departure", 10));
    Json notes = Json::array();
    { Json n = Json::object(); n["t"] = 15.0; n["text"] = "hesitated"; notes.push(n); }
    Json deb = Json::array();
    { Json n = Json::object(); n["id"] = "n1"; n["t"] = 45.0; n["text"] = "talk through the collision"; n["by_name"] = "Sgt Okafor"; n["audio"] = "x.wav"; n["audio_s"] = 3.0; deb.push(n); }
    std::vector<ReplaySample> path;
    for (int i = 0; i <= 350; ++i) { ReplaySample s{}; s.t = i * 0.1f; s.x = i * 1.0f; s.y = 2.0f; path.push_back(s); }   // ends at 35 s
    Debrief d = buildDebrief(events, notes, deb, &path);
    CHECK(d.items.size() == 7, "all items (%zu)", d.items.size());
    bool sorted = true; for (std::size_t i = 1; i < d.items.size(); ++i) sorted = sorted && d.items[i - 1].t <= d.items[i].t;
    CHECK(sorted, "time order");
    CHECK(d.faultCount == 4 && d.criticalCount == 1 && d.noteCount == 2 && d.penaltyTotal == 25, "counts %d %d %d %.0f", d.faultCount, d.criticalCount, d.noteCount, d.penaltyTotal);
    CHECK(d.items[0].number == 1 && d.items[0].rule == "lane_departure", "first fault is number 1");
    CHECK(d.items[1].kind == DebriefItem::Kind::StationNote && d.items[1].number == 0, "live note unnumbered");
    CHECK(d.items[2].kind == DebriefItem::Kind::Advisory && d.items[2].number == 0, "advisory unnumbered");
    CHECK(d.items[3].number == 2 && d.items[4].number == 3 && d.items[4].kind == DebriefItem::Kind::Critical, "numbering skips notes");
    CHECK(d.items[5].kind == DebriefItem::Kind::DebriefNote && d.items[5].hasAudio && d.items[5].by == "Sgt Okafor", "debrief note");
    CHECK(d.items[0].havePos && std::fabs(d.items[0].x - 100) < 1.01f, "position from path (%.1f)", d.items[0].x);
    CHECK(d.items[3].havePos && !d.items[4].havePos, "items past the simulated end have no position yet");
    CHECK(d.faults.size() == 3 && d.faults[0].rule == "collision" && d.faults[1].rule == "lane_departure" && d.faults[1].count == 2 && d.faults[1].penalty == 20,
          "groups: critical first, then by points");
    CHECK(d.nextFault(10) == 3 && d.nextFault(-1) == 0 && d.nextFault(50) == -1, "next fault");
    CHECK(d.prevFault(30) == 0 && d.prevFault(10) == -1 && d.prevFault(100) == 6, "previous fault");
    CHECK(sampleNear(path, 12.34)->t <= 12.34f && sampleNear(path, -5) == &path.front() && sampleNear(path, 99) == &path.back(), "sampleNear");
}

static void testWavAndBase64() {
    std::string wav = encodeWav(tone(1.5), 16000);
    CHECK(looksLikeWav(wav) && wav.size() == 44 + 48000, "wav header and size %zu", wav.size());
    CHECK(std::fabs(wavSeconds(wav) - 1.5) < 1e-6, "wav duration %.3f", wavSeconds(wav));
    CHECK(wavSeconds("RIFF0000WAVEjunk") == 0 && !looksLikeWav("hello"), "garbage is not a wav");
    for (std::string s : {std::string(""), std::string("a"), std::string("ab"), std::string("abc"), std::string("abcd"), wav}) {
        std::string back;
        CHECK(base64Decode(base64Encode(s), &back) && back == s, "base64 round trip (%zu bytes)", s.size());
    }
    CHECK(base64Encode("Man") == "TWFu" && base64Encode("Ma") == "TWE=", "base64 known values");
    std::string junk;
    CHECK(!base64Decode("TW*u", &junk), "bad base64 refused");
}

// Drive a real lesson with the reference driver plus an instructor note, store it, replay it.
static SessionRecord driveAndStore(RecordsDb& db, Json* recording) {
    Session s;
    s.load(D + "/lessons/basic_moveoff_stop.json", D);
    s.command("trainee NA/55 Pte Musa Bello");
    auto legs = AutoDriverPlan::fromLessonJson(Json::loadFile(s.lessonPath)["autodriver"]);
    AutoDriver d; std::size_t leg = 0; d.setPlan(legs[0]);
    while (!s.finished()) {
        if (s.world.tickCount() == 400) { s.command("note late mirror check"); s.command("penalty 3 late mirror check"); }
        DriverInputs in = d.update(*s.world.vehicles[0], World::kControlDt);
        if (d.done() && leg + 1 < legs.size()) d.setPlan(legs[++leg]);
        s.tick(in);
    }
    Json rep = s.assessor.report(); rep["trainee_id"] = s.traineeId;
    SessionRecord r = SessionRecord::fromReport(rep, s.recording(), s.command("info"));
    r.remarks = "Good stop line control.";
    std::string err, id = db.addSession(r, s.recording(), &err);
    CHECK(!id.empty(), "stored %s", err.c_str());
    *recording = s.recording();
    return *db.findSession(id);
}

static void testLocalNotesAndPdf() {
    fs::path dir = freshDir("debrief");
    RecordsDb db; std::string err;
    CHECK(db.open(dir.string(), &err), "open %s", err.c_str());
    UserAccount adm; adm.username = "admin"; adm.role = "admin";
    db.addUser(adm, Credentials::derive("admin-pass", kIt), &err);
    UserAccount ins; ins.username = "okafor"; ins.rank = "Sgt"; ins.name = "Okafor"; ins.role = "instructor";
    UserAccount ins2; ins2.username = "eze"; ins2.rank = "Cpl"; ins2.name = "Eze"; ins2.role = "instructor";
    CHECK(db.login("admin", "admin-pass", &err) && db.addUser(ins, Credentials::derive("instructor1", kIt), &err) &&
          db.addUser(ins2, Credentials::derive("instructor2", kIt), &err), "accounts %s", err.c_str());
    CHECK(db.login("okafor", "instructor1", &err), "login %s", err.c_str());
    Trainee t; t.id = "NA/55"; t.rank = "Pte"; t.name = "Musa Bello"; db.saveTrainee(t, &err);
    Json rec;
    SessionRecord s = driveAndStore(db, &rec);

    std::string wav = encodeWav(tone(2.0), 16000);
    std::string n1 = db.addDebriefNote(s.id, 12.5, "Check mirrors before signalling", "", &err);
    CHECK(n1 == "n1", "text note added (%s) %s", n1.c_str(), err.c_str());
    std::string n2 = db.addDebriefNote(s.id, 20.0, "", wav, &err);
    CHECK(n2 == "n2", "voice note added %s", err.c_str());
    CHECK(db.addDebriefNote(s.id, 5, "", "", &err).empty(), "empty note refused");
    CHECK(db.addDebriefNote(s.id, 5, "x", "not a wav at all, definitely not", &err).empty(), "non-WAV audio refused");
    CHECK(db.addDebriefNote("no_such", 5, "x", "", &err).empty(), "unknown session refused");
    const SessionRecord* r = db.findSession(s.id);
    CHECK(r->debrief.size() == 2 && r->debrief[1].get("audio_s", 0.0) == 2.0 && r->debrief[0].get("by", "") == "okafor", "stored on the record");
    CHECK(db.loadDebriefAudio(s.id, "n2") == wav, "voice note reads back exactly");
    CHECK(db.loadDebriefAudio(s.id, "n1").empty() && db.loadDebriefAudio(s.id, "../n2").empty(), "no audio for text notes or odd ids");
    CHECK(fs::exists(dir / "debrief" / s.id / "n2.wav"), "voice file in the records folder");

    // an ordinary update (remarks) from a stale copy keeps the notes
    SessionRecord stale = s; stale.remarks = "Changed remarks";
    CHECK(db.updateSession(stale, &err) && db.findSession(s.id)->debrief.size() == 2, "update keeps debrief notes %s", err.c_str());
    // notes survive a reload from disk
    {
        RecordsDb again; again.open(dir.string(), &err);
        CHECK(again.findSession(s.id) && again.findSession(s.id)->debrief.size() == 2, "notes reload from disk");
    }
    // removal rules: another instructor may not remove my note; I may
    CHECK(db.login("eze", "instructor2", &err), "login eze");
    CHECK(!db.removeDebriefNote(s.id, "n1", &err), "other instructor cannot remove (%s)", err.c_str());
    std::string n3 = db.addDebriefNote(s.id, 30.0, "Eze's note", "", &err);
    CHECK(n3 == "n3", "second instructor adds a note %s", n3.c_str());
    CHECK(db.login("okafor", "instructor1", &err) && db.removeDebriefNote(s.id, "n2", &err), "author removes voice note %s", err.c_str());
    CHECK(!fs::exists(dir / "debrief" / s.id / "n2.wav") && db.findSession(s.id)->debrief.size() == 2, "voice file deleted with the note");
    CHECK(db.addDebriefNote(s.id, 21.0, "replacement", "", &err) == "n4", "ids are not reused while notes remain (%s)", err.c_str());

    // replay -> debrief with positions -> PDF
    ReplayPlayer p;
    CHECK(p.load(db.loadRecording(*db.findSession(s.id)), D, &err), "replay %s", err.c_str());
    while (p.step(2000)) {}
    CHECK(p.hashMatches(), "replay verifies");
    Debrief d = buildDebrief(*db.findSession(s.id), &p.samples());
    CHECK(d.faultCount >= 1 && d.noteCount == 4, "faults %d notes %d", d.faultCount, d.noteCount);   // live note + n1, n3, n4
    bool allPos = true; for (auto& it : d.items) allPos = allPos && it.havePos;
    CHECK(allPos, "every item placed on the map");
    fs::path pdf = dir / "debrief.pdf";
    CHECK(exportDebriefPdf(*db.findSession(s.id), d, p.samples(), db.findTrainee("NA/55"), pdf.string()), "pdf written");
    std::string b = slurp(pdf);
    CHECK(b.rfind("%PDF", 0) == 0 && b.size() > 3000, "pdf looks like a pdf (%zu bytes)", b.size());
    CHECK(b.find("Session debrief") != std::string::npos && b.find("Check mirrors before signalling") != std::string::npos, "pdf carries the notes");
    // a session without a replay still exports
    SessionRecord bare = *db.findSession(s.id);
    CHECK(exportDebriefPdf(bare, buildDebrief(bare, nullptr), {}, nullptr, (dir / "bare.pdf").string()), "pdf without replay");

    // sign-off does not block debrief notes
    db.logout();
    CHECK(db.login("admin", "admin-pass", &err) && db.signOffSession(s.id, true, "ok", &err), "signed off %s", err.c_str());
    CHECK(db.login("okafor", "instructor1", &err) && !db.addDebriefNote(s.id, 40, "after sign-off", "", &err).empty(), "note after sign-off %s", err.c_str());
    fs::remove_all(dir);
}

static void testServer() {
    fs::path dir = freshDir("debrief_server");
    std::string err;
    {
        RecordsDb db; db.open(dir.string(), &err);
        UserAccount adm; adm.username = "admin"; adm.role = "admin";
        db.addUser(adm, Credentials::derive("admin-pass", kIt), &err);
        db.login("admin", "admin-pass", &err);
        UserAccount ins; ins.username = "okafor"; ins.role = "instructor";
        db.addUser(ins, Credentials::derive("instructor1", kIt), &err);
    }
    RecordsServer server;
    int port = 0;
    for (int tries = 0; tries < 20 && !port; ++tries) {
        int pt = 20000 + static_cast<int>(std::random_device{}() % 20000);
        if (server.start(dir.string(), D, pt, &err, "127.0.0.1")) port = pt;
    }
    CHECK(port != 0, "server listening %s", err.c_str());
    std::atomic<bool> run{true};
    std::thread th([&] { while (run) server.poll(20); });
    std::string url = "ids://127.0.0.1:" + std::to_string(port);
    RecordsDb a, b;
    CHECK(a.open(url, &err) && b.open(url, &err), "clients %s", err.c_str());
    CHECK(a.login("okafor", "instructor1", &err) && b.login("okafor", "instructor1", &err), "login %s", err.c_str());
    SessionRecord s; s.traineeId = "NA/9"; s.lesson = "basic_moveoff_stop"; s.score = 80; s.passed = true; s.finished = true;
    s.events.push(ev(5, "stall", 5));
    std::string sid = a.addSession(s, Json(), &err);
    CHECK(!sid.empty(), "session %s", err.c_str());
    std::string wav = encodeWav(tone(1.0), 16000);
    std::string id = a.addDebriefNote(sid, 5.0, "over the network", wav, &err);
    CHECK(id == "n1" && a.findSession(sid)->debrief.size() == 1, "remote debrief note %s", err.c_str());
    CHECK(b.sync(&err) && b.findSession(sid)->debrief.size() == 1, "other station sees the note");
    CHECK(b.loadDebriefAudio(sid, "n1") == wav, "voice note downloaded from the server");
    CHECK(b.removeDebriefNote(sid, "n1", &err) && a.sync(&err) && a.findSession(sid)->debrief.size() == 0, "remote removal %s", err.c_str());
    run = false; th.join(); server.stop();
    CHECK(!fs::exists(dir / "debrief" / sid / "n1.wav"), "server removed the voice file");
    fs::remove_all(dir);
}

int main() {
    std::printf("debrief build\n"); testBuild();
    std::printf("wav and base64\n"); testWavAndBase64();
    std::printf("debrief notes, replay and PDF\n"); testLocalNotesAndPdf();
    std::printf("debrief notes through the records server\n"); testServer();
    std::printf("\n%d checks passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
