// IDS Engine - tests for instructor accounts, roles and sign-off, syllabus rules and the shared
// records server.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <random>
#include <string>
#include <thread>
#include "ids/crypto.h"
#include "ids/records.h"

using namespace ids;
namespace fs = std::filesystem;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, ...) do { if (cond) { ++g_pass; } else { ++g_fail; std::printf("  FAIL %s:%d: %s  ", __FILE__, __LINE__, #cond); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static const std::string D = IDS_DATA_DIR;
static const int kIt = 1000;   // fast key derivation for tests

static fs::path freshDir(const std::string& name) {
    fs::path p = fs::temp_directory_path() / ("ids_test_" + name + "_" + std::to_string(std::random_device{}()));
    fs::remove_all(p);
    return p;
}

static SessionRecord fakeSession(const std::string& trainee, const std::string& lesson, double score, bool passed, int critical = 0, const std::string& at = "") {
    SessionRecord s;
    s.traineeId = trainee; s.lesson = lesson; s.score = score; s.passMark = 70; s.passed = passed; s.finished = true;
    s.criticalErrors = critical; s.startedAt = at;
    return s;
}

static void testCrypto() {
    CHECK(toHex(sha256("abc")) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "sha256 abc");
    CHECK(toHex(sha256(std::string(1000, 'a'))) == "41edece42d63e8d9bf515a9ba6932e1c20cbc9f5a5d134645adb5db1b9737ea3", "sha256 multi-block");
    CHECK(toHex(hmacSha256("Jefe", "what do ya want for nothing?")) == "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843", "hmac rfc4231 #2");
    CHECK(toHex(pbkdf2Sha256("password", "salt", 1)) == "120fb6cffcf8b32c43e7225256c4f837a86548c92ccc35480805987cb70be17b", "pbkdf2 c=1");
    CHECK(toHex(pbkdf2Sha256("password", "salt", 4096)) == "c5e478d59288c841aa530db6845c4c8d962893a001ce4e11a4963873aa98134a", "pbkdf2 c=4096");
    CHECK(fromHex(toHex("\x01\xff\x10")) == "\x01\xff\x10" && fromHex("zz").empty(), "hex round trip");
    Credentials a = Credentials::derive("secret-pass", kIt), b = Credentials::derive("secret-pass", kIt);
    CHECK(a.valid() && a.salt != b.salt && a.key != b.key, "salted keys differ");
    CHECK(Credentials::derive("secret-pass", a.salt, kIt).key == a.key, "key re-derives from salt");
}

static void testAccountsLocal() {
    fs::path dir = freshDir("accounts");
    RecordsDb db; std::string err;
    CHECK(db.open(dir.string(), &err), "open %s", err.c_str());
    CHECK(db.needsSetup() && db.can(Perm::ManageUsers), "set-up mode allows everything");
    UserAccount ins; ins.username = "okafor"; ins.rank = "Sgt"; ins.name = "Okafor"; ins.role = "instructor";
    CHECK(!db.addUser(ins, Credentials::derive("instructor1", kIt), &err), "first account must be admin");
    UserAccount adm; adm.username = "Admin"; adm.name = "Records admin"; adm.role = "admin";
    CHECK(db.addUser(adm, Credentials::derive("admin-pass", kIt), &err), "bootstrap admin %s", err.c_str());
    CHECK(!db.needsSetup() && !db.can(Perm::RunSessions), "after set-up nothing is allowed without log-in");
    Trainee t; t.id = "NA/1"; t.name = "Bello";
    CHECK(!db.saveTrainee(t, &err) && err == "log in first", "save refused without log-in (%s)", err.c_str());
    CHECK(!db.login("admin", "wrong", &err), "wrong password refused");
    CHECK(db.login("ADMIN", "admin-pass", &err) && db.currentUser()->role == "admin", "admin login (case-insensitive) %s", err.c_str());
    CHECK(db.addUser(ins, Credentials::derive("instructor1", kIt), &err), "admin adds instructor %s", err.c_str());
    UserAccount chief; chief.username = "musa"; chief.rank = "WO1"; chief.name = "Musa"; chief.role = "chief_instructor";
    CHECK(db.addUser(chief, Credentials::derive("chief-pass", kIt), &err), "admin adds chief");
    CHECK(!db.addUser(chief, Credentials::derive("chief-pass", kIt), &err), "duplicate user refused");
    UserAccount bad = ins; bad.username = "x";
    CHECK(!db.addUser(bad, Credentials::derive("whatever1", kIt), &err), "short user name refused");
    UserAccount a2 = *db.findUser("admin"); a2.active = false;
    CHECK(!db.updateUser(a2, &err), "last admin cannot be disabled (%s)", err.c_str());
    a2.active = true; a2.role = "instructor";
    CHECK(!db.updateUser(a2, &err), "last admin cannot be demoted");

    // instructor: runs sessions, may not sign off or manage users
    db.logout();
    CHECK(db.login("okafor", "instructor1", &err), "instructor login");
    CHECK(db.saveTrainee(t, &err), "instructor adds trainee %s", err.c_str());
    Trainee t2 = t; t2.id = "NA/2"; t2.level = "intermediate";
    CHECK(!db.saveTrainee(t2, &err), "instructor may not enrol above the first level");
    Trainee tl = *db.findTrainee("NA/1"); tl.level = "intermediate";
    CHECK(!db.saveTrainee(tl, &err), "instructor may not change a level");
    std::string sid = db.addSession(fakeSession("NA/1", "basic_moveoff_stop", 88, true), Json(), &err);
    CHECK(!sid.empty() && db.findSession(sid)->instructorId == "okafor" && db.findSession(sid)->instructor == "Sgt Okafor", "session stamped with instructor");
    CHECK(!db.signOffSession(sid, true, "", &err), "instructor cannot sign off");
    CHECK(!db.addUser(chief, Credentials::derive("x-pass-123", kIt), &err), "instructor cannot add users");
    CHECK(!db.can(Perm::ViewAudit), "instructor cannot read the audit log");
    SessionRecord u = *db.findSession(sid); u.remarks = "Good";
    CHECK(db.updateSession(u, &err), "own remarks editable %s", err.c_str());
    CHECK(!db.setPassword("okafor", Credentials::derive("newpass12", kIt), "wrong", &err), "own password change needs current");
    CHECK(db.setPassword("okafor", Credentials::derive("newpass12", kIt), "instructor1", &err), "own password change %s", err.c_str());
    CHECK(!db.setPassword("musa", Credentials::derive("newpass12", kIt), "", &err), "instructor cannot reset others");

    // chief: signs off, never own sessions, sign-off is final
    db.logout();
    CHECK(db.login("musa", "chief-pass", &err), "chief login");
    CHECK(!db.signOffSession(sid, false, "", &err), "rejection needs a reason");
    CHECK(db.signOffSession(sid, true, "seen replay", &err), "chief approves %s", err.c_str());
    CHECK(db.findSession(sid)->signoff == "approved" && db.findSession(sid)->signoffName == "WO1 Musa", "sign-off stored");
    CHECK(!db.signOffSession(sid, false, "changed my mind", &err), "sign-off is final");
    u = *db.findSession(sid); u.remarks = "edited later";
    CHECK(!db.updateSession(u, &err), "signed-off session locked (%s)", err.c_str());
    u = *db.findSession(sid); u.verified = 1;
    CHECK(db.updateSession(u, &err) && db.findSession(sid)->verified == 1, "replay check still recorded after sign-off");
    std::string own = db.addSession(fakeSession("NA/1", "basic_moveoff_stop", 90, true), Json(), &err);
    CHECK(!db.signOffSession(own, true, "", &err), "chief cannot approve own session (%s)", err.c_str());
    CHECK(db.auditLog(100, &err).size() >= 8, "audit log readable by chief");

    // lockout after 5 wrong passwords; persisted across reopen
    db.logout();
    for (int i = 0; i < 5; ++i) db.login("okafor", "nope", &err);
    CHECK(!db.login("okafor", "newpass12", &err) && err.find("locked") != std::string::npos, "account locked (%s)", err.c_str());
    RecordsDb db2;
    CHECK(db2.open(dir.string(), &err) && db2.users().size() == 3 && db2.findUser("okafor")->lockedUntil > 0, "accounts persist with lock");
    CHECK(db2.findSession(sid)->signoff == "approved", "sign-off persists");
    CHECK(db2.login("admin", "admin-pass", &err) && db2.setPassword("okafor", Credentials::derive("reset-pass", kIt), "", &err), "admin resets password");
    db2.logout();
    CHECK(db2.login("okafor", "reset-pass", &err), "reset clears the lock %s", err.c_str());
    fs::remove_all(dir);
}

static Syllabus testSyllabus() {
    return Syllabus::fromJson(Json::parse(R"({
      "id": "t", "title": "Test",
      "levels": [
        {"id": "basic", "title": "Basic", "pass_criteria": {"passes_required": 2, "consecutive": true},
         "lessons": [ {"lesson": "a"}, {"lesson": "b", "requires": ["a"]}, {"lesson": "opt", "optional": true} ]},
        {"id": "intermediate", "title": "Intermediate", "pass_criteria": {"min_score": 80, "max_critical_errors": 0},
         "lessons": [ {"lesson": "c"} ]}
      ]})"));
}

static void testSyllabusRules() {
    // the shipped syllabus loads and only names lessons that exist
    std::vector<std::string> problems;
    auto all = Syllabus::loadFolder(D + "/syllabus", &problems);
    CHECK(problems.empty() && !all.empty() && all[0].isDefault, "shipped syllabus loads (%zu problems)", problems.size());
    for (auto& s : all) for (auto& L : s.levels) for (auto& l : L.lessons)
        CHECK(fs::exists(D + "/lessons/" + l.lesson + ".json"), "syllabus lesson %s exists", l.lesson.c_str());
    bool threw = false;
    try { Syllabus::fromJson(Json::parse(R"({"id":"x","levels":[{"id":"l","lessons":[{"lesson":"a","requires":["zz"]}]}]})")); } catch (const std::exception&) { threw = true; }
    CHECK(threw, "unknown prerequisite rejected");

    Syllabus syl = testSyllabus();
    Trainee t; t.id = "T1"; t.level = "basic";
    std::vector<SessionRecord> ss;
    auto eval = [&] { std::vector<const SessionRecord*> p; for (auto& s : ss) p.push_back(&s); return evaluateSyllabus(syl, t, p); };
    auto P = eval();
    CHECK(P.find("a")->state == LessonState::Available && P.find("b")->state == LessonState::Locked && P.find("c")->state == LessonState::Locked, "initial locks");
    std::string why;
    CHECK(!P.mayLoad("b", &why) && why.find("complete first") != std::string::npos, "b locked: %s", why.c_str());
    CHECK(P.mayLoad("free_practice", &why), "lesson outside syllabus is free practice");
    ss.push_back(fakeSession("T1", "a", 85, true, 0, "2026-12-01 09:00"));
    ss.push_back(fakeSession("T1", "a", 50, false, 0, "2026-12-01 10:00"));
    ss.push_back(fakeSession("T1", "a", 90, true, 0, "2026-12-01 11:00"));
    P = eval();
    CHECK(P.find("a")->state == LessonState::InProgress && P.find("a")->qualifying == 1, "consecutive: fail resets the run (%d)", P.find("a")->qualifying);
    ss.push_back(fakeSession("T1", "a", 92, true, 0, "2026-12-01 12:00"));
    P = eval();
    CHECK(P.find("a")->state == LessonState::AwaitingSignoff, "two in a row awaiting sign-off");
    ss[2].signoff = "approved"; ss[3].signoff = "approved";
    P = eval();
    CHECK(P.find("a")->state == LessonState::Complete && P.find("b")->state == LessonState::Available, "approved -> complete, b unlocked");
    ss[3].signoff = "rejected"; P = eval();
    CHECK(P.find("a")->state == LessonState::InProgress, "rejected pass does not count");
    ss[3].signoff = "approved";
    for (int i = 0; i < 2; ++i) { ss.push_back(fakeSession("T1", "b", 80, true, 0, "2026-12-02 0" + std::to_string(i))); ss.back().signoff = "approved"; }
    P = eval();
    CHECK(P.levels[0].lessonsComplete && !P.levels[0].signedOff && P.readyForLevelSignoff(0), "level ready (optional lesson not needed)");
    CHECK(P.find("c")->state == LessonState::Locked, "next level waits for level sign-off");
    Json so = Json::object(); so["level"] = "basic"; so["by"] = "musa"; t.levelSignoffs.push(so);
    P = eval();
    CHECK(P.levels[0].complete() && P.find("c")->state == LessonState::Available && P.currentLevel == 1, "level signed off unlocks next");
    ss.push_back(fakeSession("T1", "c", 78, true, 0, "2026-12-03")); ss.back().signoff = "approved";
    ss.push_back(fakeSession("T1", "c", 95, true, 1, "2026-12-03 01")); ss.back().signoff = "approved";
    P = eval();
    CHECK(P.find("c")->qualifying == 0, "min score and critical errors enforced");

    // entry level credits lower levels; overrides unlock single lessons
    Trainee t3; t3.id = "T3"; t3.level = "intermediate";
    std::vector<const SessionRecord*> none;
    auto P3 = evaluateSyllabus(syl, t3, none);
    CHECK(P3.levels[0].credited && P3.find("c")->state == LessonState::Available, "entry level credited");
    Trainee t4; t4.id = "T4"; Json ov = Json::object(); ov["lesson"] = "b"; t4.overrides.push(ov);
    auto P4 = evaluateSyllabus(syl, t4, none);
    CHECK(P4.find("b")->state == LessonState::Available && P4.find("b")->overridden, "override unlocks");
}

static void testSignoffLevelDb() {
    fs::path dir = freshDir("levels");
    RecordsDb db; std::string err;
    db.open(dir.string(), &err);
    db.setSyllabi({testSyllabus()});
    UserAccount adm; adm.username = "admin"; adm.role = "admin";
    db.addUser(adm, Credentials::derive("admin-pass", kIt), &err);
    db.login("admin", "admin-pass", &err);
    UserAccount ins; ins.username = "ins"; ins.role = "instructor"; db.addUser(ins, Credentials::derive("ins-pass1", kIt), &err);
    UserAccount ch; ch.username = "chief"; ch.role = "chief_instructor"; db.addUser(ch, Credentials::derive("chief-pass", kIt), &err);
    db.logout(); db.login("ins", "ins-pass1", &err);
    Trainee t; t.id = "NA/9"; t.level = "basic"; db.saveTrainee(t, &err);
    CHECK(!db.overrideLesson("NA/9", "b", "experienced", &err), "instructor cannot override");
    std::vector<std::string> ids;
    for (auto l : {"a", "a", "b", "b"}) ids.push_back(db.addSession(fakeSession("NA/9", l, 90, true), Json(), &err));
    db.logout(); db.login("chief", "chief-pass", &err);
    CHECK(!db.signOffLevel("NA/9", "basic", "", &err), "level not ready before session sign-off (%s)", err.c_str());
    for (auto& id : ids) db.signOffSession(id, true, "", &err);
    CHECK(db.awaitingSignoff().empty(), "queue empty after sign-off");
    CHECK(db.signOffLevel("NA/9", "basic", "ready for intermediate", &err), "level sign-off %s", err.c_str());
    CHECK(db.findTrainee("NA/9")->level == "intermediate" && db.findTrainee("NA/9")->levelSignoffs.size() == 1, "trainee promoted");
    CHECK(!db.signOffLevel("NA/9", "basic", "", &err), "level sign-off only once");
    CHECK(db.overrideLesson("NA/9", "c", "", &err) == false && db.overrideLesson("NA/9", "c", "remedial", &err), "override needs a reason");
    // an instructor's profile edit cannot remove sign-offs or overrides
    db.logout(); db.login("ins", "ins-pass1", &err);
    Trainee e = *db.findTrainee("NA/9"); e.levelSignoffs = Json::array(); e.overrides = Json::array(); e.unit = "X";
    CHECK(db.saveTrainee(e, &err) && db.findTrainee("NA/9")->levelSignoffs.size() == 1 && db.findTrainee("NA/9")->overrides.size() == 1, "sign-offs survive profile edit");
    std::string pdf = (dir / "r.pdf").string(), htm = (dir / "r.html").string();
    CHECK(db.exportPdf("NA/9", pdf) && db.exportHtml("NA/9", htm), "exports with syllabus");
    fs::remove_all(dir);
}

static void testServer() {
    fs::path dir = freshDir("server");
    {   // set up accounts on the server PC (as ids_records add-user does)
        RecordsDb db; std::string err;
        db.open(dir.string(), &err);
        UserAccount adm; adm.username = "admin"; adm.role = "admin";
        db.addUser(adm, Credentials::derive("admin-pass", kIt), &err);
        db.login("admin", "admin-pass", &err);
        UserAccount ins; ins.username = "okafor"; ins.rank = "Sgt"; ins.name = "Okafor"; ins.role = "instructor";
        db.addUser(ins, Credentials::derive("instructor1", kIt), &err);
        UserAccount ch; ch.username = "musa"; ch.rank = "WO1"; ch.name = "Musa"; ch.role = "chief_instructor";
        db.addUser(ch, Credentials::derive("chief-pass", kIt), &err);
    }
    RecordsServer server;
    std::string err;
    int port = 0;
    for (int tries = 0; tries < 20 && !port; ++tries) {
        int p = 20000 + static_cast<int>(std::random_device{}() % 20000);
        if (server.start(dir.string(), D, p, &err, "127.0.0.1")) port = p;
    }
    CHECK(port != 0, "server listening %s", err.c_str());
    std::atomic<bool> run{true};
    std::thread th([&] { while (run) server.poll(20); });
    std::string url = "ids://127.0.0.1:" + std::to_string(port);

    RecordsDb a, b;
    CHECK(a.open(url, &err) && a.isRemote(), "client A connects %s", err.c_str());
    CHECK(b.open(url, &err), "client B connects %s", err.c_str());
    CHECK(a.users().size() == 3 && a.trainees().empty(), "before log-in only the account list is shared");
    Trainee t; t.id = "NA/77"; t.name = "Bello";
    CHECK(!a.saveTrainee(t, &err) && err == "log in first", "server refuses before log-in (%s)", err.c_str());
    CHECK(!a.login("okafor", "wrong", &err), "wrong password refused by server");
    CHECK(!a.login("ghost", "whatever", &err), "unknown user refused");
    CHECK(a.login("okafor", "instructor1", &err) && a.currentUser() && a.currentUser()->username == "okafor", "remote login %s", err.c_str());
    CHECK(b.login("musa", "chief-pass", &err), "remote login chief %s", err.c_str());
    CHECK(a.saveTrainee(t, &err) && a.findTrainee("NA/77"), "remote save trainee %s", err.c_str());
    CHECK(b.sync(&err) && b.findTrainee("NA/77"), "other station sees the trainee after sync");
    Json rec = Json::object(); rec["final_state_hash"] = "abc123"; rec["lesson"] = "basic_moveoff_stop"; rec["inputs"] = Json::array();
    std::string sid = a.addSession(fakeSession("NA/77", "basic_moveoff_stop", 91, true), rec, &err);
    CHECK(!sid.empty() && a.findSession(sid) && a.findSession(sid)->instructorId == "okafor", "remote add session %s", err.c_str());
    CHECK(!a.signOffSession(sid, true, "", &err), "server enforces role on sign-off");
    UserAccount nu; nu.username = "hacker"; nu.role = "admin";
    CHECK(!a.addUser(nu, Credentials::derive("pass-1234", kIt), &err), "server enforces role on accounts");
    b.sync(&err);
    CHECK(b.awaitingSignoff().size() == 1, "chief sees the sign-off queue");
    CHECK(b.signOffSession(sid, true, "ok", &err), "remote sign-off %s", err.c_str());
    a.sync(&err);
    CHECK(a.findSession(sid)->signoff == "approved" && a.findSession(sid)->signoffBy == "musa", "sign-off reaches the other station");
    Json got = b.loadRecording(*b.findSession(sid));
    CHECK(got.get("final_state_hash", "") == "abc123", "recording downloaded from server");
    CHECK(a.setPassword("okafor", Credentials::derive("changed-1", kIt), "instructor1", &err), "remote password change %s", err.c_str());
    CHECK(!b.setPassword("okafor", Credentials::derive("changed-2", kIt), "", &err), "chief cannot reset others' passwords");
    CHECK(b.auditLog(50, &err).size() >= 5, "remote audit log %s", err.c_str());
    CHECK(server.clientCount() == 2, "two clients connected");

    // records written by the server are the normal folder format
    run = false; th.join(); server.stop();
    RecordsDb local; local.open(dir.string(), &err);
    CHECK(local.findSession(sid) && local.findSession(sid)->signoff == "approved" && fs::exists(dir / "replays" / (sid + ".json")), "server wrote the records folder");
    CHECK(local.login("okafor", "changed-1", &err), "new password works locally");
    fs::remove_all(dir);
}

int main() {
    std::printf("crypto\n"); testCrypto();
    std::printf("accounts and roles\n"); testAccountsLocal();
    std::printf("syllabus rules\n"); testSyllabusRules();
    std::printf("level sign-off\n"); testSignoffLevelDb();
    std::printf("records server\n"); testServer();
    std::printf("\n%d checks passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
