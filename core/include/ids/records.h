// IDS Engine - trainee records: profiles, session history, lesson progress and report export.
//
// Records are kept by the IDS application itself (spec section 3: "retain trainee records,
// scoring rules, calibration profiles and reports in the IDS application"), independent of the
// simulation engine that produced a session. Storage is a plain folder of JSON files so it can be
// backed up, audited and moved between PCs without a database server:
//
//   <records>/trainees.json            trainee profiles
//   <records>/sessions/<id>.json       one assessed session (report, notes, remarks, metadata)
//   <records>/replays/<id>.json        the matching replay recording (re-simulates bit-exactly)
//
// Wall-clock dates are used here only for record keeping, never inside the simulation.
#pragma once
#include <string>
#include <vector>
#include "ids/json.h"

namespace ids {

struct Trainee {
    std::string id;          // service number (unique key): letters, digits, '/', '-', '_'
    std::string rank, name, unit, course;
    std::string level = "basic";   // training level: basic, intermediate, advanced, protected
    std::string notes;
    std::string createdAt;
    bool active = true;      // inactive trainees are kept (records are never deleted) but hidden
    Json toJson() const;
    static Trainee fromJson(const Json& j);
    std::string displayName() const;   // "Cpl A. Bello (NA/12345)"
};

struct SessionRecord {
    std::string id;                       // e.g. 20261210_093012_NA-12345_basic_hill_start
    std::string traineeId, instructor, station;
    std::string startedAt, savedAt;       // local "YYYY-MM-DD HH:MM:SS"
    std::string lesson, lessonTitle, level, vehicle, vehicleName;
    double score = 0, passMark = 70;
    bool passed = false, finished = false;
    int criticalErrors = 0, penaltyEvents = 0;
    std::string finishReason;
    Json events = Json::array();          // assessment events from the report
    Json metrics = Json::object();
    Json notes = Json::array();           // instructor notes made during the session [{t, text}]
    std::string remarks;                  // instructor debrief remarks
    std::string replayFile;               // relative to the records folder ("" if none)
    std::string stateHash;                // final state hash of the recording
    int verified = -1;                    // replay re-simulation check: -1 not checked, 0 mismatch, 1 match

    Json toJson() const;
    static SessionRecord fromJson(const Json& j);
    // Build a record from an assessment report and (optionally) the replay recording.
    // `info` may carry lesson/vehicle details (an instructor `info` reply or a lesson file).
    static SessionRecord fromReport(const Json& report, const Json& recording, const Json& info = Json());
};

struct LessonProgress {
    std::string lesson, title, level;
    int attempts = 0, passes = 0;
    double bestScore = 0, lastScore = 0;
    bool lastPassed = false;
    std::string lastDate;
};

class RecordsDb {
public:
    bool open(const std::string& dir, std::string* error = nullptr);   // creates the folder if needed
    const std::string& dir() const { return dir_; }

    // trainees
    const std::vector<Trainee>& trainees() const { return trainees_; }
    const Trainee* findTrainee(const std::string& id) const;
    bool saveTrainee(const Trainee& t, std::string* error = nullptr);   // add or update
    static bool validTraineeId(const std::string& id);

    // sessions
    const std::vector<SessionRecord>& sessions() const { return sessions_; }   // oldest first
    std::vector<const SessionRecord*> sessionsFor(const std::string& traineeId) const;  // newest first
    const SessionRecord* findSession(const std::string& id) const;
    // Stores a new session (and its recording if not null). Assigns id/savedAt if empty.
    std::string addSession(SessionRecord rec, const Json& recording, std::string* error = nullptr);
    bool updateSession(const SessionRecord& rec, std::string* error = nullptr);
    Json loadRecording(const SessionRecord& rec) const;               // null Json if missing
    std::vector<LessonProgress> progress(const std::string& traineeId) const;

    // export
    bool exportCsv(const std::string& path, const std::string& traineeId = "") const;   // all trainees if empty
    bool exportEventsCsv(const std::string& path, const std::string& traineeId = "") const;
    bool exportHtml(const std::string& traineeId, const std::string& path) const;
    bool exportPdf(const std::string& traineeId, const std::string& path) const;

    static std::string nowLocal();        // "YYYY-MM-DD HH:MM:SS"

private:
    bool writeTrainees(std::string* error) const;
    std::string dir_;
    std::vector<Trainee> trainees_;
    std::vector<SessionRecord> sessions_;
};

// Minimal dependency-free PDF writer (text, lines, filled boxes; Helvetica; A4 portrait).
class PdfWriter {
public:
    PdfWriter();
    void newPage();
    // Coordinates in points from the top-left corner of the page.
    void text(double x, double y, double size, const std::string& s, bool bold = false, double r = 0, double g = 0, double b = 0);
    void line(double x1, double y1, double x2, double y2, double width = 0.5, double gray = 0);
    void box(double x, double y, double w, double h, double r, double g, double b);
    bool save(const std::string& path) const;
    static double textWidth(const std::string& s, double size, bool bold = false);   // approximate
    static constexpr double kWidth = 595.28, kHeight = 841.89;

private:
    std::vector<std::string> pages_;
};

}  // namespace ids
