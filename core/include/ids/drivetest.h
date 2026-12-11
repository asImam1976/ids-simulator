// IDS Engine - driving test mode: a formal test made of one or more lessons ("parts") driven in a set
// order under test conditions, graded automatically to PASS or FAIL against written criteria.
//
// Test definitions are data (data/tests/*.json, format "ids-test-1"); see docs/DRIVING_TEST.md.
// A test attempt is a record in the records store (records/tests/<id>.json) that lists the saved
// session of each part. The grade is computed only from those saved sessions (score, critical
// errors, scored events), so anyone can re-grade an attempt from the records and get the same result.
//
// The fault classes follow the usual examiner practice:
//   critical  an event the lesson marks critical (collision, red light run, instructor "Critical")
//   serious   a scored event whose penalty is at least criteria.serious_penalty
//   minor     any other scored event (penalty > 0)
// The shipped criteria follow public references (UK DVSA practical test marking, US Army go/no-go road
// tests); they are NOT CONFIRMED by the Nigerian Army until a test file's criteria_status says CONFIRMED.
#pragma once
#include <string>
#include <vector>
#include "ids/json.h"

namespace ids {

struct SessionRecord;
struct Trainee;
struct TraineeProgress;

struct TestCriteria {
    double minPartScore = -1;      // < 0: each part must reach its lesson's own pass mark
    double minAverageScore = -1;   // < 0: no overall average needed
    int maxCritical = 0;           // critical errors allowed over the whole test
    int maxSerious = 0;            // serious faults allowed over the whole test
    int maxMinor = 15;             // minor faults allowed over the whole test
    double seriousPenalty = 15;    // an event costing at least this many points is a serious fault
    bool stopOnFail = true;        // end the test as soon as the result can only be FAIL
    int retestWaitDays = 7;        // days after a FAIL before the next attempt (0: same day)
    int maxAttempts = 0;           // attempts allowed in total (0: no limit)
    bool independentExaminer = true;   // the examiner must not have instructed the candidate (run any of their lessons)
    static TestCriteria fromJson(const Json& j, const TestCriteria& defaults);
    Json toJson() const;
};

struct TestPart {
    std::string lesson;            // lesson id (data/lessons/<id>.json)
    std::string title;             // display title (else the lesson's own title)
    double minScore = -1;          // overrides criteria.minPartScore for this part
};

struct TestDefinition {
    std::string id, title, description, file;
    std::string syllabus;          // syllabus id ("" = whichever syllabus the trainee follows)
    std::string level;             // syllabus level whose lessons must be complete first ("" = open to anyone)
    bool requiredForSignoff = false;   // the level cannot be signed off until this test is passed
    std::string criteriaStatus;    // "CONFIRMED ..." once the Army confirms the figures; anything else = not confirmed
    std::string criteriaSource;    // where the figures come from (printed on the result sheet)
    std::vector<TestPart> parts;
    TestCriteria criteria;

    static TestDefinition fromJson(const Json& j);
    static TestDefinition loadFile(const std::string& path);
    // all *.json in a folder, sorted by file name; problems are reported, bad files skipped
    static std::vector<TestDefinition> loadFolder(const std::string& dir, std::vector<std::string>* problems = nullptr);
    bool placeholder() const { return criteriaStatus.rfind("CONFIRMED", 0) != 0; }   // not confirmed by the Army
};

// One attempt at a test by one trainee. status: "in_progress", "passed", "failed" or "abandoned".
// Passed and failed are set only by the automatic grade; abandoned (station fault, illness ...) needs a
// reason, and an abandoned attempt counts neither as a pass nor as a fail.
struct TestAttempt {
    std::string id;                // e.g. 20261211_093000_NA-12345_nasst_basic_test
    std::string testId, testTitle, traineeId;
    std::string examiner, examinerId, station;
    std::string startedAt, finishedAt;
    std::string status = "in_progress";
    std::vector<std::string> sessions;   // saved session id of each part driven so far, in order
    Json result = Json::object();        // the last grade (TestResult::toJson), frozen once decided
    std::string abandonReason;
    Json toJson() const;
    static TestAttempt fromJson(const Json& j);
    bool decided() const { return status == "passed" || status == "failed"; }
    bool open() const { return status == "in_progress"; }
};

struct TestPartResult {
    std::string lesson, title, sessionId;
    bool driven = false, finished = false, passed = false;
    double score = 0, required = 0;
    int critical = 0, serious = 0, minor = 0;
    std::vector<std::string> reasons;    // why this part failed
};

struct TestResult {
    bool decided = false, passed = false;
    int nextPart = 0;                    // index of the part to drive next (parts.size() when all are driven)
    int critical = 0, serious = 0, minor = 0;
    double averageScore = 0;
    std::vector<TestPartResult> parts;
    std::vector<std::string> reasons;    // why the test failed (empty on a pass)
    std::string summary() const;         // "PASS", "FAIL: 2 serious faults (max 0)", "in progress: part 2 of 3"
    Json toJson() const;
};

// Fault counts of one saved session under the given criteria.
void classifyFaults(const SessionRecord& s, const TestCriteria& c, int* critical, int* serious, int* minor);

// Grade an attempt from its saved sessions (looked up by id in `sessions`; a missing session is "not driven").
TestResult gradeTest(const TestDefinition& def, const std::vector<std::string>& sessionIds,
                     const std::vector<const SessionRecord*>& sessions);

// May the trainee start this test now? `attempts` are all of the trainee's attempts at any test,
// `today` is "YYYY-MM-DD". On refusal `why` says what is missing.
bool testEligible(const TestDefinition& def, const Trainee& t, const TraineeProgress& progress,
                  const std::vector<const TestAttempt*>& attempts, const std::string& today, std::string* why = nullptr);

// Whole days from date a to date b ("YYYY-MM-DD..."), negative if b is earlier. 0 if either is unreadable.
int daysBetween(const std::string& a, const std::string& b);

}  // namespace ids
