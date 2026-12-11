// IDS Engine - trainee performance dashboards and course reports.
//
// Everything here is computed from the trainee records (RecordsDb): nothing new is stored, so a
// dashboard or report always agrees with the session history it was built from, and it works the
// same on a local records folder and on a shared records server (ids://HOST:PORT).
//
//   TraineeDashboard  one trainee's progress over time: score trend, pass rate, most common faults,
//                     syllabus status and "needs attention" flags.
//   CourseReport      a cohort (one course, optionally a unit, level and date range): totals, weekly
//                     trend, lesson and fault tables, instructor summary, every trainee's dashboard.
//
// Exports: CSV tables and a printable PDF (charts included). Any logged-in role may open a trainee
// dashboard; course reports need Perm::CourseReports (chief instructor and administrator).
// Guide: docs/INSTRUCTOR.md §11.
#pragma once
#include <map>
#include <string>
#include <vector>
#include "ids/records.h"

namespace ids {

// Which sessions and trainees a dashboard or report covers. Empty strings mean "any".
struct ReportFilter {
    std::string course;            // trainee course, compared without case ("" = all courses)
    std::string unit, level;       // trainee unit / current training level
    std::string from, to;          // session dates "YYYY-MM-DD", inclusive
    std::string asOf;              // "today" for the inactivity check ("" = today's date)
    bool includeInactive = false;  // include trainees marked inactive
    int inactiveDays = 14;         // flag a trainee with no session for this many days
    std::string describe() const;  // "Course 'DVR 1/26', 2026-11-01 to 2026-12-11"
};

struct FaultCount {
    std::string rule, label;       // assessment rule id and a readable label ("lane_departure", "Lane departure")
    int count = 0, critical = 0, sessions = 0, trainees = 0;
    double penalty = 0;            // points deducted in total
};

struct ScorePoint {                // one assessed session, oldest first
    std::string sessionId, date, lesson, lessonTitle;
    double score = 0, passMark = 70;
    bool passed = false;
    int critical = 0, faults = 0;
};

struct TestLine {                  // one driving test attempt (docs/DRIVING_TEST.md)
    std::string attemptId, testId, title, date, status, summary;   // status: passed, failed, abandoned, in_progress
};

struct TestSummary {               // one driving test across the trainees of a report
    std::string testId, title;
    int candidates = 0, attempts = 0, passes = 0, fails = 0, abandoned = 0, inProgress = 0;
    int firstTimePasses = 0;       // candidates who passed at their first decided attempt
};

struct TraineeDashboard {
    std::string traineeId, name, course, unit, level;
    bool active = true;
    int sessions = 0, passes = 0, criticalErrors = 0, faultEvents = 0;
    double averageScore = 0, bestScore = 0, passRate = 0;   // passRate 0..1
    double recentAverage = 0;      // mean of the last 5 sessions
    double trend = 0;              // score points per session (least-squares slope over the last 10)
    std::string trendWord;         // "improving", "steady", "declining", "" (fewer than 3 sessions)
    double hours = 0, km = 0;      // simulator time and distance
    std::string firstDate, lastDate;
    std::vector<ScorePoint> scores;
    std::vector<FaultCount> faults;   // most frequent first
    // syllabus
    std::string syllabusTitle, currentLevel;   // currentLevel: title of the first level not complete
    int lessonsRequired = 0, lessonsComplete = 0, awaitingSignoff = 0;
    double syllabusPercent = 0;    // required lessons complete across the whole syllabus, 0..100
    std::vector<std::string> flags;   // reasons this trainee needs attention (empty = none)
    std::vector<TestLine> tests;      // driving test attempts in the date range, newest first
};

struct LessonSummary {
    std::string lesson, title, level;
    int attempts = 0, passes = 0, trainees = 0, traineesPassed = 0, firstTimePasses = 0;
    double averageScore = 0;
    double attemptsToPass = 0;     // mean attempts up to and including the first pass (trainees who passed)
};

struct InstructorSummary {
    std::string instructor;        // display name (or log-in name)
    int sessions = 0, passes = 0, trainees = 0, signedOff = 0;
    double averageScore = 0;
};

struct PeriodSummary {             // one calendar week (Monday to Sunday)
    std::string weekStart;         // "YYYY-MM-DD" (a Monday)
    int sessions = 0, passes = 0, faults = 0, critical = 0;
    double averageScore = 0;
    std::map<std::string, int> byRule;   // fault counts by rule id
};

struct CourseReport {
    ReportFilter filter;
    std::string generatedAt, generatedBy;
    int trainees = 0, activeTrainees = 0, sessions = 0, passes = 0, criticalErrors = 0, faultEvents = 0;
    double averageScore = 0, passRate = 0, hours = 0, km = 0, averageSyllabusPercent = 0;
    std::map<std::string, int> levels;           // trainees by current training level
    std::vector<TraineeDashboard> people;        // sorted by service number
    std::vector<LessonSummary> lessons;          // syllabus order where known, then by id
    std::vector<FaultCount> faults;              // most frequent first
    std::vector<InstructorSummary> instructors;  // most sessions first
    std::vector<PeriodSummary> weeks;            // oldest first, empty weeks included
    std::vector<std::string> topRules;           // up to 5 most frequent rule ids (weekly trend columns)
    std::vector<TestSummary> tests;              // driving tests taken by these trainees in the date range
    int needingAttention() const;
};

// Readable label for an assessment rule id: "lane_departure" -> "Lane departure".
std::string faultLabel(const std::string& rule);
// Monday of the week containing a "YYYY-MM-DD..." date ("" if the date cannot be read).
std::string weekStartOf(const std::string& date);

TraineeDashboard buildTraineeDashboard(const RecordsDb& db, const std::string& traineeId, const ReportFilter& f = ReportFilter());
CourseReport buildCourseReport(const RecordsDb& db, const ReportFilter& f);
// Distinct course names with trainee counts (active trainees only unless includeInactive).
std::vector<std::pair<std::string, int>> listCourses(const RecordsDb& db, bool includeInactive = false);

// CSV tables. `table`: trainees, lessons, faults, weekly, instructors.
bool exportCourseCsv(const CourseReport& r, const std::string& table, const std::string& path);
// All five tables as PREFIX_<table>.csv; returns the files written.
std::vector<std::string> exportCourseCsvAll(const CourseReport& r, const std::string& prefix);
bool exportCoursePdf(const CourseReport& r, const std::string& path);
bool exportDashboardPdf(const RecordsDb& db, const TraineeDashboard& d, const std::string& path);
// Text summaries for the command line.
std::string courseReportText(const CourseReport& r);
std::string dashboardText(const TraineeDashboard& d);

}  // namespace ids
