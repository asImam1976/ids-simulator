// IDS Engine - syllabus definitions: which lessons make up each training level, in what order they may
// be taken (prerequisites), what counts as a pass (pass criteria) and who must sign a level off before
// the trainee moves on (progression). Files live in data/syllabus/*.json; see docs/INSTRUCTOR.md §7.
//
// The data types here do not depend on the records store. The evaluation that combines a syllabus
// with a trainee's sessions is declared in records.h (evaluateSyllabus).
#pragma once
#include <string>
#include <vector>
#include "ids/json.h"

namespace ids {

struct PassRule {
    double minScore = -1;          // < 0: use the lesson's own pass mark
    int passesRequired = 1;        // qualifying passes needed to complete the lesson
    bool consecutive = false;      // the passes must be the trainee's latest attempts, without a fail between
    int maxCritical = 0;           // critical errors allowed in a qualifying pass
    bool requireSignoff = true;    // each qualifying pass must be approved by a chief instructor
    bool requireVerified = false;  // the replay must have been re-simulated and matched (VERIFIED)
    static PassRule fromJson(const Json& j, const PassRule& defaults);
    Json toJson() const;
};

struct SyllabusLesson {
    std::string lesson;                  // lesson id (data/lessons/<id>.json)
    std::string title;                   // optional display title (else the lesson's own title)
    std::vector<std::string> prereqs;    // lessons that must be complete first (any level)
    bool optional = false;               // not needed to complete the level
    PassRule rule;
};

struct SyllabusLevel {
    std::string id, title;               // id matches Trainee::level (basic, intermediate, ...)
    std::vector<SyllabusLesson> lessons;
    bool requireSignoff = true;          // a chief instructor signs the level off before the next unlocks
};

struct Syllabus {
    std::string id, title, description, file;
    std::vector<SyllabusLevel> levels;
    bool isDefault = false;

    static Syllabus fromJson(const Json& j);
    static Syllabus loadFile(const std::string& path);
    // all *.json in a folder, sorted by file name; problems are reported, bad files skipped
    static std::vector<Syllabus> loadFolder(const std::string& dir, std::vector<std::string>* problems = nullptr);
    const SyllabusLesson* findLesson(const std::string& lesson, int* levelIndex = nullptr) const;
    int levelIndex(const std::string& levelId) const;   // -1 if not in this syllabus
};

enum class LessonState { Locked, Available, InProgress, AwaitingSignoff, Complete };
const char* lessonStateName(LessonState s);   // "locked", "available", ...

struct LessonStatus {
    std::string lesson, title, level;
    LessonState state = LessonState::Locked;
    bool optional = false, overridden = false;
    int attempts = 0, qualifying = 0, approved = 0, needed = 1;
    double bestScore = 0;
    std::string reason;                 // why it is locked, or what is still missing
};

struct LevelStatus {
    std::string id, title;
    bool unlocked = false, credited = false;   // credited: below the trainee's entry level
    bool lessonsComplete = false, signedOff = false, requireSignoff = true;
    std::string signedOffBy, signedOffAt;
    std::vector<LessonStatus> lessons;
    bool complete() const { return credited || (lessonsComplete && (signedOff || !requireSignoff)); }
};

struct TraineeProgress {
    std::string syllabus, syllabusTitle;
    std::vector<LevelStatus> levels;
    int currentLevel = -1;              // first level not complete (-1: syllabus finished)
    const LessonStatus* find(const std::string& lesson) const;
    // May this lesson be loaded for the trainee? Lessons outside the syllabus are free practice (true).
    bool mayLoad(const std::string& lesson, std::string* why = nullptr) const;
    bool readyForLevelSignoff(int level) const;
};

}  // namespace ids
