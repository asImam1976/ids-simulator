#include "ids/drivetest.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <map>
#include <stdexcept>
#include "ids/records.h"

namespace fs = std::filesystem;

namespace ids {

// ------------------------------------------------------------------ definitions

TestCriteria TestCriteria::fromJson(const Json& j, const TestCriteria& d) {
    TestCriteria c = d;
    if (!j.isObject()) return c;
    c.minPartScore = j.get("min_part_score", d.minPartScore);
    c.minAverageScore = j.get("min_average_score", d.minAverageScore);
    c.maxCritical = std::max(0, static_cast<int>(j.get("max_critical_errors", static_cast<double>(d.maxCritical))));
    c.maxSerious = std::max(0, static_cast<int>(j.get("max_serious_faults", static_cast<double>(d.maxSerious))));
    c.maxMinor = std::max(0, static_cast<int>(j.get("max_minor_faults", static_cast<double>(d.maxMinor))));
    c.seriousPenalty = std::max(0.01, j.get("serious_penalty", d.seriousPenalty));
    c.stopOnFail = j.getBool("stop_on_fail", d.stopOnFail);
    c.retestWaitDays = std::max(0, static_cast<int>(j.get("retest_wait_days", static_cast<double>(d.retestWaitDays))));
    c.maxAttempts = std::max(0, static_cast<int>(j.get("max_attempts", static_cast<double>(d.maxAttempts))));
    c.independentExaminer = j.getBool("independent_examiner", d.independentExaminer);
    return c;
}

Json TestCriteria::toJson() const {
    Json j = Json::object();
    j["min_part_score"] = minPartScore; j["min_average_score"] = minAverageScore;
    j["max_critical_errors"] = maxCritical; j["max_serious_faults"] = maxSerious; j["max_minor_faults"] = maxMinor;
    j["serious_penalty"] = seriousPenalty; j["stop_on_fail"] = stopOnFail;
    j["retest_wait_days"] = retestWaitDays; j["max_attempts"] = maxAttempts; j["independent_examiner"] = independentExaminer;
    return j;
}

static bool validLessonId(const std::string& id) {
    return !id.empty() && std::all_of(id.begin(), id.end(), [](char ch) { return std::isalnum(static_cast<unsigned char>(ch)) || ch == '_' || ch == '-'; });
}

TestDefinition TestDefinition::fromJson(const Json& j) {
    TestDefinition d;
    if (j.has("format") && j.get("format", "") != "ids-test-1") throw std::runtime_error("not an ids-test-1 file");
    d.id = j.get("id", "");
    if (d.id.empty()) throw std::runtime_error("test has no id");
    if (!validLessonId(d.id)) throw std::runtime_error("test id " + d.id + " may only use letters, digits, '_' and '-'");
    d.title = j.get("title", d.id.c_str()); d.description = j.get("description", "");
    d.syllabus = j.get("syllabus", ""); d.level = j.get("level", "");
    d.requiredForSignoff = j.getBool("required_for_signoff", false);
    d.criteriaStatus = j.get("criteria_status", "");
    d.criteriaSource = j.get("criteria_source", "");
    d.criteria = TestCriteria::fromJson(j["criteria"], TestCriteria());
    for (auto& p : j["parts"].items()) {
        TestPart tp;
        if (p.isString()) tp.lesson = p.str();
        else { tp.lesson = p.get("lesson", ""); tp.title = p.get("title", ""); tp.minScore = p.get("min_score", -1.0); }
        if (!validLessonId(tp.lesson)) throw std::runtime_error("test " + d.id + ": a part has no valid lesson id");
        d.parts.push_back(tp);
    }
    if (d.parts.empty()) throw std::runtime_error("test " + d.id + " has no parts");
    if (d.requiredForSignoff && d.level.empty()) throw std::runtime_error("test " + d.id + ": required_for_signoff needs a level");
    return d;
}

TestDefinition TestDefinition::loadFile(const std::string& path) {
    TestDefinition d = fromJson(Json::loadFile(path));
    d.file = path;
    return d;
}

std::vector<TestDefinition> TestDefinition::loadFolder(const std::string& dir, std::vector<std::string>* problems) {
    std::vector<TestDefinition> out;
    std::error_code ec;
    std::vector<fs::path> files;
    for (auto& e : fs::directory_iterator(dir, ec)) if (e.path().extension() == ".json") files.push_back(e.path());
    std::sort(files.begin(), files.end());
    std::map<std::string, int> seen;
    for (auto& f : files) {
        try {
            TestDefinition d = loadFile(f.string());
            if (seen.count(d.id)) { if (problems) problems->push_back(f.string() + ": test id " + d.id + " is used twice"); continue; }
            seen[d.id] = 1;
            out.push_back(d);
        } catch (const std::exception& ex) {
            if (problems) problems->push_back(f.string() + ": " + ex.what());
        }
    }
    return out;
}

// ------------------------------------------------------------------ attempts

Json TestAttempt::toJson() const {
    Json j = Json::object();
    j["format"] = "ids-test-attempt-1";
    j["id"] = id; j["test"] = testId; j["test_title"] = testTitle; j["trainee_id"] = traineeId;
    j["examiner"] = examiner; j["examiner_id"] = examinerId; j["station"] = station;
    j["started_at"] = startedAt; j["finished_at"] = finishedAt; j["status"] = status;
    Json s = Json::array(); for (auto& x : sessions) s.push(x);
    j["sessions"] = s;
    j["result"] = result; j["abandon_reason"] = abandonReason;
    return j;
}

TestAttempt TestAttempt::fromJson(const Json& j) {
    TestAttempt a;
    a.id = j.get("id", ""); a.testId = j.get("test", ""); a.testTitle = j.get("test_title", ""); a.traineeId = j.get("trainee_id", "");
    a.examiner = j.get("examiner", ""); a.examinerId = j.get("examiner_id", ""); a.station = j.get("station", "");
    a.startedAt = j.get("started_at", ""); a.finishedAt = j.get("finished_at", ""); a.status = j.get("status", "in_progress");
    for (auto& s : j["sessions"].items()) a.sessions.push_back(s.str());
    if (j["result"].isObject()) a.result = j["result"];
    a.abandonReason = j.get("abandon_reason", "");
    return a;
}

// ------------------------------------------------------------------ grading

void classifyFaults(const SessionRecord& s, const TestCriteria& c, int* critical, int* serious, int* minor) {
    int cr = 0, se = 0, mi = 0;
    for (auto& e : s.events.items()) {
        if (e.getBool("critical", false)) { ++cr; continue; }
        double pen = e.get("penalty", 0.0);
        if (pen <= 0) continue;
        if (pen >= c.seriousPenalty) ++se; else ++mi;
    }
    // a record saved without its event list still carries its counts
    if (s.events.size() == 0) cr = s.criticalErrors;
    if (critical) *critical = cr;
    if (serious) *serious = se;
    if (minor) *minor = mi;
}

static std::string num0(double v) { char b[32]; std::snprintf(b, sizeof b, "%.0f", v); return b; }
static std::string plural(int n, const char* one, const char* many) { return std::to_string(n) + " " + (n == 1 ? one : many); }

TestResult gradeTest(const TestDefinition& def, const std::vector<std::string>& sessionIds,
                     const std::vector<const SessionRecord*>& sessions) {
    TestResult r;
    const TestCriteria& c = def.criteria;
    double scoreSum = 0; int scored = 0;
    bool partFailed = false;
    r.nextPart = static_cast<int>(def.parts.size());
    for (std::size_t i = 0; i < def.parts.size(); ++i) {
        const TestPart& p = def.parts[i];
        TestPartResult pr;
        pr.lesson = p.lesson; pr.title = p.title.empty() ? p.lesson : p.title;
        const SessionRecord* s = nullptr;
        if (i < sessionIds.size())
            for (auto* x : sessions) if (x && x->id == sessionIds[i]) { s = x; break; }
        if (!s) {
            if (r.nextPart == static_cast<int>(def.parts.size())) r.nextPart = static_cast<int>(i);
            r.parts.push_back(pr);
            continue;
        }
        pr.sessionId = s->id; pr.driven = true; pr.finished = s->finished; pr.score = s->score;
        if (pr.title == p.lesson && !s->lessonTitle.empty()) pr.title = s->lessonTitle;
        pr.required = p.minScore >= 0 ? p.minScore : (c.minPartScore >= 0 ? c.minPartScore : s->passMark);
        classifyFaults(*s, c, &pr.critical, &pr.serious, &pr.minor);
        if (s->lesson != p.lesson) pr.reasons.push_back("wrong lesson driven (" + s->lesson + ")");
        if (!s->finished) pr.reasons.push_back("not completed" + (s->finishReason.empty() ? std::string() : " (" + s->finishReason + ")"));
        if (pr.score + 1e-9 < pr.required) pr.reasons.push_back("score " + num0(pr.score) + " below " + num0(pr.required));
        if (pr.critical > c.maxCritical) pr.reasons.push_back(plural(pr.critical, "critical error", "critical errors"));
        pr.passed = pr.reasons.empty();
        if (!pr.passed) partFailed = true;
        r.critical += pr.critical; r.serious += pr.serious; r.minor += pr.minor;
        scoreSum += pr.score; ++scored;
        r.parts.push_back(pr);
    }
    r.averageScore = scored ? scoreSum / scored : 0;
    for (auto& pr : r.parts)
        if (pr.driven && !pr.passed) for (auto& why : pr.reasons) r.reasons.push_back(pr.title + ": " + why);
    if (r.critical > c.maxCritical && c.maxCritical > 0)   // with 0 allowed each part already says so
        r.reasons.push_back(plural(r.critical, "critical error", "critical errors") + " in total (max " + std::to_string(c.maxCritical) + ")");
    if (r.serious > c.maxSerious)
        r.reasons.push_back(plural(r.serious, "serious fault", "serious faults") + " (max " + std::to_string(c.maxSerious) + ")");
    if (r.minor > c.maxMinor)
        r.reasons.push_back(plural(r.minor, "minor fault", "minor faults") + " (max " + std::to_string(c.maxMinor) + ")");
    bool allDriven = r.nextPart >= static_cast<int>(def.parts.size());
    if (allDriven && c.minAverageScore >= 0 && r.averageScore + 1e-9 < c.minAverageScore)
        r.reasons.push_back("average score " + num0(r.averageScore) + " below " + num0(c.minAverageScore));
    // Fault totals only grow, so once a limit is passed the test cannot be passed any more.
    bool failedAlready = partFailed || !r.reasons.empty();
    if (allDriven) { r.decided = true; r.passed = !failedAlready; }
    else if (failedAlready && c.stopOnFail) { r.decided = true; r.passed = false; }
    if (r.passed) r.reasons.clear();
    return r;
}

std::string TestResult::summary() const {
    if (decided && passed) return "PASS";
    if (decided) return "FAIL: " + (reasons.empty() ? std::string("criteria not met") : reasons.front()) +
                        (reasons.size() > 1 ? " (+" + std::to_string(reasons.size() - 1) + " more)" : "");
    std::string s = "in progress: part " + std::to_string(nextPart + 1) + " of " + std::to_string(parts.size());
    if (!reasons.empty()) s += " (will fail: " + reasons.front() + ")";
    return s;
}

Json TestResult::toJson() const {
    Json j = Json::object();
    j["decided"] = decided; j["passed"] = passed; j["next_part"] = nextPart;
    j["critical"] = critical; j["serious"] = serious; j["minor"] = minor;
    j["average_score"] = std::round(averageScore * 10) / 10;
    j["summary"] = summary();
    Json rs = Json::array(); for (auto& x : reasons) rs.push(x);
    j["reasons"] = rs;
    Json ps = Json::array();
    for (auto& p : parts) {
        Json pj = Json::object();
        pj["lesson"] = p.lesson; pj["title"] = p.title; pj["session"] = p.sessionId;
        pj["driven"] = p.driven; pj["finished"] = p.finished; pj["passed"] = p.passed;
        pj["score"] = p.score; pj["required"] = p.required;
        pj["critical"] = p.critical; pj["serious"] = p.serious; pj["minor"] = p.minor;
        Json pr = Json::array(); for (auto& x : p.reasons) pr.push(x);
        pj["reasons"] = pr;
        ps.push(pj);
    }
    j["parts"] = ps;
    return j;
}

// ------------------------------------------------------------------ eligibility

static bool parseDate(const std::string& s, std::tm* out) {
    if (s.size() < 10) return false;
    int y = std::atoi(s.substr(0, 4).c_str()), m = std::atoi(s.substr(5, 2).c_str()), d = std::atoi(s.substr(8, 2).c_str());
    if (y < 1970 || m < 1 || m > 12 || d < 1 || d > 31) return false;
    *out = std::tm{}; out->tm_year = y - 1900; out->tm_mon = m - 1; out->tm_mday = d; out->tm_hour = 12;
    return true;
}

int daysBetween(const std::string& a, const std::string& b) {
    std::tm ta, tb;
    if (!parseDate(a, &ta) || !parseDate(b, &tb)) return 0;
    // civil-day count without time zones (days_from_civil)
    auto days = [](const std::tm& t) {
        long y = t.tm_year + 1900, m = t.tm_mon + 1, d = t.tm_mday;
        y -= m <= 2;
        long era = (y >= 0 ? y : y - 399) / 400;
        long yoe = y - era * 400;
        long doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
        long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
        return era * 146097 + doe - 719468;
    };
    return static_cast<int>(days(tb) - days(ta));
}

bool testEligible(const TestDefinition& def, const Trainee& t, const TraineeProgress& progress,
                  const std::vector<const TestAttempt*>& attempts, const std::string& today, std::string* why) {
    auto no = [&](const std::string& w) { if (why) *why = w; return false; };
    if (!t.active) return no("trainee is inactive");
    if (!def.syllabus.empty() && !progress.syllabus.empty() && progress.syllabus != def.syllabus)
        return no("this test belongs to syllabus " + def.syllabus + "; the trainee follows " + progress.syllabus);
    if (!def.level.empty()) {
        const LevelStatus* L = nullptr;
        for (auto& l : progress.levels) if (l.id == def.level) L = &l;
        if (!L) return no("level " + def.level + " is not in the trainee's syllabus");
        if (!L->credited) {
            if (!L->unlocked) return no("level " + L->title + " is not open to the trainee yet");
            if (!L->lessonsComplete) {
                int left = 0;
                for (auto& ls : L->lessons) if (!ls.optional && ls.state != LessonState::Complete) ++left;
                return no("finish the " + L->title + " lessons first (" + plural(left, "lesson", "lessons") + " left)");
            }
        }
    }
    int taken = 0;
    const TestAttempt* lastFail = nullptr;
    for (auto* a : attempts) {
        if (!a || a->testId != def.id || a->traineeId != t.id) continue;
        if (a->open()) return no("an attempt is already in progress (" + a->id + ")");
        if (a->status == "passed") return no("already passed on " + a->finishedAt.substr(0, 10));
        if (a->status == "failed") {
            ++taken;
            if (!lastFail || a->finishedAt > lastFail->finishedAt) lastFail = a;
        }
    }
    if (def.criteria.maxAttempts > 0 && taken >= def.criteria.maxAttempts)
        return no("all " + std::to_string(def.criteria.maxAttempts) + " attempts used");
    if (lastFail && def.criteria.retestWaitDays > 0) {
        int d = daysBetween(lastFail->finishedAt, today);
        if (d < def.criteria.retestWaitDays)
            return no("failed on " + lastFail->finishedAt.substr(0, 10) + ": next attempt allowed after " +
                      plural(def.criteria.retestWaitDays, "day", "days") + " (" + plural(def.criteria.retestWaitDays - d, "day", "days") + " to go)");
    }
    if (why) why->clear();
    return true;
}

}  // namespace ids
