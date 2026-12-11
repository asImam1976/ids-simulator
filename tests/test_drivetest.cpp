// IDS Engine - tests for the driving test mode: definitions, fault classes, automatic grading,
// eligibility, the records flow (start, parts, pass/fail, abandon), level sign-off gating and exports.
#include <atomic>
#include <cmath>
#include <thread>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include "ids/analytics.h"
#include "ids/drivetest.h"
#include "ids/records.h"

using namespace ids;
namespace fs = std::filesystem;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, ...) do { if (cond) { ++g_pass; } else { ++g_fail; std::printf("  FAIL %s:%d: %s  ", __FILE__, __LINE__, #cond); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static const std::string D = IDS_DATA_DIR;
static const int kIt = 1000;

static fs::path freshDir(const std::string& name) {
    fs::path p = fs::temp_directory_path() / ("ids_test_" + name + "_" + std::to_string(std::random_device{}()));
    fs::remove_all(p);
    return p;
}

static Json ev(double pen, bool crit = false, const char* rule = "rule") {
    Json e = Json::object(); e["t"] = 1.0; e["rule"] = rule; e["message"] = "m"; e["penalty"] = pen; e["critical"] = crit; return e;
}

static SessionRecord sess(const std::string& id, const std::string& lesson, double score, std::vector<Json> events = {}, bool finished = true) {
    SessionRecord s;
    s.id = id; s.traineeId = "NA/1"; s.lesson = lesson; s.score = score; s.passMark = 70; s.finished = finished; s.passed = finished && score >= 70;
    s.events = Json::array();
    for (auto& e : events) { s.events.push(e); if (e.getBool("critical", false)) ++s.criticalErrors; }
    return s;
}

static TestDefinition threePartTest() {
    Json j = Json::parse(R"({"format":"ids-test-1","id":"t1","title":"T1","parts":["a","b",{"lesson":"c","min_score":80}],
        "criteria":{"max_serious_faults":1,"max_minor_faults":3,"serious_penalty":10,"stop_on_fail":true,"retest_wait_days":7}})");
    return TestDefinition::fromJson(j);
}

static void testDefinitions() {
    std::vector<std::string> problems;
    auto tests = TestDefinition::loadFolder(D + "/tests", &problems);
    CHECK(problems.empty(), "shipped tests load (%s)", problems.empty() ? "" : problems.front().c_str());
    CHECK(tests.size() >= 2, "two shipped tests");
    for (auto& t : tests) {
        CHECK(t.placeholder() && !t.criteriaSource.empty(), "%s criteria cite a source and are flagged as not confirmed", t.id.c_str());
        CHECK(t.criteria.maxMinor == 15 && t.criteria.maxSerious == 0 && t.criteria.maxCritical == 0 && !t.criteria.stopOnFail, "%s follows DVSA marking", t.id.c_str());
        CHECK(t.requiredForSignoff && t.criteria.independentExaminer, "%s gates level sign-off and needs an independent examiner", t.id.c_str());
        for (auto& p : t.parts) CHECK(fs::exists(D + "/lessons/" + p.lesson + ".json"), "%s: lesson %s exists", t.id.c_str(), p.lesson.c_str());
    }
    // every shipped test level exists in its syllabus
    auto syl = Syllabus::loadFolder(D + "/syllabus");
    for (auto& t : tests) {
        bool found = t.level.empty();
        for (auto& s : syl) if (s.id == t.syllabus && s.levelIndex(t.level) >= 0) found = true;
        CHECK(found, "%s: level %s is in syllabus %s", t.id.c_str(), t.level.c_str(), t.syllabus.c_str());
    }
    TestDefinition d = threePartTest();
    CHECK(d.parts.size() == 3 && d.parts[2].minScore == 80 && d.criteria.maxMinor == 3 && d.criteria.seriousPenalty == 10, "fields parsed");
    CHECK(d.criteria.maxCritical == 0, "critical errors default to none allowed");
    bool threw = false;
    try { TestDefinition::fromJson(Json::parse(R"({"id":"x","parts":[]})")); } catch (const std::exception&) { threw = true; }
    CHECK(threw, "a test without parts is refused");
    threw = false;
    try { TestDefinition::fromJson(Json::parse(R"({"id":"../x","parts":["a"]})")); } catch (const std::exception&) { threw = true; }
    CHECK(threw, "a test id with a path is refused");
    threw = false;
    try { TestDefinition::fromJson(Json::parse(R"({"id":"x","parts":["a"],"required_for_signoff":true})")); } catch (const std::exception&) { threw = true; }
    CHECK(threw, "required_for_signoff without a level is refused");
}

static void testClassify() {
    TestCriteria c; c.seriousPenalty = 10;
    SessionRecord s = sess("s", "a", 80, {ev(2), ev(5), ev(9.9), ev(10), ev(30), ev(0), ev(0, true)});
    int cr = -1, se = -1, mi = -1;
    classifyFaults(s, c, &cr, &se, &mi);
    CHECK(cr == 1 && se == 2 && mi == 3, "critical %d serious %d minor %d", cr, se, mi);
}

static TestResult grade(const TestDefinition& d, const std::vector<SessionRecord>& v) {
    std::vector<std::string> ids; std::vector<const SessionRecord*> p;
    for (auto& s : v) { ids.push_back(s.id); p.push_back(&s); }
    return gradeTest(d, ids, p);
}

static void testGrading() {
    TestDefinition d = threePartTest();
    TestResult r = grade(d, {});
    CHECK(!r.decided && r.nextPart == 0 && r.parts.size() == 3, "nothing driven: in progress at part 1");

    std::vector<SessionRecord> v = {sess("1", "a", 90, {ev(3)}), sess("2", "b", 85, {ev(12)})};
    r = grade(d, v);
    CHECK(!r.decided && r.nextPart == 2 && r.minor == 1 && r.serious == 1, "two parts driven, still passable: %s", r.summary().c_str());
    v.push_back(sess("3", "c", 82, {ev(2)}));
    r = grade(d, v);
    CHECK(r.decided && r.passed && r.reasons.empty() && r.summary() == "PASS", "all parts within limits: PASS (%s)", r.summary().c_str());
    CHECK(std::fabs(r.averageScore - (90 + 85 + 82) / 3.0) < 1e-9, "average score");

    // part minimum above the lesson pass mark
    v[2] = sess("3", "c", 78);
    r = grade(d, v);
    CHECK(r.decided && !r.passed && r.parts[2].reasons.size() == 1, "part 3 needs 80: FAIL (%s)", r.summary().c_str());

    // critical error fails at once and stops the test (stop_on_fail)
    r = grade(d, {sess("1", "a", 90, {ev(0, true)})});
    CHECK(r.decided && !r.passed && r.nextPart == 1, "critical error in part 1 ends the test: %s", r.summary().c_str());

    // too many serious faults over the whole test, even though each part passed its lesson
    r = grade(d, {sess("1", "a", 88, {ev(10)}), sess("2", "b", 88, {ev(10)})});
    CHECK(r.decided && !r.passed && r.serious == 2, "2 serious > max 1: FAIL before part 3 (%s)", r.summary().c_str());

    // too many minor faults
    r = grade(d, {sess("1", "a", 92, {ev(2), ev(2)}), sess("2", "b", 92, {ev(2), ev(2)})});
    CHECK(r.decided && !r.passed && r.minor == 4, "4 minor > max 3 (%s)", r.summary().c_str());

    // lesson not completed (time limit, e-stop)
    r = grade(d, {sess("1", "a", 95, {}, false)});
    CHECK(r.decided && !r.passed, "an unfinished part fails");

    // wrong lesson in a part
    r = grade(d, {sess("1", "b", 95)});
    CHECK(r.decided && !r.passed, "wrong lesson fails the part");

    // without stop_on_fail the test runs to the end and is only then decided
    TestDefinition d2 = d; d2.criteria.stopOnFail = false;
    r = grade(d2, {sess("1", "a", 50)});
    CHECK(!r.decided && !r.reasons.empty() && r.nextPart == 1, "no stop_on_fail: undecided but failing (%s)", r.summary().c_str());

    // average score requirement
    TestDefinition d3 = d; d3.criteria.minAverageScore = 90;
    r = grade(d3, {sess("1", "a", 90), sess("2", "b", 85), sess("3", "c", 85)});
    CHECK(r.decided && !r.passed, "average below 90 fails (%s)", r.summary().c_str());

    // grading is a pure function of the saved records
    TestResult again = grade(d, {sess("1", "a", 90, {ev(3)}), sess("2", "b", 85, {ev(12)}), sess("3", "c", 82, {ev(2)})});
    CHECK(again.toJson().dump() == grade(d, {sess("1", "a", 90, {ev(3)}), sess("2", "b", 85, {ev(12)}), sess("3", "c", 82, {ev(2)})}).toJson().dump(), "re-grade identical");
}

static void testEligibility() {
    TestDefinition d = TestDefinition::fromJson(Json::parse(R"({"id":"bt","syllabus":"syl","level":"basic","parts":["a"],"criteria":{"retest_wait_days":7,"max_attempts":2}})"));
    Trainee t; t.id = "NA/1";
    TraineeProgress p; p.syllabus = "syl";
    LevelStatus L; L.id = "basic"; L.title = "Basic"; L.unlocked = true;
    LessonStatus ls; ls.lesson = "a"; ls.title = "A"; ls.state = LessonState::Available;
    L.lessons.push_back(ls);
    p.levels.push_back(L);
    std::string why;
    CHECK(!testEligible(d, t, p, {}, "2026-12-11", &why) && why.find("lessons first") != std::string::npos, "lessons not complete (%s)", why.c_str());
    p.levels[0].lessons[0].state = LessonState::Complete; p.levels[0].lessonsComplete = true;
    CHECK(testEligible(d, t, p, {}, "2026-12-11", &why), "lessons complete: eligible (%s)", why.c_str());
    TestAttempt open; open.testId = "bt"; open.traineeId = "NA/1"; open.id = "a1";
    CHECK(!testEligible(d, t, p, {&open}, "2026-12-11", &why), "one attempt at a time");
    TestAttempt f1 = open; f1.status = "failed"; f1.finishedAt = "2026-12-08 10:00:00";
    CHECK(!testEligible(d, t, p, {&f1}, "2026-12-11", &why) && why.find("4 days to go") != std::string::npos, "retest wait (%s)", why.c_str());
    CHECK(testEligible(d, t, p, {&f1}, "2026-12-15", &why), "wait over (%s)", why.c_str());
    TestAttempt f2 = f1; f2.finishedAt = "2026-11-01 10:00:00";
    CHECK(!testEligible(d, t, p, {&f1, &f2}, "2026-12-30", &why) && why.find("attempts used") != std::string::npos, "max attempts (%s)", why.c_str());
    TestAttempt ab = open; ab.status = "abandoned";
    CHECK(testEligible(d, t, p, {&ab}, "2026-12-11", &why), "an abandoned attempt does not count");
    TestAttempt ps = open; ps.status = "passed"; ps.finishedAt = "2026-12-01 09:00:00";
    CHECK(!testEligible(d, t, p, {&ps}, "2026-12-11", &why), "already passed");
    p.syllabus = "other";
    CHECK(!testEligible(d, t, p, {}, "2026-12-11", &why), "other syllabus");
    CHECK(daysBetween("2026-12-31", "2027-01-02") == 2 && daysBetween("2028-02-28", "2028-03-01") == 2 && daysBetween("x", "2026-01-01") == 0, "day counts");
}

static void testRecordsFlow() {
    fs::path dir = freshDir("drivetest");
    RecordsDb db; std::string err;
    CHECK(db.open(dir.string(), &err), "open %s", err.c_str());
    UserAccount adm; adm.username = "admin"; adm.name = "Admin"; adm.role = "admin";
    CHECK(db.addUser(adm, Credentials::derive("admin-pass", kIt), &err), "admin %s", err.c_str());
    CHECK(db.login("admin", "admin-pass", &err), "login %s", err.c_str());
    UserAccount ex; ex.username = "examiner"; ex.rank = "WO1"; ex.name = "Musa"; ex.role = "instructor";
    CHECK(db.addUser(ex, Credentials::derive("examiner1", kIt), &err), "examiner %s", err.c_str());
    Trainee t; t.id = "NA/1"; t.rank = "Pte"; t.name = "Bello"; t.course = "DRV 1/26";
    CHECK(db.saveTrainee(t, &err), "trainee %s", err.c_str());
    db.logout();
    CHECK(db.login("examiner", "examiner1", &err), "examiner login %s", err.c_str());

    db.setTests({threePartTest()});
    CHECK(db.startTest("NA/1", "nope", "S1", &err).empty(), "unknown test refused");
    std::string id = db.startTest("NA/1", "t1", "Station 1", &err);
    CHECK(!id.empty(), "test started (%s)", err.c_str());
    CHECK(db.openTestAttempt("NA/1") && db.openTestAttempt("NA/1")->id == id, "open attempt found");
    CHECK(db.startTest("NA/1", "t1", "Station 1", &err).empty(), "second attempt refused while one is open (%s)", err.c_str());

    auto add = [&](SessionRecord s) { s.id.clear(); s.startedAt = RecordsDb::nowLocal(); return db.addSession(s, Json(), &err); };
    std::string s1 = add(sess("", "a", 90, {ev(3)}));
    std::string wrong = add(sess("", "c", 90));
    CHECK(!db.recordTestPart(id, wrong, &err), "wrong lesson for part 1 refused (%s)", err.c_str());
    CHECK(db.recordTestPart(id, s1, &err), "part 1 recorded (%s)", err.c_str());
    CHECK(!db.recordTestPart(id, s1, &err), "same session twice refused");
    CHECK(db.findSession(s1)->testAttempt == id, "session marked as a test part");
    CHECK(db.awaitingSignoff().empty() || db.awaitingSignoff().front()->id != s1, "test parts are not queued for lesson sign-off");
    std::string s2 = add(sess("", "b", 85));
    std::string s3 = add(sess("", "c", 84, {ev(2)}));
    CHECK(db.recordTestPart(id, s2, &err) && db.recordTestPart(id, s3, &err), "parts 2 and 3 (%s)", err.c_str());
    const TestAttempt* a = db.findTestAttempt(id);
    CHECK(a && a->status == "passed" && !a->finishedAt.empty() && a->result.getBool("passed", false), "automatic PASS");
    CHECK(db.testPassed("NA/1", "t1"), "testPassed");
    CHECK(!db.abandonTest(id, "x", &err), "a decided test cannot be abandoned");
    CHECK(!db.testEligible("NA/1", "t1", &err), "no retest after a pass");

    // an examiner cannot change a test part's session into a non-test session
    SessionRecord changed = *db.findSession(s2); changed.testAttempt.clear(); changed.remarks = "debrief";
    CHECK(db.updateSession(changed, &err) && db.findSession(s2)->testAttempt == id, "test link survives an update (%s)", err.c_str());

    // exports
    fs::path pdf = dir / "result.pdf", csv = dir / "tests.csv";
    CHECK(db.exportTestPdf(id, pdf.string()) && fs::file_size(pdf) > 1000, "result sheet PDF");
    CHECK(db.exportTestsCsv(csv.string()) && fs::file_size(csv) > 100, "tests CSV");
    {
        std::ifstream in(csv); std::string head, row; std::getline(in, head); std::getline(in, row);
        CHECK(row.find("PASS") != std::string::npos && row.find("DRV 1/26") != std::string::npos, "CSV row: %s", row.c_str());
    }

    // a failing attempt and the abandon rule, on a second trainee
    db.logout(); db.login("admin", "admin-pass", &err);
    Trainee t2; t2.id = "NA/2"; t2.name = "Okon";
    db.saveTrainee(t2, &err);
    db.logout(); db.login("examiner", "examiner1", &err);
    std::string id2 = db.startTest("NA/2", "t1", "Station 2", &err);
    CHECK(!id2.empty(), "second trainee test (%s)", err.c_str());
    CHECK(!db.abandonTest(id2, "", &err), "abandon needs a reason");
    CHECK(db.abandonTest(id2, "station power failure", &err), "abandon (%s)", err.c_str());
    CHECK(db.findTestAttempt(id2)->status == "abandoned", "abandoned");
    std::string id3 = db.startTest("NA/2", "t1", "Station 2", &err);
    CHECK(!id3.empty(), "an abandoned attempt allows a new one at once (%s)", err.c_str());
    SessionRecord bad = sess("", "a", 90, {ev(0, true, "collision")}); bad.traineeId = "NA/2"; bad.passed = false;
    bad.startedAt = RecordsDb::nowLocal();
    std::string sb = db.addSession(bad, Json(), &err);
    CHECK(db.recordTestPart(id3, sb, &err), "failing part (%s)", err.c_str());
    CHECK(db.findTestAttempt(id3)->status == "failed", "automatic FAIL after a critical error (stop on fail)");
    CHECK(!db.testEligible("NA/2", "t1", &err) && err.find("days to go") != std::string::npos, "retest wait after FAIL (%s)", err.c_str());
    // a session of trainee 1 cannot be used for trainee 2
    std::string other = db.addSession([&] { SessionRecord x = sess("", "a", 95); x.startedAt = RecordsDb::nowLocal(); return x; }(), Json(), &err);
    db.login("admin", "admin-pass", &err);
    Trainee t3; t3.id = "NA/3"; t3.name = "Eze"; db.saveTrainee(t3, &err);
    std::string id5 = db.startTest("NA/3", "t1", "Station 3", &err);
    CHECK(!id5.empty() && !db.recordTestPart(id5, other, &err) && err.find("another trainee") != std::string::npos, "other trainee's session refused (%s)", err.c_str());
    CHECK(db.abandonTest(id5, "cleanup", &err), "abandon %s", err.c_str());

    // reports: dashboards list the attempts, the course report counts them per test
    TraineeDashboard d1 = buildTraineeDashboard(db, "NA/1"), d2 = buildTraineeDashboard(db, "NA/2");
    CHECK(d1.tests.size() == 1 && d1.tests[0].status == "passed", "dashboard lists the pass");
    CHECK(d2.tests.size() == 2 && d2.tests[0].status == "failed" && d2.tests[1].status == "abandoned", "dashboard lists fail and abandon, newest first");
    bool flagged = false; for (auto& f : d2.flags) flagged |= f.find("failed the T1") != std::string::npos;
    CHECK(flagged, "a failed test is flagged for attention");
    CourseReport cr = buildCourseReport(db, ReportFilter());
    CHECK(cr.tests.size() == 1 && cr.tests[0].candidates == 3 && cr.tests[0].passes == 1 && cr.tests[0].fails == 1 && cr.tests[0].abandoned == 2 && cr.tests[0].firstTimePasses == 1,
          "course test summary: %d cand %d pass %d fail %d abandoned", cr.tests.empty() ? -1 : cr.tests[0].candidates, cr.tests.empty() ? -1 : cr.tests[0].passes,
          cr.tests.empty() ? -1 : cr.tests[0].fails, cr.tests.empty() ? -1 : cr.tests[0].abandoned);
    CHECK(courseReportText(cr).find("Driving tests") != std::string::npos && exportCoursePdf(cr, (dir / "course.pdf").string()), "course text and PDF");

    // reload from disk: attempts and links persist
    RecordsDb db2;
    CHECK(db2.open(dir.string(), &err), "reopen");
    db2.setTests({threePartTest()});
    CHECK(db2.testAttempts().size() == 4 && db2.findTestAttempt(id)->status == "passed" && db2.findSession(s3)->testAttempt == id, "persisted");
    CHECK(db2.gradeAttempt(*db2.findTestAttempt(id)).passed, "re-grade from disk: PASS");
    fs::remove_all(dir);
}

static void testSignoffGate() {
    fs::path dir = freshDir("drivetest_gate");
    RecordsDb db; std::string err;
    db.open(dir.string(), &err);
    UserAccount adm; adm.username = "admin"; adm.name = "Admin"; adm.role = "admin";
    db.addUser(adm, Credentials::derive("admin-pass", kIt), &err);
    UserAccount ch; ch.username = "chief"; ch.name = "Chief"; ch.role = "chief_instructor";
    db.login("admin", "admin-pass", &err);
    db.addUser(ch, Credentials::derive("chief-pass", kIt), &err);
    UserAccount in; in.username = "ins"; in.name = "Ins"; in.role = "instructor";
    db.addUser(in, Credentials::derive("ins-pass1", kIt), &err);
    Trainee t; t.id = "NA/9"; t.name = "Ade";
    db.saveTrainee(t, &err);
    db.setSyllabi({Syllabus::fromJson(Json::parse(R"({"id":"s","default":true,"levels":[{"id":"basic","lessons":["a"]},{"id":"intermediate","lessons":["b"]}]})"))});
    db.setTests({TestDefinition::fromJson(Json::parse(R"({"id":"bt","title":"Basic test","syllabus":"s","level":"basic","required_for_signoff":true,"parts":["a"],"criteria":{"retest_wait_days":0}})"))});
    db.logout(); db.login("ins", "ins-pass1", &err);
    CHECK(db.startTest("NA/9", "bt", "S", &err).empty(), "test locked before the level lessons are complete (%s)", err.c_str());
    SessionRecord s = sess("", "a", 90); s.traineeId = "NA/9"; s.startedAt = RecordsDb::nowLocal();
    std::string sid = db.addSession(s, Json(), &err);
    db.logout(); db.login("chief", "chief-pass", &err);
    CHECK(db.signOffSession(sid, true, "", &err), "lesson pass approved (%s)", err.c_str());
    CHECK(!db.signOffLevel("NA/9", "basic", "", &err) && err.find("Basic test") != std::string::npos, "level sign-off waits for the test (%s)", err.c_str());
    db.logout(); db.login("ins", "ins-pass1", &err);
    CHECK(db.startTest("NA/9", "bt", "S", &err).empty() && err.find("independent examiner") != std::string::npos, "the trainee's own instructor may not examine (%s)", err.c_str());
    db.logout(); db.login("chief", "chief-pass", &err);
    std::string tid = db.startTest("NA/9", "bt", "S", &err);
    CHECK(!tid.empty(), "test now open to an independent examiner (%s)", err.c_str());
    SessionRecord ts = sess("", "a", 88); ts.traineeId = "NA/9"; ts.startedAt = RecordsDb::nowLocal();
    std::string tsid = db.addSession(ts, Json(), &err);
    CHECK(db.recordTestPart(tid, tsid, &err) && db.testPassed("NA/9", "bt"), "test passed (%s)", err.c_str());
    db.logout(); db.login("chief", "chief-pass", &err);
    CHECK(db.signOffLevel("NA/9", "basic", "", &err), "level signed off after the test (%s)", err.c_str());
    CHECK(db.syllabusProgress("NA/9").levels[0].lessons[0].approved == 1, "the test part did not add a lesson pass");
    fs::remove_all(dir);
}

static void testServer() {
    fs::path dir = freshDir("drivetest_srv"), data = freshDir("drivetest_data");
    fs::create_directories(data / "tests");
    Json tj = Json::parse(R"({"format":"ids-test-1","id":"t1","title":"T1","parts":["a","b"],"criteria":{"retest_wait_days":0}})");
    tj.saveFile((data / "tests" / "t1.json").string());
    std::string err;
    {
        RecordsDb db; db.open(dir.string(), &err);
        UserAccount adm; adm.username = "admin"; adm.name = "Admin"; adm.role = "admin";
        db.addUser(adm, Credentials::derive("admin-pass", kIt), &err);
        db.login("admin", "admin-pass", &err);
        Trainee t; t.id = "NA/5"; t.name = "Ibrahim"; db.saveTrainee(t, &err);
    }
    RecordsServer server;
    int port = 0;
    for (int tries = 0; tries < 20 && !port; ++tries) {
        int p = 20000 + static_cast<int>(std::random_device{}() % 20000);
        if (server.start(dir.string(), data.string(), p, &err, "127.0.0.1")) port = p;
    }
    CHECK(port != 0, "server listening %s", err.c_str());
    std::atomic<bool> run{true};
    std::thread th([&] { while (run) server.poll(20); });
    std::string url = "ids://127.0.0.1:" + std::to_string(port);
    RecordsDb a, b;
    CHECK(a.open(url, &err) && a.login("admin", "admin-pass", &err), "client A %s", err.c_str());
    CHECK(b.open(url, &err) && b.login("admin", "admin-pass", &err), "client B %s", err.c_str());
    std::string id = a.startTest("NA/5", "t1", "Station 1", &err);
    CHECK(!id.empty() && a.openTestAttempt("NA/5"), "remote start (%s)", err.c_str());
    CHECK(b.startTest("NA/5", "t1", "Station 2", &err).empty(), "the server refuses a second open attempt (%s)", err.c_str());
    SessionRecord s1 = sess("", "a", 90); s1.traineeId = "NA/5"; s1.startedAt = RecordsDb::nowLocal();
    std::string sid = a.addSession(s1, Json(), &err);
    CHECK(a.recordTestPart(id, sid, &err), "remote part (%s)", err.c_str());
    SessionRecord s2 = sess("", "b", 60); s2.traineeId = "NA/5"; s2.startedAt = RecordsDb::nowLocal();
    std::string sid2 = b.addSession(s2, Json(), &err);
    CHECK(b.recordTestPart(id, sid2, &err), "part from the other station (%s)", err.c_str());
    CHECK(a.sync(&err) && a.findTestAttempt(id) && a.findTestAttempt(id)->status == "failed", "graded FAIL by the server, seen after sync");
    CHECK(a.findSession(sid2) && a.findSession(sid2)->testAttempt == id, "session link synced");
    run = false; th.join(); server.stop();
    fs::remove_all(dir); fs::remove_all(data);
}

int main() {
    testDefinitions();
    testClassify();
    testGrading();
    testEligibility();
    testRecordsFlow();
    testSignoffGate();
    testServer();
    std::printf("driving test: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
