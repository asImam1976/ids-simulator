// IDS Engine - trainee performance dashboards and course reports (see ids/analytics.h).
#include "ids/analytics.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <set>
#include <sstream>
#include "pdf_doc.h"

namespace ids {

namespace {

std::string fmt(const char* f, double v) { char b[64]; std::snprintf(b, sizeof b, f, v); return b; }
std::string pct(double frac) { return fmt("%.0f%%", frac * 100.0); }
std::string lower(std::string s) { for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return s; }

std::string csv(const std::string& s) {
    bool q = s.find_first_of(",\"\n\r") != std::string::npos;
    // a leading = + - @ would be run as a formula by spreadsheet programs
    std::string v = (!s.empty() && std::string("=+-@").find(s[0]) != std::string::npos && !(s.size() > 1 && std::isdigit(static_cast<unsigned char>(s[1])))) ? "'" + s : s;
    if (!q) return v;
    std::string o = "\"";
    for (char c : v) { if (c == '"') o += '"'; o += c; }
    return o + "\"";
}

// Days since 1970-01-01 for a civil date (Howard Hinnant's algorithm), and back.
long daysFromCivil(int y, unsigned m, unsigned d) {
    y -= m <= 2;
    const long era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + static_cast<long>(doe) - 719468;
}
std::string civilFromDays(long z) {
    z += 719468;
    const long era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = static_cast<unsigned>(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    const unsigned d = doy - (153 * mp + 2) / 5 + 1;
    const unsigned m = mp < 10 ? mp + 3 : mp - 9;
    const long y = static_cast<long>(yoe) + era * 400 + (m <= 2);
    char b[48]; std::snprintf(b, sizeof b, "%04ld-%02u-%02u", y, m, d);
    return b;
}
bool parseDay(const std::string& s, long* days) {
    int y = 0; unsigned m = 0, d = 0;
    if (s.size() < 10 || std::sscanf(s.c_str(), "%4d-%2u-%2u", &y, &m, &d) != 3 || m < 1 || m > 12 || d < 1 || d > 31) return false;
    *days = daysFromCivil(y, m, d);
    return true;
}

std::string sessionDate(const SessionRecord& s) {
    const std::string& d = s.startedAt.size() >= 10 ? s.startedAt : s.savedAt;
    return d.size() >= 10 ? d.substr(0, 10) : std::string();
}

bool inRange(const SessionRecord& s, const ReportFilter& f) {
    if (f.from.empty() && f.to.empty()) return true;
    std::string d = sessionDate(s);
    if (d.empty()) return false;
    if (!f.from.empty() && d < f.from.substr(0, 10)) return false;
    if (!f.to.empty() && d > f.to.substr(0, 10)) return false;
    return true;
}

bool traineeMatches(const Trainee& t, const ReportFilter& f) {
    if (!t.active && !f.includeInactive) return false;
    if (!f.course.empty() && lower(t.course) != lower(f.course)) return false;
    if (!f.unit.empty() && lower(t.unit) != lower(f.unit)) return false;
    if (!f.level.empty() && t.level != f.level) return false;
    return true;
}

// An event counts as a fault when it cost points or was critical (informational events do not).
bool isFault(const Json& e) { return e.getBool("critical", false) || e.get("penalty", 0.0) > 0; }

void addFaults(std::map<std::string, FaultCount>& m, const SessionRecord& s, std::set<std::pair<std::string, std::string>>* traineeSeen) {
    std::set<std::string> inSession;
    for (auto& e : s.events.items()) {
        if (!isFault(e)) continue;
        std::string rule = e.get("rule", "");
        if (rule.empty()) rule = "other";
        FaultCount& fc = m[rule];
        fc.rule = rule;
        ++fc.count;
        if (e.getBool("critical", false)) ++fc.critical;
        fc.penalty += e.get("penalty", 0.0);
        if (inSession.insert(rule).second) ++fc.sessions;
        if (traineeSeen && traineeSeen->insert({rule, s.traineeId}).second) ++fc.trainees;
    }
}

std::vector<FaultCount> sortedFaults(std::map<std::string, FaultCount>& m) {
    std::vector<FaultCount> v;
    for (auto& kv : m) { kv.second.label = faultLabel(kv.first); v.push_back(kv.second); }
    std::stable_sort(v.begin(), v.end(), [](const FaultCount& a, const FaultCount& b) {
        return a.count != b.count ? a.count > b.count : a.critical > b.critical;
    });
    return v;
}

int faultCount(const SessionRecord& s) { int n = 0; for (auto& e : s.events.items()) n += isFault(e); return n; }

// Sessions in the order they were driven (start time, then save time). The store keeps them in the
// order they were saved, which differs when sessions are imported or synced later.
template <class Pred>
std::vector<const SessionRecord*> chronological(const RecordsDb& db, Pred keep) {
    std::vector<const SessionRecord*> v;
    for (auto& s : db.sessions()) if (keep(s)) v.push_back(&s);
    std::stable_sort(v.begin(), v.end(), [](const SessionRecord* a, const SessionRecord* b) {
        const std::string& ka = a->startedAt.empty() ? a->savedAt : a->startedAt;
        const std::string& kb = b->startedAt.empty() ? b->savedAt : b->startedAt;
        return ka < kb;
    });
    return v;
}

std::string today() { return RecordsDb::nowLocal().substr(0, 10); }

}  // namespace

// ------------------------------------------------------------------ small public helpers

std::string faultLabel(const std::string& rule) {
    if (rule == "instructor") return "Instructor penalty";
    if (rule == "time_limit") return "Time limit exceeded";
    std::string s = rule;
    for (auto& c : s) if (c == '_' || c == '-') c = ' ';
    if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}

std::string weekStartOf(const std::string& date) {
    long d;
    if (!parseDay(date, &d)) return "";
    long wd = ((d % 7) + 7 + 3) % 7;   // 1970-01-01 was a Thursday; 0 = Monday
    return civilFromDays(d - wd);
}

std::string ReportFilter::describe() const {
    std::string s = course.empty() ? "All courses" : "Course " + course;
    if (!unit.empty()) s += ", unit " + unit;
    if (!level.empty()) s += ", level " + level;
    if (!from.empty() || !to.empty()) s += ", sessions " + (from.empty() ? std::string("from the start") : from) + " to " + (to.empty() ? std::string("date") : to);
    else s += ", all sessions";
    if (includeInactive) s += ", inactive trainees included";
    return s;
}

int CourseReport::needingAttention() const { int n = 0; for (auto& p : people) n += !p.flags.empty(); return n; }

std::vector<std::pair<std::string, int>> listCourses(const RecordsDb& db, bool includeInactive) {
    std::map<std::string, std::pair<std::string, int>> m;   // lower-case key -> (first spelling, count)
    for (auto& t : db.trainees()) {
        if ((!t.active && !includeInactive) || t.course.empty()) continue;
        auto& e = m[lower(t.course)];
        if (e.first.empty()) e.first = t.course;
        ++e.second;
    }
    std::vector<std::pair<std::string, int>> v;
    for (auto& kv : m) v.push_back(kv.second);
    return v;
}

// ------------------------------------------------------------------ trainee dashboard

TraineeDashboard buildTraineeDashboard(const RecordsDb& db, const std::string& traineeId, const ReportFilter& f) {
    TraineeDashboard d;
    d.traineeId = traineeId;
    const Trainee* t = db.findTrainee(traineeId);
    if (t) { d.name = t->displayName(); d.course = t->course; d.unit = t->unit; d.level = t->level; d.active = t->active; }
    else d.name = traineeId;

    std::map<std::string, FaultCount> faults;
    std::map<std::string, std::pair<int, int>> perLesson;   // lesson -> (attempts, passes)
    std::map<std::string, std::string> lessonTitle;
    double sum = 0;
    for (const SessionRecord* sp : chronological(db, [&](const SessionRecord& s) { return s.traineeId == traineeId && inRange(s, f); })) {
        const SessionRecord& s = *sp;
        ScorePoint p;
        p.sessionId = s.id; p.date = sessionDate(s); p.lesson = s.lesson; p.lessonTitle = s.lessonTitle.empty() ? s.lesson : s.lessonTitle;
        p.score = s.score; p.passMark = s.passMark; p.passed = s.passed; p.critical = s.criticalErrors; p.faults = faultCount(s);
        d.scores.push_back(p);
        ++d.sessions; d.passes += s.passed; d.criticalErrors += s.criticalErrors; d.faultEvents += p.faults;
        sum += s.score; d.bestScore = std::max(d.bestScore, s.score);
        d.hours += s.metrics.get("duration_s", 0.0) / 3600.0;
        d.km += s.metrics.get("distance_m", 0.0) / 1000.0;
        if (d.firstDate.empty() && !p.date.empty()) d.firstDate = p.date;
        if (!p.date.empty()) d.lastDate = std::max(d.lastDate, p.date);
        auto& pl = perLesson[s.lesson]; ++pl.first; pl.second += s.passed;
        lessonTitle[s.lesson] = p.lessonTitle;
        addFaults(faults, s, nullptr);
    }
    d.faults = sortedFaults(faults);
    if (d.sessions) {
        d.averageScore = sum / d.sessions;
        d.passRate = static_cast<double>(d.passes) / d.sessions;
        std::size_t n5 = std::min<std::size_t>(5, d.scores.size());
        double r = 0; for (std::size_t i = d.scores.size() - n5; i < d.scores.size(); ++i) r += d.scores[i].score;
        d.recentAverage = r / static_cast<double>(n5);
    }
    // least-squares slope over the last 10 sessions
    std::size_t n = std::min<std::size_t>(10, d.scores.size());
    if (n >= 3) {
        double sx = 0, sy = 0, sxx = 0, sxy = 0;
        for (std::size_t i = 0; i < n; ++i) {
            double x = static_cast<double>(i), y = d.scores[d.scores.size() - n + i].score;
            sx += x; sy += y; sxx += x * x; sxy += x * y;
        }
        double den = n * sxx - sx * sx;
        d.trend = den != 0 ? (n * sxy - sx * sy) / den : 0;
        d.trendWord = d.trend >= 1.0 ? "improving" : d.trend <= -1.0 ? "declining" : "steady";
    }

    // syllabus status (always as of now: sign-offs and prerequisites do not depend on the date filter)
    TraineeProgress sp = db.syllabusProgress(traineeId);
    d.syllabusTitle = sp.syllabusTitle;
    for (auto& L : sp.levels)
        for (auto& l : L.lessons) {
            if (l.state == LessonState::AwaitingSignoff) ++d.awaitingSignoff;
            if (l.optional) continue;
            ++d.lessonsRequired;
            if (L.credited || l.state == LessonState::Complete) ++d.lessonsComplete;
        }
    if (!sp.levels.empty()) d.currentLevel = sp.currentLevel >= 0 ? sp.levels[static_cast<std::size_t>(sp.currentLevel)].title : "Syllabus complete";
    d.syllabusPercent = d.lessonsRequired ? 100.0 * d.lessonsComplete / d.lessonsRequired : 0;

    // needs-attention flags
    int failRun = 0;
    for (auto it = d.scores.rbegin(); it != d.scores.rend() && !it->passed; ++it) ++failRun;
    if (failRun >= 3) d.flags.push_back(std::to_string(failRun) + " fails in a row");
    for (std::size_t i = d.scores.size() >= 3 ? d.scores.size() - 3 : 0; i < d.scores.size(); ++i)
        if (d.scores[i].critical > 0) { d.flags.push_back("critical error in the last 3 sessions"); break; }
    if (d.sessions >= 4 && d.passRate < 0.5) d.flags.push_back("pass rate " + pct(d.passRate));
    if (d.trendWord == "declining") d.flags.push_back("scores declining (" + fmt("%.1f", d.trend) + " per session)");
    for (auto& kv : perLesson)
        if (kv.second.first >= 5 && kv.second.second == 0)
            d.flags.push_back(std::to_string(kv.second.first) + " attempts at " + lessonTitle[kv.first] + " without a pass");
    if (d.active) {
        long now, last;
        std::string asOf = f.asOf.empty() ? (f.to.empty() ? today() : f.to) : f.asOf;
        if (d.sessions == 0) d.flags.push_back("no sessions yet");
        else if (f.inactiveDays > 0 && parseDay(asOf, &now) && parseDay(d.lastDate, &last) && now - last >= f.inactiveDays)
            d.flags.push_back("no session for " + std::to_string(now - last) + " days");
    }

    // driving tests (attempts started in the date range)
    std::map<std::string, std::string> lastDecided;   // test id -> status of the newest decided attempt
    for (auto* a : db.testAttemptsFor(traineeId)) {   // newest first
        std::string day = a->startedAt.substr(0, 10);
        if ((!f.from.empty() && day < f.from) || (!f.to.empty() && day > f.to)) continue;
        TestLine tl;
        tl.attemptId = a->id; tl.testId = a->testId; tl.title = a->testTitle.empty() ? a->testId : a->testTitle;
        tl.date = day; tl.status = a->status;
        tl.summary = a->status == "abandoned" ? "abandoned: " + a->abandonReason : a->result.get("summary", a->status.c_str());
        d.tests.push_back(tl);
        if (a->decided() && !lastDecided.count(a->testId)) lastDecided[a->testId] = a->status;
    }
    for (auto& kv : lastDecided)
        if (kv.second == "failed")
            for (auto& tl : d.tests) if (tl.testId == kv.first) { d.flags.push_back("failed the " + tl.title + " (" + tl.date + ")"); break; }
    return d;
}

// ------------------------------------------------------------------ course report

CourseReport buildCourseReport(const RecordsDb& db, const ReportFilter& f) {
    CourseReport r;
    r.filter = f;
    r.generatedAt = RecordsDb::nowLocal();
    if (const UserAccount* u = db.currentUser()) r.generatedBy = u->displayName();

    std::set<std::string> ids;
    for (auto& t : db.trainees()) if (traineeMatches(t, f)) ids.insert(t.id);
    for (auto& id : ids) {
        r.people.push_back(buildTraineeDashboard(db, id, f));
        const auto& p = r.people.back();
        ++r.levels[p.level];
        r.activeTrainees += p.active;
        r.averageSyllabusPercent += p.syllabusPercent;
    }
    r.trainees = static_cast<int>(r.people.size());
    if (r.trainees) r.averageSyllabusPercent /= r.trainees;

    std::map<std::string, FaultCount> faults;
    std::set<std::pair<std::string, std::string>> faultTrainee;
    struct LessonAcc { LessonSummary s; double sum = 0; std::map<std::string, int> tries; std::set<std::string> passedBy; int toPassSum = 0; };
    std::map<std::string, LessonAcc> lessons;
    struct InsAcc { InstructorSummary s; double sum = 0; std::set<std::string> trainees; };
    std::map<std::string, InsAcc> ins;
    std::map<std::string, PeriodSummary> weeks;
    std::map<std::string, double> weekSum;
    double sum = 0;
    for (const SessionRecord* sp : chronological(db, [&](const SessionRecord& s) { return ids.count(s.traineeId) && inRange(s, f); })) {
        const SessionRecord& s = *sp;
        ++r.sessions; r.passes += s.passed; r.criticalErrors += s.criticalErrors; sum += s.score;
        int nf = faultCount(s);
        r.faultEvents += nf;
        r.hours += s.metrics.get("duration_s", 0.0) / 3600.0;
        r.km += s.metrics.get("distance_m", 0.0) / 1000.0;
        addFaults(faults, s, &faultTrainee);

        LessonAcc& la = lessons[s.lesson];
        la.s.lesson = s.lesson;
        if (!s.lessonTitle.empty()) la.s.title = s.lessonTitle;
        if (!s.level.empty()) la.s.level = s.level;
        ++la.s.attempts; la.s.passes += s.passed; la.sum += s.score;
        int& tries = la.tries[s.traineeId];
        ++tries;
        if (s.passed && !la.passedBy.count(s.traineeId)) {
            la.passedBy.insert(s.traineeId);
            la.toPassSum += tries;
            if (tries == 1) ++la.s.firstTimePasses;
        }

        std::string who = !s.instructor.empty() ? s.instructor : !s.instructorId.empty() ? s.instructorId : "(not recorded)";
        InsAcc& ia = ins[who];
        ia.s.instructor = who;
        ++ia.s.sessions; ia.s.passes += s.passed; ia.sum += s.score; ia.trainees.insert(s.traineeId);
        ia.s.signedOff += s.signoff == "approved";

        std::string wk = weekStartOf(sessionDate(s));
        if (!wk.empty()) {
            PeriodSummary& w = weeks[wk];
            w.weekStart = wk;
            ++w.sessions; w.passes += s.passed; w.faults += nf; w.critical += s.criticalErrors;
            weekSum[wk] += s.score;
            for (auto& e : s.events.items()) if (isFault(e)) ++w.byRule[e.get("rule", "").empty() ? "other" : e.get("rule", "")];
        }
    }
    if (r.sessions) { r.averageScore = sum / r.sessions; r.passRate = static_cast<double>(r.passes) / r.sessions; }
    r.faults = sortedFaults(faults);
    for (std::size_t i = 0; i < r.faults.size() && i < 5; ++i) r.topRules.push_back(r.faults[i].rule);

    // lessons in syllabus order (the syllabus of the first trainee), then the rest by id
    std::vector<std::string> order;
    const Trainee* first = r.people.empty() ? nullptr : db.findTrainee(r.people.front().traineeId);
    if (const Syllabus* syl = first ? db.syllabusFor(*first) : nullptr)
        for (auto& L : syl->levels) for (auto& l : L.lessons) if (lessons.count(l.lesson)) order.push_back(l.lesson);
    for (auto& kv : lessons) if (std::find(order.begin(), order.end(), kv.first) == order.end()) order.push_back(kv.first);
    for (auto& id : order) {
        LessonAcc& la = lessons[id];
        la.s.averageScore = la.s.attempts ? la.sum / la.s.attempts : 0;
        la.s.trainees = static_cast<int>(la.tries.size());
        la.s.traineesPassed = static_cast<int>(la.passedBy.size());
        la.s.attemptsToPass = la.passedBy.empty() ? 0 : static_cast<double>(la.toPassSum) / la.passedBy.size();
        if (la.s.title.empty()) la.s.title = id;
        r.lessons.push_back(la.s);
    }
    for (auto& kv : ins) {
        kv.second.s.averageScore = kv.second.s.sessions ? kv.second.sum / kv.second.s.sessions : 0;
        kv.second.s.trainees = static_cast<int>(kv.second.trainees.size());
        r.instructors.push_back(kv.second.s);
    }
    std::stable_sort(r.instructors.begin(), r.instructors.end(), [](const InstructorSummary& a, const InstructorSummary& b) { return a.sessions > b.sessions; });
    // weeks, oldest first, with the empty weeks in between (so a gap in training shows on the chart)
    if (!weeks.empty()) {
        long a, b;
        parseDay(weeks.begin()->first, &a); parseDay(weeks.rbegin()->first, &b);
        for (long d = a; d <= b; d += 7) {
            std::string k = civilFromDays(d);
            PeriodSummary w = weeks.count(k) ? weeks[k] : PeriodSummary();
            w.weekStart = k;
            w.averageScore = w.sessions ? weekSum[k] / w.sessions : 0;
            r.weeks.push_back(w);
        }
    }
    // driving tests: the trainees' attempts (newest first in each dashboard), counted per test
    std::map<std::string, TestSummary> tests;
    std::vector<std::string> testOrder;
    for (auto& td : db.tests()) testOrder.push_back(td.id);
    for (auto& p : r.people) {
        std::map<std::string, bool> seen, firstDecidedPassed;
        for (auto it = p.tests.rbegin(); it != p.tests.rend(); ++it) {   // oldest first
            TestSummary& ts = tests[it->testId];
            ts.testId = it->testId; if (ts.title.empty()) ts.title = it->title;
            if (!seen[it->testId]) { seen[it->testId] = true; ++ts.candidates; }
            ++ts.attempts;
            if (it->status == "passed") ++ts.passes;
            else if (it->status == "failed") ++ts.fails;
            else if (it->status == "abandoned") ++ts.abandoned;
            else ++ts.inProgress;
            if ((it->status == "passed" || it->status == "failed") && !firstDecidedPassed.count(it->testId)) {
                firstDecidedPassed[it->testId] = it->status == "passed";
                if (it->status == "passed") ++ts.firstTimePasses;
            }
        }
    }
    for (auto& kv : tests) if (std::find(testOrder.begin(), testOrder.end(), kv.first) == testOrder.end()) testOrder.push_back(kv.first);
    for (auto& id : testOrder) if (tests.count(id)) r.tests.push_back(tests[id]);
    return r;
}


// ------------------------------------------------------------------ CSV

static std::string joinFlags(const std::vector<std::string>& v) {
    std::string s;
    for (auto& f : v) s += (s.empty() ? "" : "; ") + f;
    return s;
}

bool exportCourseCsv(const CourseReport& r, const std::string& table, const std::string& path) {
    if (table != "trainees" && table != "lessons" && table != "faults" && table != "weekly" && table != "instructors") return false;
    std::ofstream o(path, std::ios::binary);
    if (!o) return false;
    if (table == "trainees") {
        o << "trainee_id,name,course,unit,level,active,sessions,passes,pass_rate,average_score,best_score,recent_average,trend_per_session,trend,"
             "critical_errors,fault_events,hours,km,first_session,last_session,syllabus,current_level,lessons_complete,lessons_required,"
             "syllabus_percent,awaiting_signoff,top_fault,needs_attention\n";
        for (auto& p : r.people)
            o << csv(p.traineeId) << ',' << csv(p.name) << ',' << csv(p.course) << ',' << csv(p.unit) << ',' << csv(p.level) << ','
              << (p.active ? "yes" : "no") << ',' << p.sessions << ',' << p.passes << ',' << fmt("%.3f", p.passRate) << ','
              << fmt("%.1f", p.averageScore) << ',' << fmt("%.1f", p.bestScore) << ',' << fmt("%.1f", p.recentAverage) << ','
              << fmt("%.2f", p.trend) << ',' << p.trendWord << ',' << p.criticalErrors << ',' << p.faultEvents << ','
              << fmt("%.2f", p.hours) << ',' << fmt("%.2f", p.km) << ',' << p.firstDate << ',' << p.lastDate << ','
              << csv(p.syllabusTitle) << ',' << csv(p.currentLevel) << ',' << p.lessonsComplete << ',' << p.lessonsRequired << ','
              << fmt("%.0f", p.syllabusPercent) << ',' << p.awaitingSignoff << ',' << csv(p.faults.empty() ? "" : p.faults[0].label) << ','
              << csv(joinFlags(p.flags)) << '\n';
    } else if (table == "lessons") {
        o << "lesson,title,level,attempts,passes,pass_rate,average_score,trainees,trainees_passed,first_time_passes,attempts_to_pass\n";
        for (auto& l : r.lessons)
            o << csv(l.lesson) << ',' << csv(l.title) << ',' << csv(l.level) << ',' << l.attempts << ',' << l.passes << ','
              << fmt("%.3f", l.attempts ? static_cast<double>(l.passes) / l.attempts : 0.0) << ',' << fmt("%.1f", l.averageScore) << ','
              << l.trainees << ',' << l.traineesPassed << ',' << l.firstTimePasses << ',' << fmt("%.2f", l.attemptsToPass) << '\n';
    } else if (table == "faults") {
        o << "rule,fault,count,critical,penalty_points,sessions,trainees,per_session\n";
        for (auto& f : r.faults)
            o << csv(f.rule) << ',' << csv(f.label) << ',' << f.count << ',' << f.critical << ',' << fmt("%.1f", f.penalty) << ','
              << f.sessions << ',' << f.trainees << ',' << fmt("%.3f", r.sessions ? static_cast<double>(f.count) / r.sessions : 0.0) << '\n';
    } else if (table == "weekly") {
        o << "week_start,sessions,passes,pass_rate,average_score,faults,faults_per_session,critical_errors";
        for (auto& k : r.topRules) o << ',' << csv(faultLabel(k));
        o << '\n';
        for (auto& w : r.weeks) {
            o << w.weekStart << ',' << w.sessions << ',' << w.passes << ',' << fmt("%.3f", w.sessions ? static_cast<double>(w.passes) / w.sessions : 0.0) << ','
              << (w.sessions ? fmt("%.1f", w.averageScore) : std::string()) << ',' << w.faults << ','
              << fmt("%.2f", w.sessions ? static_cast<double>(w.faults) / w.sessions : 0.0) << ',' << w.critical;
            for (auto& k : r.topRules) { auto it = w.byRule.find(k); o << ',' << (it == w.byRule.end() ? 0 : it->second); }
            o << '\n';
        }
    } else {
        o << "instructor,sessions,trainees,passes,pass_rate,average_score,approved_by_chief\n";
        for (auto& i : r.instructors)
            o << csv(i.instructor) << ',' << i.sessions << ',' << i.trainees << ',' << i.passes << ','
              << fmt("%.3f", i.sessions ? static_cast<double>(i.passes) / i.sessions : 0.0) << ',' << fmt("%.1f", i.averageScore) << ',' << i.signedOff << '\n';
    }
    return static_cast<bool>(o);
}

std::vector<std::string> exportCourseCsvAll(const CourseReport& r, const std::string& prefix) {
    std::vector<std::string> out;
    for (const char* t : {"trainees", "lessons", "faults", "weekly", "instructors"}) {
        std::string p = prefix + "_" + t + ".csv";
        if (exportCourseCsv(r, t, p)) out.push_back(p);
    }
    return out;
}

// ------------------------------------------------------------------ text

std::string dashboardText(const TraineeDashboard& d) {
    std::ostringstream o;
    o << d.name << (d.active ? "" : "  [inactive]") << "\n";
    o << "  course " << (d.course.empty() ? "-" : d.course) << ", unit " << (d.unit.empty() ? "-" : d.unit) << ", level " << d.level << "\n";
    o << "  " << d.sessions << " sessions, " << d.passes << " passed (" << pct(d.passRate) << "), average " << fmt("%.1f", d.averageScore)
      << ", last five " << fmt("%.1f", d.recentAverage) << ", best " << fmt("%.1f", d.bestScore) << "\n";
    if (!d.trendWord.empty()) o << "  trend: " << d.trendWord << " (" << fmt("%+.1f", d.trend) << " points per session over the last " << std::min<std::size_t>(10, d.scores.size()) << ")\n";
    o << "  " << fmt("%.1f", d.hours) << " h and " << fmt("%.1f", d.km) << " km in the simulator";
    if (!d.firstDate.empty()) o << ", " << d.firstDate << " to " << d.lastDate;
    o << "\n";
    if (!d.syllabusTitle.empty())
        o << "  syllabus " << d.syllabusTitle << ": " << d.lessonsComplete << " of " << d.lessonsRequired << " required lessons complete ("
          << fmt("%.0f", d.syllabusPercent) << "%), now at " << d.currentLevel << (d.awaitingSignoff ? ", " + std::to_string(d.awaitingSignoff) + " awaiting sign-off" : "") << "\n";
    if (!d.faults.empty()) {
        o << "  most common faults:\n";
        for (std::size_t i = 0; i < d.faults.size() && i < 5; ++i)
            o << "    " << d.faults[i].label << ": " << d.faults[i].count << (d.faults[i].critical ? " (" + std::to_string(d.faults[i].critical) + " critical)" : "") << "\n";
    }
    if (!d.scores.empty()) {
        o << "  scores (oldest first):";
        std::size_t s0 = d.scores.size() > 12 ? d.scores.size() - 12 : 0;
        if (s0) o << " ...";
        for (std::size_t i = s0; i < d.scores.size(); ++i) o << " " << fmt("%.0f", d.scores[i].score) << (d.scores[i].passed ? "" : "x");
        o << "   (x = fail)\n";
    }
    for (auto& t : d.tests) o << "  driving test " << t.date << " " << t.title << ": " << t.summary << "\n";
    for (auto& f : d.flags) o << "  NEEDS ATTENTION: " << f << "\n";
    return o.str();
}

std::string courseReportText(const CourseReport& r) {
    std::ostringstream o;
    o << "Course report: " << r.filter.describe() << "\n";
    o << "  " << r.trainees << " trainees (" << r.activeTrainees << " active), " << r.sessions << " sessions, " << r.passes << " passed (" << pct(r.passRate)
      << "), average score " << fmt("%.1f", r.averageScore) << ", " << r.criticalErrors << " critical errors\n";
    o << "  " << fmt("%.1f", r.hours) << " h and " << fmt("%.1f", r.km) << " km driven; average syllabus progress " << fmt("%.0f", r.averageSyllabusPercent) << "%\n";
    o << "  levels:";
    for (auto& kv : r.levels) o << " " << kv.first << " " << kv.second;
    o << "\n\n";
    char b[256];
    std::snprintf(b, sizeof b, "  %-34s %-12s %5s %6s %6s %-10s %5s  %s\n", "Trainee", "Level", "Sess", "Pass", "Avg", "Trend", "Syll", "Attention");
    o << b;
    for (auto& p : r.people) {
        std::snprintf(b, sizeof b, "  %-34.34s %-12.12s %5d %6s %6.1f %-10s %4.0f%%  %s\n", p.name.c_str(), p.level.c_str(), p.sessions,
                      pct(p.passRate).c_str(), p.averageScore, p.trendWord.empty() ? "-" : p.trendWord.c_str(), p.syllabusPercent, joinFlags(p.flags).c_str());
        o << b;
    }
    if (!r.faults.empty()) {
        o << "\n  Most common faults:\n";
        for (std::size_t i = 0; i < r.faults.size() && i < 8; ++i) {
            std::snprintf(b, sizeof b, "    %-32.32s %4d  (%d critical, %d trainees, %.2f per session)\n", r.faults[i].label.c_str(), r.faults[i].count,
                          r.faults[i].critical, r.faults[i].trainees, r.sessions ? static_cast<double>(r.faults[i].count) / r.sessions : 0.0);
            o << b;
        }
    }
    if (!r.weeks.empty()) {
        o << "\n  Weekly trend (week starting, sessions, pass rate, average, faults per session):\n";
        for (auto& w : r.weeks) {
            std::snprintf(b, sizeof b, "    %s %4d %6s %6s %6.2f\n", w.weekStart.c_str(), w.sessions,
                          w.sessions ? pct(static_cast<double>(w.passes) / w.sessions).c_str() : "-", w.sessions ? fmt("%.1f", w.averageScore).c_str() : "-",
                          w.sessions ? static_cast<double>(w.faults) / w.sessions : 0.0);
            o << b;
        }
    }
    if (!r.tests.empty()) {
        o << "\n  Driving tests (candidates, attempts, passed, failed, abandoned, first-time passes):\n";
        for (auto& t : r.tests) {
            std::snprintf(b, sizeof b, "    %-32.32s %4d %4d %4d %4d %4d %4d\n", t.title.c_str(), t.candidates, t.attempts, t.passes, t.fails, t.abandoned, t.firstTimePasses);
            o << b;
        }
    }
    o << "\n  " << r.needingAttention() << " trainee(s) need attention.\n";
    return o.str();
}

// ------------------------------------------------------------------ PDF

namespace {
// Chart colours (light surface): one hue per measure, status colours only for pass / fail.
struct Rgb { double r, g, b; };
const Rgb kBlue{0.145, 0.490, 0.878}, kOrange{0.957, 0.447, 0.188}, kPass{0.0, 0.54, 0.09}, kFail{0.80, 0.18, 0.18};
const Rgb kInk{0.10, 0.10, 0.10}, kInk2{0.40, 0.40, 0.40};

void tiles(PdfDoc& d, const std::vector<std::pair<std::string, std::string>>& t) {
    double W = PdfWriter::kWidth - 2 * d.margin, gap = 6, h = 46;
    double tw = (W - gap * (t.size() - 1)) / t.size();
    d.need(h + 8);
    for (std::size_t i = 0; i < t.size(); ++i) {
        double x = d.margin + i * (tw + gap);
        d.w.box(x, d.y, tw, h, 0.95, 0.96, 0.98);
        d.w.text(x + 8, d.y + 22, 16, t[i].first, true, kInk.r, kInk.g, kInk.b);
        std::string lab = t[i].second;
        while (lab.size() > 3 && PdfWriter::textWidth(lab, 7.5) > tw - 4) lab.pop_back();
        d.w.text(x + 8, d.y + 37, 7.5, lab, false, kInk2.r, kInk2.g, kInk2.b);
    }
    d.y += h + 8;
}

// Line chart of values 0..vmax with optional reference line; labels under some points.
// marks: per point colour (empty = series colour).
void lineChart(PdfDoc& d, double x, double y, double w, double h, const std::string& title, const std::vector<double>& v,
               const std::vector<std::string>& xl, double vmax, double ref, const std::string& refLabel, const std::vector<int>& passFail = {}) {
    d.w.text(x, y + 9, 9, title, true, kInk.r, kInk.g, kInk.b);
    double px = x + 26, py = y + 16, pw = w - 32, ph = h - 32;
    for (int i = 0; i <= 4; ++i) {
        double gy = py + ph - ph * i / 4.0;
        d.w.line(px, gy, px + pw, gy, 0.3, 0.86);
        d.w.text(x, gy + 3, 7, fmt("%.0f", vmax * i / 4.0), false, kInk2.r, kInk2.g, kInk2.b);
    }
    if (v.empty()) { d.w.text(px + 8, py + ph / 2, 8, "No sessions in this period", false, kInk2.r, kInk2.g, kInk2.b); return; }
    auto X = [&](std::size_t i) { return v.size() == 1 ? px + pw / 2 : px + pw * i / static_cast<double>(v.size() - 1); };
    auto Y = [&](double val) { return py + ph - ph * std::clamp(val / vmax, 0.0, 1.0); };
    if (ref > 0) {   // dashed reference line
        for (double sx = px; sx < px + pw; sx += 6) d.w.line(sx, Y(ref), std::min(sx + 3, px + pw), Y(ref), 0.6, 0.45);
        d.w.text(px + pw - PdfWriter::textWidth(refLabel, 7) - 2, Y(ref) + 9, 7, refLabel, false, kInk2.r, kInk2.g, kInk2.b);
    }
    for (std::size_t i = 1; i < v.size(); ++i)
        if (v[i - 1] >= 0 && v[i] >= 0) d.w.line(X(i - 1), Y(v[i - 1]), X(i), Y(v[i]), 1.6, kBlue.r, kBlue.g, kBlue.b);
    for (std::size_t i = 0; i < v.size(); ++i) {
        if (v[i] < 0) continue;   // no data (empty week)
        Rgb c = passFail.empty() ? kBlue : passFail[i] ? kPass : kFail;
        d.w.box(X(i) - 2.5, Y(v[i]) - 2.5, 5, 5, c.r, c.g, c.b);
    }
    std::size_t step = std::max<std::size_t>(1, (xl.size() + 5) / 6);
    for (std::size_t i = 0; i < xl.size(); i += step)
        d.w.text(X(i) - PdfWriter::textWidth(xl[i], 6.5) / 2, py + ph + 10, 6.5, xl[i], false, kInk2.r, kInk2.g, kInk2.b);
}

void barChart(PdfDoc& d, double x, double y, double w, double h, const std::string& title, const std::vector<double>& v,
              const std::vector<std::string>& xl, const std::string& unit) {
    d.w.text(x, y + 9, 9, title, true, kInk.r, kInk.g, kInk.b);
    double px = x + 26, py = y + 16, pw = w - 32, ph = h - 32;
    double vmax = 0; for (double a : v) vmax = std::max(vmax, a);
    double nice = vmax <= 1 ? 1 : vmax <= 2 ? 2 : vmax <= 5 ? 5 : vmax <= 10 ? 10 : std::ceil(vmax / 10) * 10;
    for (int i = 0; i <= 4; ++i) {
        double gy = py + ph - ph * i / 4.0;
        d.w.line(px, gy, px + pw, gy, 0.3, 0.86);
        d.w.text(x, gy + 3, 7, fmt(nice < 4 ? "%.1f" : "%.0f", nice * i / 4.0), false, kInk2.r, kInk2.g, kInk2.b);
    }
    if (v.empty()) return;
    double bw = pw / v.size(), gap = std::min(4.0, bw * 0.25);
    for (std::size_t i = 0; i < v.size(); ++i) {
        double bh = ph * v[i] / nice;
        if (bh > 0) d.w.box(px + i * bw + gap / 2, py + ph - bh, bw - gap, bh, kOrange.r, kOrange.g, kOrange.b);
    }
    std::size_t step = std::max<std::size_t>(1, (xl.size() + 5) / 6);
    for (std::size_t i = 0; i < xl.size(); i += step)
        d.w.text(px + i * bw + bw / 2 - PdfWriter::textWidth(xl[i], 6.5) / 2, py + ph + 10, 6.5, xl[i], false, kInk2.r, kInk2.g, kInk2.b);
    d.w.text(px + pw - PdfWriter::textWidth(unit, 7), y + 9, 7, unit, false, kInk2.r, kInk2.g, kInk2.b);
}

// Horizontal bars: most common faults, count printed at the end of each bar.
void faultBars(PdfDoc& d, const std::vector<FaultCount>& f, std::size_t maxRows) {
    std::size_t n = std::min(maxRows, f.size());
    if (!n) { d.para("No faults recorded in this period.", 9); return; }
    double W = PdfWriter::kWidth - 2 * d.margin, labelW = 170, rh = 15, maxV = f[0].count;
    d.need(rh * n + 6);
    for (std::size_t i = 0; i < n; ++i) {
        double bw = (W - labelW - 70) * f[i].count / maxV;
        d.w.text(d.margin, d.y + 10, 8, f[i].label, false, kInk.r, kInk.g, kInk.b);
        d.w.box(d.margin + labelW, d.y + 2, std::max(1.0, bw), rh - 5, kOrange.r, kOrange.g, kOrange.b);
        std::string lab = std::to_string(f[i].count) + (f[i].critical ? "  (" + std::to_string(f[i].critical) + " critical)" : "");
        d.w.text(d.margin + labelW + bw + 4, d.y + 10, 7.5, lab, false, kInk2.r, kInk2.g, kInk2.b);
        d.y += rh;
    }
    d.y += 6;
}

std::string shortDate(const std::string& ymd) { return ymd.size() >= 10 ? ymd.substr(8, 2) + "/" + ymd.substr(5, 2) : ymd; }

void signatures(PdfDoc& d, const char* a, const char* b, const char* c) {
    d.need(90); d.y += 50;
    double cw = (PdfWriter::kWidth - 2 * d.margin) / 3;
    const char* sig[] = {a, b, c};
    for (int i = 0; i < 3; ++i) {
        d.w.line(d.margin + i * cw, d.y, d.margin + i * cw + cw - 20, d.y, 0.6);
        d.w.text(d.margin + i * cw, d.y + 11, 8, sig[i]);
    }
    d.y += 24;
    d.para(kDisclaimer, 7.5, false, 0.4, 0.4, 0.4);
}

void titleBlock(PdfDoc& d, const std::string& sub) {
    d.start();
    d.w.text(d.margin, d.y + 16, 16, "Indigenous Driving Simulator", true, 0.12, 0.16, 0.35);
    d.y += 22;
    d.w.text(d.margin, d.y + 12, 12, sub, false, 0.2, 0.2, 0.2);
    d.y += 20;
}
}  // namespace

bool exportCoursePdf(const CourseReport& r, const std::string& path) {
    PdfDoc d;
    d.footer = "IDS course report  |  " + r.filter.describe() + "  |  generated " + r.generatedAt;
    titleBlock(d, "Course report: " + (r.filter.course.empty() ? std::string("all courses") : r.filter.course));
    d.para(r.filter.describe() + ".  Generated " + r.generatedAt + (r.generatedBy.empty() ? "" : " by " + r.generatedBy) + ".", 9, false, 0.3, 0.3, 0.3);
    d.y += 4;
    tiles(d, {{std::to_string(r.trainees), "trainees, " + std::to_string(r.activeTrainees) + " active"},
              {std::to_string(r.sessions), "assessed sessions"},
              {pct(r.passRate), "sessions passed"},
              {fmt("%.1f", r.averageScore), "average score"},
              {std::to_string(r.criticalErrors), "critical errors"},
              {fmt("%.0f", r.averageSyllabusPercent) + "%", "syllabus done (avg)"}});
    std::string lv;
    for (auto& kv : r.levels) lv += (lv.empty() ? "" : ", ") + kv.first + " " + std::to_string(kv.second);
    d.para("Trainees by level: " + (lv.empty() ? std::string("none") : lv) + ".  Simulator time " + fmt("%.1f", r.hours) + " h, distance " + fmt("%.0f", r.km) +
           " km.  " + std::to_string(r.needingAttention()) + " trainee(s) need attention (listed below).", 9);

    if (!r.weeks.empty()) {
        d.heading("Weekly trend");
        std::vector<double> avg, pr, fps; std::vector<std::string> xl;
        for (auto& w : r.weeks) {
            avg.push_back(w.sessions ? w.averageScore : -1);
            pr.push_back(w.sessions ? 100.0 * w.passes / w.sessions : -1);
            fps.push_back(w.sessions ? static_cast<double>(w.faults) / w.sessions : 0);
            xl.push_back(shortDate(w.weekStart));
        }
        double W = PdfWriter::kWidth - 2 * d.margin, cw = (W - 20) / 3, ch = 150;
        d.need(ch + 6);
        lineChart(d, d.margin, d.y, cw, ch, "Average score", avg, xl, 100, 70, "pass mark 70");
        lineChart(d, d.margin + cw + 10, d.y, cw, ch, "Sessions passed (%)", pr, xl, 100, 0, "");
        barChart(d, d.margin + 2 * (cw + 10), d.y, cw, ch, "Faults per session", fps, xl, "");
        d.y += ch + 2;
        d.para("Weeks start on Monday (dd/mm). A gap in a line is a week with no sessions.", 7.5, false, 0.4, 0.4, 0.4);
    }

    d.heading("Most common faults");
    faultBars(d, r.faults, 10);

    d.heading("Trainees");
    std::vector<std::vector<std::string>> rows;
    for (auto& p : r.people)
        rows.push_back({p.name, p.level, std::to_string(p.sessions), pct(p.passRate), fmt("%.1f", p.averageScore), p.trendWord.empty() ? "-" : p.trendWord,
                        fmt("%.0f%%", p.syllabusPercent), p.faults.empty() ? "-" : p.faults[0].label, p.lastDate.empty() ? "-" : p.lastDate,
                        p.flags.empty() ? "OK" : "FLAGGED"});
    d.table({0.24, 0.08, 0.05, 0.06, 0.05, 0.10, 0.05, 0.17, 0.10, 0.10}, {"Trainee", "Level", "Sess", "Pass", "Avg", "Trend", "Syll", "Top fault", "Last date", "Status"}, rows, 9);
    d.para("Pass = sessions passed. Syll = required syllabus lessons complete. Status FLAGGED is explained under Trainees needing attention.", 7.5, false, 0.4, 0.4, 0.4);

    if (r.needingAttention()) {
        d.heading("Trainees needing attention");
        for (auto& p : r.people) if (!p.flags.empty()) d.para(p.name + ": " + joinFlags(p.flags) + ".", 9);
    }

    if (!r.tests.empty()) {
        d.heading("Driving tests");
        rows.clear();
        for (auto& t : r.tests) {
            int decided = t.passes + t.fails;
            rows.push_back({t.title, std::to_string(t.candidates), std::to_string(t.attempts), std::to_string(t.passes), std::to_string(t.fails),
                            std::to_string(t.abandoned), decided ? pct(static_cast<double>(t.passes) / decided) : std::string("-"), std::to_string(t.firstTimePasses)});
        }
        d.table({0.34, 0.1, 0.09, 0.08, 0.08, 0.1, 0.1, 0.11}, {"Test", "Candidates", "Attempts", "Passed", "Failed", "Abandoned", "Pass rate", "1st time"}, rows);
        d.para("Pass rate counts decided attempts only (abandoned and unfinished attempts are left out).", 7.5, false, 0.4, 0.4, 0.4);
    }

    d.heading("Lessons");
    rows.clear();
    for (auto& l : r.lessons)
        rows.push_back({l.title, l.level, std::to_string(l.attempts), pct(l.attempts ? static_cast<double>(l.passes) / l.attempts : 0), fmt("%.1f", l.averageScore),
                        std::to_string(l.traineesPassed) + " of " + std::to_string(l.trainees), std::to_string(l.firstTimePasses),
                        l.traineesPassed ? fmt("%.1f", l.attemptsToPass) : std::string("-")});
    d.table({0.34, 0.12, 0.08, 0.08, 0.08, 0.13, 0.09, 0.08}, {"Lesson", "Level", "Tries", "Passed", "Avg", "Passed by", "1st time", "To pass"}, rows);

    if (!r.faults.empty()) {
        d.heading("Faults in detail");
        rows.clear();
        for (auto& f : r.faults)
            rows.push_back({f.label, std::to_string(f.count), std::to_string(f.critical), fmt("%.1f", f.penalty), std::to_string(f.sessions), std::to_string(f.trainees),
                            fmt("%.2f", r.sessions ? static_cast<double>(f.count) / r.sessions : 0.0)});
        d.table({0.34, 0.1, 0.1, 0.12, 0.11, 0.11, 0.12}, {"Fault", "Count", "Critical", "Points lost", "Sessions", "Trainees", "Per session"}, rows);
    }

    if (!r.instructors.empty()) {
        d.heading("Instructors");
        rows.clear();
        for (auto& i : r.instructors)
            rows.push_back({i.instructor, std::to_string(i.sessions), std::to_string(i.trainees), pct(i.sessions ? static_cast<double>(i.passes) / i.sessions : 0),
                            fmt("%.1f", i.averageScore), std::to_string(i.signedOff)});
        d.table({0.36, 0.12, 0.12, 0.12, 0.12, 0.16}, {"Instructor", "Sessions", "Trainees", "Passed", "Avg score", "Approved by chief"}, rows);
    }
    signatures(d, "Prepared by (chief instructor)", "Date", "Approved by");
    return d.w.save(path);
}

bool exportDashboardPdf(const RecordsDb& db, const TraineeDashboard& td, const std::string& path) {
    PdfDoc d;
    d.footer = "IDS trainee progress " + td.traineeId + "  |  generated " + RecordsDb::nowLocal();
    titleBlock(d, "Trainee progress: " + td.name);
    d.para("Course " + (td.course.empty() ? std::string("-") : td.course) + ", unit " + (td.unit.empty() ? std::string("-") : td.unit) + ", training level " + td.level +
           (td.firstDate.empty() ? std::string(".") : ".  Sessions from " + td.firstDate + " to " + td.lastDate + "."), 9, false, 0.3, 0.3, 0.3);
    d.y += 4;
    tiles(d, {{std::to_string(td.sessions), "assessed sessions"},
              {pct(td.passRate), "sessions passed"},
              {fmt("%.1f", td.averageScore), "average score"},
              {fmt("%.1f", td.recentAverage), "average, last 5"},
              {td.trendWord.empty() ? "-" : fmt("%+.1f", td.trend), td.trendWord.empty() ? "trend (needs 3 sessions)" : "trend: " + td.trendWord},
              {fmt("%.0f", td.syllabusPercent) + "%", "syllabus complete"}});
    if (!td.syllabusTitle.empty())
        d.para("Syllabus " + td.syllabusTitle + ": " + std::to_string(td.lessonsComplete) + " of " + std::to_string(td.lessonsRequired) +
               " required lessons complete, now at " + td.currentLevel + (td.awaitingSignoff ? ", " + std::to_string(td.awaitingSignoff) + " lesson(s) awaiting sign-off" : "") + ".", 9);
    if (!td.flags.empty()) d.para("Needs attention: " + joinFlags(td.flags) + ".", 9.5, true, kFail.r, kFail.g, kFail.b);

    d.heading("Scores over time");
    std::vector<double> v; std::vector<std::string> xl; std::vector<int> pf;
    for (auto& s : td.scores) { v.push_back(s.score); xl.push_back(shortDate(s.date)); pf.push_back(s.passed); }
    double W = PdfWriter::kWidth - 2 * d.margin;
    d.need(176);
    double pm = td.scores.empty() ? 70 : td.scores.back().passMark;
    lineChart(d, d.margin, d.y, W, 170, "Score per session (green = pass, red = fail)", v, xl, 100, pm, "pass mark " + fmt("%.0f", pm), pf);
    d.y += 172;

    d.heading("Most common faults");
    faultBars(d, td.faults, 8);

    d.heading("Lesson progress");
    std::vector<std::vector<std::string>> rows;
    for (auto& p : db.progress(td.traineeId))
        rows.push_back({p.title.empty() ? p.lesson : p.title, p.level, std::to_string(p.attempts), std::to_string(p.passes), fmt("%.1f", p.bestScore),
                        fmt("%.1f", p.lastScore), p.passes ? "PASSED" : "NOT YET PASSED"});
    d.table({0.38, 0.11, 0.08, 0.07, 0.08, 0.1, 0.18}, {"Lesson", "Level", "Tries", "Passes", "Best", "Latest", "Status"}, rows, 6);
    if (!td.tests.empty()) {
        d.heading("Driving tests");
        rows.clear();
        for (auto& t : td.tests)
            rows.push_back({t.date, t.title, t.status == "passed" ? "PASS" : t.status == "failed" ? "FAIL" : t.status == "abandoned" ? "abandoned" : "in progress", t.summary});
        d.table({0.12, 0.3, 0.12, 0.46}, {"Date", "Test", "Result", "Detail"}, rows, 2);
    }
    signatures(d, "Instructor signature / date", "Trainee signature / date", "Chief instructor");
    return d.w.save(path);
}

}  // namespace ids
