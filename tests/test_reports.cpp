// IDS Engine - tests for trainee dashboards and course reports (ids/analytics.h).
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>
#include <string>
#include "ids/analytics.h"
#include "ids/records.h"

using namespace ids;
namespace fs = std::filesystem;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, ...) do { if (cond) { ++g_pass; } else { ++g_fail; std::printf("  FAIL %s:%d: %s  ", __FILE__, __LINE__, #cond); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static const std::string D = IDS_DATA_DIR;

static fs::path freshDir(const std::string& name) {
    fs::path p = fs::temp_directory_path() / ("ids_test_" + name + "_" + std::to_string(std::random_device{}()));
    fs::remove_all(p);
    return p;
}

static Json ev(const std::string& rule, double penalty, bool critical = false) {
    Json e = Json::object(); e["t"] = 10.0; e["rule"] = rule; e["message"] = rule; e["penalty"] = penalty; e["critical"] = critical;
    return e;
}

static SessionRecord sess(const std::string& trainee, const std::string& lesson, double score, const std::string& date, const std::string& instructor,
                          std::vector<Json> events = {}, int critical = 0) {
    SessionRecord s;
    s.traineeId = trainee; s.lesson = lesson; s.lessonTitle = lesson; s.level = "basic";
    s.score = score; s.passMark = 70; s.passed = score >= 70 && critical == 0; s.finished = true; s.criticalErrors = critical;
    s.startedAt = date + " 09:00:00"; s.instructor = instructor;
    s.metrics = Json::object(); s.metrics["duration_s"] = 600.0; s.metrics["distance_m"] = 2500.0;
    for (auto& e : events) s.events.push(e);
    return s;
}

static std::string slurp(const std::string& p) { std::ifstream f(p, std::ios::binary); std::stringstream ss; ss << f.rdbuf(); return ss.str(); }

static void testHelpers() {
    CHECK(weekStartOf("2026-12-11") == "2026-12-07", "Friday -> Monday %s", weekStartOf("2026-12-11").c_str());
    CHECK(weekStartOf("2026-12-07 08:00:00") == "2026-12-07", "Monday stays");
    CHECK(weekStartOf("2026-12-13") == "2026-12-07", "Sunday belongs to the week before");
    CHECK(weekStartOf("2027-01-01") == "2026-12-28", "across the year end %s", weekStartOf("2027-01-01").c_str());
    CHECK(weekStartOf("bad").empty(), "unreadable date");
    CHECK(faultLabel("lane_departure") == "Lane departure" && faultLabel("instructor") == "Instructor penalty", "labels");
}

static void testReports() {
    fs::path dir = freshDir("reports");
    RecordsDb db; std::string err;
    CHECK(db.open(dir.string(), &err), "open %s", err.c_str());
    db.loadSyllabi(D);
    auto addT = [&](const std::string& id, const std::string& name, const std::string& course, bool active = true) {
        Trainee t; t.id = id; t.rank = "Pte"; t.name = name; t.unit = "1 Div"; t.course = course; t.active = active;
        CHECK(db.saveTrainee(t, &err), "trainee %s %s", id.c_str(), err.c_str());
    };
    addT("NA/1", "Bello", "DVR 1/26");
    addT("NA/2", "Okon", "dvr 1/26");      // same course, other spelling
    addT("NA/3", "Musa", "DVR 2/26");
    addT("NA/4", "Idris", "DVR 1/26", false);
    addT("NA/5", "Eze", "DVR 1/26");       // no sessions
    auto add = [&](SessionRecord s) { CHECK(!db.addSession(s, Json(), &err).empty(), "add %s", err.c_str()); };
    // NA/1 improves steadily over three weeks
    add(sess("NA/1", "basic_moveoff_stop", 55, "2026-11-23", "Sgt Okafor", {ev("stall", 5), ev("lane_departure", 10)}));
    add(sess("NA/1", "basic_moveoff_stop", 65, "2026-11-25", "Sgt Okafor", {ev("lane_departure", 10)}));
    add(sess("NA/1", "basic_moveoff_stop", 80, "2026-12-01", "Sgt Okafor", {ev("lane_departure", 5), ev("note", 0)}));
    add(sess("NA/1", "basic_hill_start", 90, "2026-12-08", "WO1 Musa"));
    // NA/2 fails three times in a row, one critical, and stopped training
    add(sess("NA/2", "basic_moveoff_stop", 75, "2026-11-23", "Sgt Okafor"));
    add(sess("NA/2", "basic_hill_start", 50, "2026-11-24", "Sgt Okafor", {ev("rollback", 20)}));
    add(sess("NA/2", "basic_hill_start", 40, "2026-11-25", "Sgt Okafor", {ev("rollback", 20), ev("stall", 5)}));
    add(sess("NA/2", "basic_hill_start", 30, "2026-11-26", "Sgt Okafor", {ev("collision", 0, true)}, 1));
    // other course, and an inactive trainee in this one
    add(sess("NA/3", "basic_moveoff_stop", 88, "2026-12-02", "WO1 Musa", {ev("stall", 5)}));
    add(sess("NA/4", "basic_moveoff_stop", 20, "2026-12-02", "WO1 Musa"));

    ReportFilter f; f.asOf = "2026-12-11";
    TraineeDashboard d1 = buildTraineeDashboard(db, "NA/1", f);
    CHECK(d1.sessions == 4 && d1.passes == 2, "NA/1 counts %d %d", d1.sessions, d1.passes);
    CHECK(std::abs(d1.averageScore - 72.5) < 1e-9 && std::abs(d1.passRate - 0.5) < 1e-9, "NA/1 average %.2f", d1.averageScore);
    CHECK(d1.trendWord == "improving" && std::abs(d1.trend - 12.0) < 1e-9, "NA/1 trend %s %.2f", d1.trendWord.c_str(), d1.trend);
    CHECK(d1.faultEvents == 4 && !d1.faults.empty() && d1.faults[0].rule == "lane_departure" && d1.faults[0].count == 3, "NA/1 faults (zero-penalty events ignored)");
    CHECK(d1.flags.empty(), "NA/1 needs no attention (%zu flags)", d1.flags.size());
    CHECK(std::abs(d1.hours - 4 * 600 / 3600.0) < 1e-9 && std::abs(d1.km - 10.0) < 1e-9, "NA/1 time and distance");
    CHECK(d1.firstDate == "2026-11-23" && d1.lastDate == "2026-12-08", "NA/1 dates");
    CHECK(d1.lessonsRequired > 0 && !d1.currentLevel.empty() && !d1.syllabusTitle.empty(), "NA/1 syllabus status %d %s", d1.lessonsRequired, d1.currentLevel.c_str());

    TraineeDashboard d2 = buildTraineeDashboard(db, "NA/2", f);
    auto hasFlag = [](const TraineeDashboard& d, const std::string& part) { for (auto& s : d.flags) if (s.find(part) != std::string::npos) return true; return false; };
    CHECK(hasFlag(d2, "3 fails in a row"), "fail run flag");
    CHECK(hasFlag(d2, "critical error"), "critical flag");
    CHECK(hasFlag(d2, "declining"), "declining flag (%s %.1f)", d2.trendWord.c_str(), d2.trend);
    CHECK(hasFlag(d2, "no session for 15 days"), "inactivity flag");
    CHECK(hasFlag(buildTraineeDashboard(db, "NA/5", f), "no sessions yet"), "no sessions flag");

    // date filter
    ReportFilter dec = f; dec.from = "2026-12-01";
    TraineeDashboard d1d = buildTraineeDashboard(db, "NA/1", dec);
    CHECK(d1d.sessions == 2 && d1d.trendWord.empty(), "date filter: %d sessions", d1d.sessions);

    // course report
    ReportFilter cf = f; cf.course = "DVR 1/26";
    CourseReport r = buildCourseReport(db, cf);
    CHECK(r.trainees == 3, "course has 3 active trainees (case-insensitive, inactive left out): %d", r.trainees);
    CHECK(r.sessions == 8 && r.passes == 3, "course sessions %d passes %d", r.sessions, r.passes);
    CHECK(r.criticalErrors == 1, "course criticals");
    CHECK(r.needingAttention() == 2, "NA/2 and NA/5 need attention: %d", r.needingAttention());
    CHECK(!r.faults.empty() && r.faults[0].rule == "lane_departure" && r.faults[0].trainees == 1, "top fault %s", r.faults.empty() ? "" : r.faults[0].rule.c_str());
    bool stallOk = false, rollOk = false;
    for (auto& fc : r.faults) {
        if (fc.rule == "stall") stallOk = fc.count == 2 && fc.trainees == 2 && fc.sessions == 2;
        if (fc.rule == "rollback") rollOk = fc.count == 2 && std::abs(fc.penalty - 40) < 1e-9;
    }
    CHECK(stallOk && rollOk, "fault counts by trainee and penalty");
    CHECK(r.weeks.size() == 3 && r.weeks[0].weekStart == "2026-11-23" && r.weeks[2].weekStart == "2026-12-07", "three weeks %zu", r.weeks.size());
    CHECK(r.weeks[0].sessions == 6 && r.weeks[1].sessions == 1 && r.weeks[2].sessions == 1, "sessions per week");
    CHECK(r.weeks[0].byRule["rollback"] == 2, "weekly fault by rule");
    const LessonSummary* hill = nullptr; const LessonSummary* move = nullptr;
    for (auto& l : r.lessons) { if (l.lesson == "basic_hill_start") hill = &l; if (l.lesson == "basic_moveoff_stop") move = &l; }
    CHECK(hill && hill->attempts == 4 && hill->trainees == 2 && hill->traineesPassed == 1 && hill->firstTimePasses == 1, "hill start summary");
    CHECK(move && move->traineesPassed == 2 && std::abs(move->attemptsToPass - 2.0) < 1e-9 && move->firstTimePasses == 1, "move-off: NA/1 passed on try 3, NA/2 on try 1");
    CHECK(r.lessons.size() == 2 && r.lessons[0].lesson == "basic_moveoff_stop", "syllabus order");
    CHECK(r.instructors.size() == 2 && r.instructors[0].instructor == "Sgt Okafor" && r.instructors[0].sessions == 7 && r.instructors[0].trainees == 2, "instructors");
    CHECK(r.levels["basic"] == 3, "level distribution");

    ReportFilter all = f; all.includeInactive = true;
    CHECK(buildCourseReport(db, all).trainees == 5, "all courses with inactive");
    auto cs = listCourses(db);
    CHECK(cs.size() == 2 && cs[0].second == 3, "courses list merges spellings (%zu)", cs.size());

    // exports
    fs::path out = dir / "out";
    fs::create_directories(out);
    auto files = exportCourseCsvAll(r, (out / "dvr").string());
    CHECK(files.size() == 5, "five CSV tables");
    std::string tcsv = slurp((out / "dvr_trainees.csv").string());
    CHECK(tcsv.find("NA/2") != std::string::npos && tcsv.find("3 fails in a row") != std::string::npos, "trainee CSV has flags");
    std::string wcsv = slurp((out / "dvr_weekly.csv").string());
    CHECK(wcsv.find("2026-11-30,1,1,1.000,80.0,1,1.00,0") != std::string::npos, "weekly CSV row: %s", wcsv.c_str());
    CHECK(!exportCourseCsv(r, "nonsense", (out / "x.csv").string()), "unknown table refused");
    CHECK(exportCoursePdf(r, (out / "course.pdf").string()), "course PDF");
    std::string pdf = slurp((out / "course.pdf").string());
    CHECK(pdf.rfind("%PDF-1.4", 0) == 0 && pdf.find("%%EOF") != std::string::npos && pdf.find("Bello") != std::string::npos, "course PDF content");
    CHECK(exportDashboardPdf(db, d2, (out / "dash.pdf").string()) && slurp((out / "dash.pdf").string()).find("fails in a row") != std::string::npos, "dashboard PDF");
    CHECK(courseReportText(r).find("2 trainee(s) need attention") != std::string::npos, "text report");
    CHECK(dashboardText(d1).find("improving") != std::string::npos, "dashboard text");

    // empty report must not crash
    ReportFilter none = f; none.course = "no such course";
    CourseReport e = buildCourseReport(db, none);
    CHECK(e.trainees == 0 && e.sessions == 0 && exportCoursePdf(e, (out / "empty.pdf").string()), "empty report");
    fs::remove_all(dir);
}

static void testRoles() {
    CHECK(!roleAllows("instructor", Perm::CourseReports), "instructors do not get course reports");
    CHECK(roleAllows("chief_instructor", Perm::CourseReports) && roleAllows("admin", Perm::CourseReports), "chief instructor and admin do");
}

int main() {
    testHelpers();
    testReports();
    testRoles();
    std::printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
