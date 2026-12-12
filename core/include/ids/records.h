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
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include "ids/json.h"
#include "ids/drivetest.h"
#include "ids/syllabus.h"

namespace ids {

// ------------------------------------------------------------------ instructor accounts and roles

// What a role may do. Roles: instructor < chief_instructor < admin (each has everything the one before has).
enum class Perm {
    RunSessions,       // load lessons, faults, penalties, notes; save sessions and remarks
    EditTrainees,      // add trainees and edit their profiles
    SignOffSessions,   // approve or reject a saved session (never one's own)
    PromoteTrainees,   // sign a level off and move the trainee up; change a trainee's level by hand
    OverrideSyllabus,  // let a trainee take a lesson whose prerequisites are not met
    ViewAudit,         // read the audit log
    ManageUsers,       // add accounts, change roles, disable accounts, reset passwords
    CourseReports,     // course and cohort reports (all trainees of a course, instructor summary)
};
bool roleAllows(const std::string& role, Perm p);
bool validRole(const std::string& role);
const char* roleTitle(const std::string& role);   // "Instructor", "Chief instructor", "Administrator"
extern const char* const kRoles[3];               // instructor, chief_instructor, admin

// A password is never stored or sent: only a salted PBKDF2-HMAC-SHA-256 key derived from it.
struct Credentials {
    static constexpr int kDefaultIterations = 40000;
    std::string salt, key;          // hex
    int iterations = kDefaultIterations;
    static Credentials derive(const std::string& password, int iterations = kDefaultIterations);
    static Credentials derive(const std::string& password, const std::string& saltHex, int iterations);
    bool valid() const { return salt.size() >= 16 && key.size() == 64 && iterations >= 1000; }
    Json toJson() const;
    static Credentials fromJson(const Json& j);
};
static constexpr std::size_t kMinPasswordLength = 8;

struct UserAccount {
    std::string username;            // log-in name: 3-32 letters, digits, '.', '-', '_' (stored lower case)
    std::string rank, name;
    std::string role = "instructor";
    bool active = true;
    Credentials cred;
    std::string createdAt, createdBy, lastLogin;
    int failedLogins = 0;
    long long lockedUntil = 0;       // unix time; 5 failed log-ins lock the account for 5 minutes
    Json toJson(bool withSecrets) const;
    static UserAccount fromJson(const Json& j);
    std::string displayName() const; // "WO1 M. Okafor"
    static bool validUsername(const std::string& u);
};

struct Trainee {
    std::string id;          // service number (unique key): letters, digits, '/', '-', '_'
    std::string rank, name, unit, course;
    std::string level = "basic";   // training level: basic, intermediate, advanced, protected
    std::string notes;
    std::string createdAt;
    bool active = true;      // inactive trainees are kept (records are never deleted) but hidden
    std::string syllabus;    // syllabus id ("" = the default syllabus)
    Json levelSignoffs = Json::array();   // [{level, by, by_name, at, comment, next_level}]
    Json overrides = Json::array();       // [{lesson, by, by_name, at, reason}] prerequisite overrides
    Json toJson() const;
    static Trainee fromJson(const Json& j);
    std::string displayName() const;   // "Cpl A. Bello (NA/12345)"
};

struct SessionRecord {
    std::string id;                       // e.g. 20261210_093012_NA-12345_basic_hill_start
    std::string traineeId, instructor, station;
    std::string instructorId;             // log-in name of the instructor who saved it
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
    // Debrief notes added while going through the replay [{id, t, text, audio, audio_s, by, by_name, at}]
    // (ids/debrief.h). Changed only through add/removeDebriefNote, never by updateSession.
    Json debrief = Json::array();
    std::string replayFile;               // relative to the records folder ("" if none)
    std::string stateHash;                // final state hash of the recording
    int verified = -1;                    // replay re-simulation check: -1 not checked, 0 mismatch, 1 match
    // chief instructor sign-off: "" (awaiting), "approved" or "rejected". Final once given.
    std::string signoff, signoffBy, signoffName, signoffAt, signoffComment;
    std::string testAttempt;              // driving test attempt this session is a part of ("" = ordinary lesson)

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

// Combine a syllabus with a trainee's sessions (any order) into lesson and level status.
TraineeProgress evaluateSyllabus(const Syllabus& syl, const Trainee& t, const std::vector<const SessionRecord*>& sessions);

class RecordsClient;   // network connection to a shared records server (records_remote.cpp)

class RecordsDb {
public:
    RecordsDb();
    ~RecordsDb();
    RecordsDb(const RecordsDb&) = delete;
    RecordsDb& operator=(const RecordsDb&) = delete;

    // A folder (created if needed) or "ids://HOST[:PORT]" for a shared records server (default port 9300).
    bool open(const std::string& dirOrUrl, std::string* error = nullptr);
    const std::string& dir() const { return dir_; }
    bool isRemote() const { return client_ != nullptr; }
    // Remote: fetch whatever other instructor stations changed since the last sync. Local: no-op.
    bool sync(std::string* error = nullptr);
    static bool isServerUrl(const std::string& s);

    // ---- accounts. With no accounts at all the store is in set-up mode: everything is allowed until
    // the first administrator account is created; from then on every change needs a log-in.
    bool needsSetup() const { return users_.empty(); }
    const std::vector<UserAccount>& users() const { return users_; }
    const UserAccount* findUser(const std::string& username) const;
    bool login(const std::string& username, const std::string& password, std::string* error = nullptr);
    void logout();
    const UserAccount* currentUser() const;
    bool can(Perm p) const;
    bool addUser(const UserAccount& u, const Credentials& c, std::string* error = nullptr);
    bool updateUser(const UserAccount& u, std::string* error = nullptr);   // rank, name, role, active
    // Changing your own password needs the current one; an administrator may reset anyone else's.
    bool setPassword(const std::string& username, const Credentials& c, const std::string& currentPassword, std::string* error = nullptr);
    std::vector<Json> auditLog(std::size_t maxEntries = 500, std::string* error = nullptr) const;   // newest last

    // ---- sign-off and syllabus
    bool signOffSession(const std::string& sessionId, bool approve, const std::string& comment, std::string* error = nullptr);
    bool signOffLevel(const std::string& traineeId, const std::string& levelId, const std::string& comment, std::string* error = nullptr);
    bool overrideLesson(const std::string& traineeId, const std::string& lesson, const std::string& reason, std::string* error = nullptr);
    void loadSyllabi(const std::string& dataDir, std::vector<std::string>* problems = nullptr);
    void setSyllabi(std::vector<Syllabus> s);
    const std::vector<Syllabus>& syllabi() const { return syllabi_; }
    const Syllabus* syllabusFor(const Trainee& t) const;
    TraineeProgress syllabusProgress(const std::string& traineeId) const;
    std::vector<const SessionRecord*> awaitingSignoff() const;   // passed sessions not yet signed off, newest first

    // ---- driving tests (docs/DRIVING_TEST.md). Definitions come from <data>/tests; attempts live in
    // <records>/tests/<id>.json. PASS or FAIL is set only by the automatic grade (gradeTest).
    void loadTests(const std::string& dataDir, std::vector<std::string>* problems = nullptr);
    void setTests(std::vector<TestDefinition> t) { tests_ = std::move(t); }
    const std::vector<TestDefinition>& tests() const { return tests_; }
    const TestDefinition* findTest(const std::string& id) const;
    const std::vector<TestAttempt>& testAttempts() const { return attempts_; }   // oldest first
    std::vector<const TestAttempt*> testAttemptsFor(const std::string& traineeId) const;   // newest first ("" = all)
    const TestAttempt* findTestAttempt(const std::string& id) const;
    const TestAttempt* openTestAttempt(const std::string& traineeId) const;   // the trainee's attempt in progress, if any
    bool testEligible(const std::string& traineeId, const std::string& testId, std::string* why = nullptr) const;
    TestResult gradeAttempt(const TestAttempt& a) const;   // live grade from the saved sessions
    // Start an attempt (needs RunSessions); returns its id or "" with *error.
    std::string startTest(const std::string& traineeId, const std::string& testId, const std::string& station, std::string* error = nullptr);
    // Add the saved session of the next part and re-grade. The session must be the trainee's and drive the next part's lesson.
    bool recordTestPart(const std::string& attemptId, const std::string& sessionId, std::string* error = nullptr);
    bool abandonTest(const std::string& attemptId, const std::string& reason, std::string* error = nullptr);
    bool testPassed(const std::string& traineeId, const std::string& testId) const;
    bool exportTestPdf(const std::string& attemptId, const std::string& path) const;   // test result sheet
    bool exportTestsCsv(const std::string& path, const std::string& traineeId = "") const;

    // ---- used by the records server: act for an already authenticated user, and report changes
    void actAs(const std::string& username);
    bool checkLoginProof(const std::string& username, const std::string& nonce, const std::string& proofHex, std::string* error);
    std::uint64_t revision() const { return rev_; }
    Json changesSince(std::uint64_t rev) const;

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

    // ---- debrief notes (core/src/debrief.cpp): a text and/or voice note (16-bit PCM WAV) pinned to a
    // moment of a saved session. Allowed after sign-off too (they do not change the assessment).
    // Anyone with RunSessions may add; the author or a chief instructor may remove. Returns the note id.
    std::string addDebriefNote(const std::string& sessionId, double t, const std::string& text, const std::string& wav = "",
                               std::string* error = nullptr);
    bool removeDebriefNote(const std::string& sessionId, const std::string& noteId, std::string* error = nullptr);
    std::string loadDebriefAudio(const std::string& sessionId, const std::string& noteId) const;   // WAV bytes, "" if none

    // export
    bool exportCsv(const std::string& path, const std::string& traineeId = "") const;   // all trainees if empty
    bool exportEventsCsv(const std::string& path, const std::string& traineeId = "") const;
    bool exportHtml(const std::string& traineeId, const std::string& path) const;
    bool exportPdf(const std::string& traineeId, const std::string& path) const;

    static std::string nowLocal();        // "YYYY-MM-DD HH:MM:SS"

private:
    friend class RecordsServer;
    bool writeTrainees(std::string* error) const;
    bool writeUsers(std::string* error) const;
    bool writeSession(const SessionRecord& rec, std::string* error);
    bool require(Perm p, std::string* error) const;
    void audit(const std::string& action, const std::string& target, const std::string& detail = "") const;
    void touchTrainee(const std::string& id) { traineeRev_[id] = ++rev_; }
    void touchSession(const std::string& id) { sessionRev_[id] = ++rev_; }
    void touchAttempt(const std::string& id) { attemptRev_[id] = ++rev_; }
    bool writeAttempt(const TestAttempt& a, std::string* error);
    bool remoteCall(Json req, Json* reply, std::string* error);
    bool openRemote(const std::string& url, std::string* error);
    void closeRemote();
    bool loginRemote(const std::string& username, const std::string& password, std::string* error);
    void logoutRemote();
    bool setPasswordRemote(const std::string& username, const Credentials& c, const std::string& currentPassword, std::string* error);
    bool setPasswordChecked(const std::string& username, const Credentials& c, bool currentOk, std::string* error);
    void applyChanges(const Json& ch);
    bool loginResult(UserAccount& u, bool ok, std::string* error);
    std::string dir_;
    std::vector<Trainee> trainees_;
    std::vector<SessionRecord> sessions_;
    std::vector<UserAccount> users_;
    std::vector<Syllabus> syllabi_;
    std::vector<TestDefinition> tests_;
    std::vector<TestAttempt> attempts_;
    std::string actor_;                         // logged-in username ("" = nobody)
    std::uint64_t rev_ = 0;
    std::map<std::string, std::uint64_t> traineeRev_, sessionRev_, attemptRev_;
    std::unique_ptr<RecordsClient> client_;
    std::uint64_t remoteRev_ = 0;
    std::string remoteEpoch_;
};

// Shared records server: one PC keeps the records folder and every instructor station opens
// "ids://HOST:PORT". Single-threaded; call poll() in a loop. Protocol: docs/INSTRUCTOR.md §8.
class RecordsServer {
public:
    static constexpr int kDefaultPort = 9300;
    RecordsServer();
    ~RecordsServer();
    bool start(const std::string& recordsDir, const std::string& dataDir, int port, std::string* error = nullptr,
               const std::string& bindAddress = "0.0.0.0");
    void poll(int timeoutMs);           // accept, read and answer; returns after at most timeoutMs
    void stop();
    int clientCount() const;
    RecordsDb& db() { return db_; }
    void (*log)(const std::string&) = nullptr;

private:
    struct Client;
    Json handle(Client& c, const Json& req);
    RecordsDb db_;
    std::unique_ptr<class TcpListener> listener_;
    std::vector<std::unique_ptr<Client>> clients_;
    std::string secret_, epoch_;
};

// Minimal dependency-free PDF writer (text, lines, filled boxes; Helvetica; A4 portrait).
class PdfWriter {
public:
    PdfWriter();
    void newPage();
    // Coordinates in points from the top-left corner of the page.
    void text(double x, double y, double size, const std::string& s, bool bold = false, double r = 0, double g = 0, double b = 0);
    void line(double x1, double y1, double x2, double y2, double width = 0.5, double gray = 0);
    void line(double x1, double y1, double x2, double y2, double width, double r, double g, double b);   // coloured
    void box(double x, double y, double w, double h, double r, double g, double b);
    bool save(const std::string& path) const;
    static double textWidth(const std::string& s, double size, bool bold = false);   // approximate
    static constexpr double kWidth = 595.28, kHeight = 841.89;

private:
    std::vector<std::string> pages_;
};

}  // namespace ids
