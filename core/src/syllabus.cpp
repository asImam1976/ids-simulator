#include "ids/syllabus.h"
#include <algorithm>
#include <filesystem>
#include <map>
#include <stdexcept>
#include "ids/records.h"

namespace fs = std::filesystem;

namespace ids {

PassRule PassRule::fromJson(const Json& j, const PassRule& d) {
    PassRule r = d;
    if (!j.isObject()) return r;
    r.minScore = j.get("min_score", d.minScore);
    r.passesRequired = std::max(1, static_cast<int>(j.get("passes_required", static_cast<double>(d.passesRequired))));
    r.consecutive = j.getBool("consecutive", d.consecutive);
    r.maxCritical = std::max(0, static_cast<int>(j.get("max_critical_errors", static_cast<double>(d.maxCritical))));
    r.requireSignoff = j.getBool("require_signoff", d.requireSignoff);
    r.requireVerified = j.getBool("require_verified_replay", d.requireVerified);
    return r;
}

Json PassRule::toJson() const {
    Json j = Json::object();
    j["min_score"] = minScore; j["passes_required"] = passesRequired; j["consecutive"] = consecutive;
    j["max_critical_errors"] = maxCritical; j["require_signoff"] = requireSignoff; j["require_verified_replay"] = requireVerified;
    return j;
}

Syllabus Syllabus::fromJson(const Json& j) {
    Syllabus s;
    s.id = j.get("id", ""); s.title = j.get("title", s.id.c_str()); s.description = j.get("description", "");
    s.isDefault = j.getBool("default", false);
    if (s.id.empty()) throw std::runtime_error("syllabus has no id");
    PassRule defaults = PassRule::fromJson(j["pass_criteria"], PassRule());
    std::map<std::string, int> seen;
    for (auto& lv : j["levels"].items()) {
        SyllabusLevel L;
        L.id = lv.get("id", ""); L.title = lv.get("title", L.id.c_str());
        if (L.id.empty()) throw std::runtime_error("syllabus " + s.id + ": a level has no id");
        L.requireSignoff = lv.getBool("require_signoff", true);
        PassRule levelDefaults = PassRule::fromJson(lv["pass_criteria"], defaults);
        for (auto& le : lv["lessons"].items()) {
            SyllabusLesson sl;
            if (le.isString()) sl.lesson = le.str();
            else {
                sl.lesson = le.get("lesson", ""); sl.title = le.get("title", ""); sl.optional = le.getBool("optional", false);
                for (auto& r : le["requires"].items()) sl.prereqs.push_back(r.str());
            }
            sl.rule = PassRule::fromJson(le.isObject() ? le["pass_criteria"] : Json(), levelDefaults);
            if (sl.lesson.empty()) throw std::runtime_error("syllabus " + s.id + ": a lesson in level " + L.id + " has no id");
            if (seen.count(sl.lesson)) throw std::runtime_error("syllabus " + s.id + ": lesson " + sl.lesson + " is listed twice");
            seen[sl.lesson] = 1;
            L.lessons.push_back(sl);
        }
        s.levels.push_back(L);
    }
    if (s.levels.empty()) throw std::runtime_error("syllabus " + s.id + " has no levels");
    for (auto& L : s.levels)
        for (auto& sl : L.lessons)
            for (auto& r : sl.prereqs)
                if (!seen.count(r)) throw std::runtime_error("syllabus " + s.id + ": " + sl.lesson + " requires " + r + ", which is not in the syllabus");
    return s;
}

Syllabus Syllabus::loadFile(const std::string& path) {
    Syllabus s = fromJson(Json::loadFile(path));
    s.file = path;
    return s;
}

std::vector<Syllabus> Syllabus::loadFolder(const std::string& dir, std::vector<std::string>* problems) {
    std::vector<Syllabus> out;
    std::error_code ec;
    std::vector<fs::path> files;
    for (auto& e : fs::directory_iterator(dir, ec)) if (e.path().extension() == ".json") files.push_back(e.path());
    std::sort(files.begin(), files.end());
    for (auto& f : files) {
        try { out.push_back(loadFile(f.string())); }
        catch (const std::exception& ex) { if (problems) problems->push_back(f.filename().string() + ": " + ex.what()); }
    }
    return out;
}

const SyllabusLesson* Syllabus::findLesson(const std::string& lesson, int* levelIdx) const {
    for (std::size_t i = 0; i < levels.size(); ++i)
        for (auto& l : levels[i].lessons)
            if (l.lesson == lesson) { if (levelIdx) *levelIdx = static_cast<int>(i); return &l; }
    return nullptr;
}

int Syllabus::levelIndex(const std::string& levelId) const {
    for (std::size_t i = 0; i < levels.size(); ++i) if (levels[i].id == levelId) return static_cast<int>(i);
    return -1;
}

const char* lessonStateName(LessonState s) {
    switch (s) {
        case LessonState::Locked: return "locked";
        case LessonState::Available: return "available";
        case LessonState::InProgress: return "in progress";
        case LessonState::AwaitingSignoff: return "awaiting sign-off";
        case LessonState::Complete: return "complete";
    }
    return "";
}

const LessonStatus* TraineeProgress::find(const std::string& lesson) const {
    for (auto& L : levels) for (auto& l : L.lessons) if (l.lesson == lesson) return &l;
    return nullptr;
}

bool TraineeProgress::mayLoad(const std::string& lesson, std::string* why) const {
    const LessonStatus* s = find(lesson);
    if (!s) { if (why) *why = "not in the syllabus (free practice)"; return true; }
    if (s->state == LessonState::Locked) { if (why) *why = s->reason; return false; }
    if (why) *why = lessonStateName(s->state);
    return true;
}

bool TraineeProgress::readyForLevelSignoff(int level) const {
    if (level < 0 || level >= static_cast<int>(levels.size())) return false;
    const LevelStatus& L = levels[static_cast<std::size_t>(level)];
    return L.unlocked && !L.credited && L.lessonsComplete && !L.signedOff;
}

// ------------------------------------------------------------------ evaluation

static bool qualifies(const SessionRecord& s, const PassRule& r) {
    if (!s.finished || !s.passed) return false;
    double mark = r.minScore >= 0 ? r.minScore : s.passMark;
    if (s.score + 1e-9 < mark) return false;
    if (s.criticalErrors > r.maxCritical) return false;
    if (r.requireVerified && s.verified != 1) return false;
    if (s.signoff == "rejected") return false;
    return true;
}

TraineeProgress evaluateSyllabus(const Syllabus& syl, const Trainee& t, const std::vector<const SessionRecord*>& sessionsIn) {
    TraineeProgress P;
    P.syllabus = syl.id; P.syllabusTitle = syl.title;
    std::vector<const SessionRecord*> sessions = sessionsIn;
    std::sort(sessions.begin(), sessions.end(), [](const SessionRecord* a, const SessionRecord* b) {
        return a->startedAt != b->startedAt ? a->startedAt < b->startedAt : a->id < b->id; });
    int entry = syl.levelIndex(t.level);   // levels below the trainee's recorded level are credited
    std::map<std::string, bool> overridden;
    for (auto& o : t.overrides.items()) overridden[o.get("lesson", "")] = true;
    std::map<std::string, const Json*> levelSign;
    for (auto& s : t.levelSignoffs.items()) levelSign[s.get("level", "")] = &s;

    // pass 1: per-lesson counts (independent of locking)
    std::map<std::string, LessonStatus> st;
    for (std::size_t li = 0; li < syl.levels.size(); ++li) {
        for (auto& sl : syl.levels[li].lessons) {
            LessonStatus ls;
            ls.lesson = sl.lesson; ls.level = syl.levels[li].id; ls.optional = sl.optional; ls.needed = sl.rule.passesRequired;
            ls.title = sl.title;
            ls.overridden = overridden.count(sl.lesson) > 0;
            int run = 0, runApproved = 0;
            for (auto* s : sessions) {
                if (s->lesson != sl.lesson) continue;
                ++ls.attempts;
                if (ls.title.empty() && !s->lessonTitle.empty()) ls.title = s->lessonTitle;
                ls.bestScore = std::max(ls.bestScore, s->score);
                bool q = qualifies(*s, sl.rule);
                bool ap = q && s->signoff == "approved";
                if (sl.rule.consecutive) {
                    if (s->signoff == "rejected" && s->finished && s->passed) continue;   // a rejected pass neither counts nor breaks the run
                    if (q) { ++run; if (ap) ++runApproved; } else { run = 0; runApproved = 0; }
                } else if (q) { ++ls.qualifying; if (ap) ++ls.approved; }
            }
            if (sl.rule.consecutive) { ls.qualifying = run; ls.approved = runApproved; }
            if (!sl.rule.requireSignoff) ls.approved = ls.qualifying;
            if (ls.title.empty()) ls.title = sl.lesson;
            st[sl.lesson] = ls;
        }
    }
    auto done = [&](const std::string& l) { auto it = st.find(l); return it != st.end() && it->second.approved >= it->second.needed; };

    // pass 2: levels in order, locking and states
    bool prevComplete = true;
    P.currentLevel = -1;
    for (std::size_t li = 0; li < syl.levels.size(); ++li) {
        const SyllabusLevel& SL = syl.levels[li];
        LevelStatus L;
        L.id = SL.id; L.title = SL.title; L.requireSignoff = SL.requireSignoff;
        L.credited = entry > static_cast<int>(li);
        L.unlocked = L.credited || prevComplete || entry == static_cast<int>(li);
        auto sg = levelSign.find(SL.id);
        if (sg != levelSign.end()) { L.signedOff = true; L.signedOffBy = sg->second->get("by_name", sg->second->get("by", "").c_str()); L.signedOffAt = sg->second->get("at", ""); }
        bool allDone = true;
        for (auto& sl : SL.lessons) {
            LessonStatus ls = st[sl.lesson];
            std::string missing;
            for (auto& r : sl.prereqs) if (!done(r)) missing += (missing.empty() ? "" : ", ") + st[r].title;
            bool open = (L.unlocked && missing.empty()) || ls.overridden;
            if (!open) {
                ls.state = LessonState::Locked;
                ls.reason = !L.unlocked ? "level " + SL.title + " is not unlocked yet" : "complete first: " + missing;
            } else if (ls.approved >= ls.needed) ls.state = LessonState::Complete;
            else if (ls.qualifying >= ls.needed) { ls.state = LessonState::AwaitingSignoff; ls.reason = std::to_string(ls.qualifying - ls.approved) + " pass(es) awaiting chief instructor sign-off"; }
            else if (ls.attempts > 0) { ls.state = LessonState::InProgress; ls.reason = std::to_string(ls.qualifying) + " of " + std::to_string(ls.needed) + " qualifying passes" + (sl.rule.consecutive ? " in a row" : ""); }
            else ls.state = LessonState::Available;
            if (ls.state == LessonState::Locked && ls.attempts > 0 && ls.approved >= ls.needed) ls.state = LessonState::Complete;   // done before a rule change
            if (!sl.optional && ls.state != LessonState::Complete) allDone = false;
            L.lessons.push_back(ls);
        }
        L.lessonsComplete = allDone;
        if (!L.complete() && P.currentLevel < 0) P.currentLevel = static_cast<int>(li);
        prevComplete = L.complete();
        P.levels.push_back(L);
    }
    return P;
}

}  // namespace ids
