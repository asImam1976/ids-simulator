// ids_records - trainee records from the command line: add trainees, import sessions saved by a
// driver station, list history and progress, export CSV/HTML/PDF and verify stored replays.
// The graphical instructor station (ids_instructor) uses the same records folder.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>
#include "ids/analytics.h"
#include "ids/debrief.h"
#include "ids/records.h"
#include "ids/replay_player.h"
#ifdef _WIN32
#include <conio.h>
#else
#include <termios.h>
#include <unistd.h>
#endif

using namespace ids;

static bool gPasswordStdin = false;

// Read a password without echoing it (or one line from stdin with --password-stdin, for scripts).
static std::string readPassword(const char* prompt) {
    std::string pw;
    if (gPasswordStdin) { std::getline(std::cin, pw); if (!pw.empty() && pw.back() == '\r') pw.pop_back(); return pw; }
    std::fprintf(stderr, "%s", prompt); std::fflush(stderr);
#ifdef _WIN32
    for (int c; (c = _getch()) != '\r' && c != '\n' && c != EOF;) {
        if (c == 8) { if (!pw.empty()) pw.pop_back(); } else if (c == 3) { std::fprintf(stderr, "\n"); std::exit(1); } else pw += static_cast<char>(c);
    }
#else
    termios old{}; bool tty = tcgetattr(STDIN_FILENO, &old) == 0;
    if (tty) { termios n = old; n.c_lflag &= ~static_cast<tcflag_t>(ECHO); tcsetattr(STDIN_FILENO, TCSANOW, &n); }
    std::getline(std::cin, pw);
    if (tty) tcsetattr(STDIN_FILENO, TCSANOW, &old);
#endif
    std::fprintf(stderr, "\n");
    return pw;
}

static std::string newPassword() {
    for (;;) {
        std::string a = readPassword("New password: ");
        if (a.size() < kMinPasswordLength) {
            std::fprintf(stderr, "error: a password needs at least %zu characters\n", kMinPasswordLength);
            if (gPasswordStdin) std::exit(1);
            continue;
        }
        if (gPasswordStdin) return a;
        if (readPassword("Repeat new password: ") == a) return a;
        std::fprintf(stderr, "the passwords differ; try again\n");
    }
}

static void usage() {
    std::puts(
        "ids_records - IDS trainee records\n"
        "\n"
        "  ids_records [--db DIR|ids://HOST[:PORT]] [--data DIR] [--user NAME] [--password-stdin] COMMAND ...\n"
        "                          (defaults: --db records --data data). Once accounts exist, every change\n"
        "                          needs --user; the password is asked for (or read from stdin).\n"
        "\n"
        "  add-trainee ID [--rank R] [--name N] [--unit U] [--course C] [--level L] [--notes T]\n"
        "                          add or update a trainee (ID = service number)\n"
        "  list                    list trainees with session counts\n"
        "  history ID              session history and lesson progress for a trainee\n"
        "  import REPORT.json --trainee ID [--replay REPLAY.json] [--instructor NAME] [--remarks TEXT]\n"
        "                          store a session saved by ids_viewer/ids_headless (sessions/*_report.json)\n"
        "  verify SESSION_ID|all   re-simulate stored replays and check the final state hash\n"
        "  export-csv FILE [--trainee ID]          one row per session\n"
        "  export-events FILE [--trainee ID]       every scoring event and instructor note\n"
        "  export-html ID FILE                     printable trainee record\n"
        "  export-pdf ID FILE                      trainee record as PDF\n"
        "\n"
        "Session debrief (docs/INSTRUCTOR.md §12):\n"
        "  debrief SESSION_ID [--pdf FILE]         numbered faults and notes (re-simulates the replay for\n"
        "                          positions); --pdf writes the handout with the route map\n"
        "  debrief-note SESSION_ID SECONDS [TEXT] [--wav FILE]   pin a text and/or voice note (16-bit PCM WAV)\n"
        "  debrief-remove SESSION_ID NOTE_ID       remove a debrief note (its author or a chief instructor)\n"
        "\n"
        "Accounts (roles: instructor, chief_instructor, admin):\n"
        "  add-user NAME --role R [--rank R] [--name N]   the first account must be an admin (no --user needed)\n"
        "  users                   list accounts\n"
        "  set-user NAME [--role R] [--rank R] [--name N] [--disable|--enable]\n"
        "  passwd [NAME]           change your own password, or (admin) reset someone else's\n"
        "  audit [N]               last N audit log entries (chief instructor, admin)\n"
        "\n"
        "Sign-off and syllabus:\n"
        "  queue                   passed sessions awaiting chief instructor sign-off\n"
        "  signoff SESSION_ID approve|reject [--comment T]\n"
        "  syllabus ID             syllabus progress of a trainee (lesson states, level sign-offs)\n"
        "  signoff-level ID LEVEL [--comment T]          sign a completed level off; moves the trainee up\n"
        "  override ID LESSON --reason T                 allow a lesson whose prerequisites are not met\n"
        "\n"
        "Dashboards and course reports (dates YYYY-MM-DD, inclusive):\n"
        "  dashboard ID [--from D] [--to D] [--pdf FILE] trainee progress: score trend, faults, syllabus, flags\n"
        "  courses [--inactive]    course names with trainee counts\n"
        "  course-report [--course C] [--unit U] [--level L] [--from D] [--to D] [--inactive]\n"
        "                [--pdf FILE] [--csv PREFIX]     cohort summary (chief instructor, admin); --csv writes\n"
        "                          PREFIX_trainees/lessons/faults/weekly/instructors.csv\n"
        "\n"
        "Driving tests (docs/DRIVING_TEST.md; definitions in DATA/tests, graded automatically):\n"
        "  tests [ID]              list the tests; with a trainee ID, whether each may be taken and past attempts\n"
        "  test-start ID TEST [--station S]              start an attempt; prints the attempt id and part 1\n"
        "  test-part ATTEMPT SESSION_ID                  add the saved session of the next part and re-grade\n"
        "                          (or: import REPORT.json --trainee ID --test ATTEMPT)\n"
        "  test-abandon ATTEMPT --reason T               end an attempt without a result (station fault ...)\n"
        "  test-result ATTEMPT [--pdf FILE]              result by part and fault totals; --pdf writes the result sheet\n"
        "  export-tests FILE [--trainee ID]              one row per test attempt (CSV)\n");
}

int main(int argc, char** argv) {
    std::string dbDir = "records", dataDir = "data", user;
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--db" && i + 1 < argc) dbDir = argv[++i];
        else if (a == "--data" && i + 1 < argc) dataDir = argv[++i];
        else if (a == "--user" && i + 1 < argc) user = argv[++i];
        else if (a == "--password-stdin") gPasswordStdin = true;
        else if (a == "-h" || a == "--help") { usage(); return 0; }
        else args.push_back(a);
    }
    if (args.empty()) { usage(); return 2; }
    auto opt = [&](const std::string& name, const std::string& def = "") -> std::string {
        for (std::size_t i = 0; i + 1 < args.size(); ++i) if (args[i] == name) return args[i + 1];
        return def;
    };
    auto flag = [&](const std::string& name) { return std::find(args.begin(), args.end(), name) != args.end(); };
    RecordsDb db;
    std::string err;
    if (!db.open(dbDir, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    db.loadSyllabi(dataDir);
    {
        std::vector<std::string> problems;
        db.loadTests(dataDir, &problems);
        for (auto& p : problems) std::fprintf(stderr, "test problem: %s\n", p.c_str());
    }
    if (!user.empty() && !db.needsSetup()) {
        if (!db.login(user, readPassword(("Password for " + user + ": ").c_str()), &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    }
    const std::string cmd = args[0];
    auto fail = [&](const std::string& e) {
        std::fprintf(stderr, "error: %s%s\n", e.c_str(), e == "log in first" ? " (add --user NAME)" : "");
        return 1;
    };
    try {
        if (cmd == "add-user" && args.size() >= 2) {
            UserAccount u; u.username = args[1]; u.role = opt("--role", db.needsSetup() ? "admin" : "instructor");
            u.rank = opt("--rank"); u.name = opt("--name");
            if (!validRole(u.role)) return fail("role must be instructor, chief_instructor or admin");
            if (!db.needsSetup() && !db.can(Perm::ManageUsers)) return fail(db.currentUser() ? "only an administrator may add accounts" : "log in first");
            Credentials c = Credentials::derive(newPassword());
            if (!db.addUser(u, c, &err)) return fail(err);
            std::printf("added %s (%s)\n", u.username.c_str(), roleTitle(u.role));
            return 0;
        }
        if (cmd == "users") {
            std::printf("%-16s %-18s %-26s %-8s %s\n", "User", "Role", "Name", "Active", "Last log-in");
            for (auto& u : db.users())
                std::printf("%-16s %-18s %-26s %-8s %s\n", u.username.c_str(), roleTitle(u.role), u.displayName().c_str(), u.active ? "yes" : "NO", u.lastLogin.c_str());
            if (db.needsSetup()) std::printf("(no accounts yet: create the first administrator with add-user NAME --role admin)\n");
            return 0;
        }
        if (cmd == "set-user" && args.size() >= 2) {
            const UserAccount* e = db.findUser(args[1]);
            if (!e) return fail("no user " + args[1]);
            UserAccount u = *e;
            u.role = opt("--role", u.role); u.rank = opt("--rank", u.rank); u.name = opt("--name", u.name);
            if (flag("--disable")) u.active = false;
            if (flag("--enable")) u.active = true;
            if (!db.updateUser(u, &err)) return fail(err);
            std::printf("updated %s: %s, %s\n", u.username.c_str(), roleTitle(u.role), u.active ? "active" : "disabled");
            return 0;
        }
        if (cmd == "passwd") {
            std::string target = args.size() >= 2 ? args[1] : user;
            if (target.empty()) return fail("name the account (or use --user)");
            const UserAccount* tu = db.findUser(target);
            if (!tu) return fail("no user " + target);
            bool self = db.currentUser() && db.currentUser()->username == tu->username;
            std::string current = self ? readPassword("Current password: ") : "";
            if (!db.setPassword(target, Credentials::derive(newPassword()), current, &err)) return fail(err);
            std::printf("password changed for %s\n", target.c_str());
            return 0;
        }
        if (cmd == "audit") {
            std::size_t n = args.size() >= 2 ? static_cast<std::size_t>(std::max(1, std::atoi(args[1].c_str()))) : 50;
            auto log = db.auditLog(n, &err);
            if (!err.empty()) return fail(err);
            for (auto& e : log)
                std::printf("%s  %-12s %-16s %-24s %s\n", e.get("at", "").c_str(), e.get("user", "").c_str(), e.get("action", "").c_str(), e.get("target", "").c_str(), e.get("detail", "").c_str());
            return 0;
        }
        if (cmd == "queue") {
            auto q = db.awaitingSignoff();
            for (auto* s : q)
                std::printf("%s  %-10s %-28s %5.1f  by %-16s [%s]\n", s->startedAt.c_str(), s->traineeId.c_str(), s->lesson.c_str(), s->score, s->instructor.c_str(), s->id.c_str());
            std::printf("%zu session(s) awaiting sign-off\n", q.size());
            return 0;
        }
        if (cmd == "signoff" && args.size() >= 3) {
            if (args[2] != "approve" && args[2] != "reject") return fail("say approve or reject");
            if (!db.signOffSession(args[1], args[2] == "approve", opt("--comment"), &err)) return fail(err);
            std::printf("%s %s\n", args[1].c_str(), args[2] == "approve" ? "approved" : "rejected");
            return 0;
        }
        if (cmd == "syllabus" && args.size() >= 2) {
            const Trainee* t = db.findTrainee(args[1]);
            if (!t) return fail("no trainee " + args[1]);
            TraineeProgress P = db.syllabusProgress(t->id);
            if (P.levels.empty()) return fail("no syllabus found in " + dataDir + "/syllabus");
            std::printf("%s  syllabus: %s  level: %s\n", t->displayName().c_str(), P.syllabusTitle.c_str(), t->level.c_str());
            for (std::size_t i = 0; i < P.levels.size(); ++i) {
                auto& L = P.levels[i];
                std::printf("\n%s: %s\n", L.title.c_str(), L.credited ? "credited on entry" : L.signedOff ? ("signed off by " + L.signedOffBy + " " + L.signedOffAt).c_str()
                            : P.readyForLevelSignoff(static_cast<int>(i)) ? "READY FOR LEVEL SIGN-OFF" : L.unlocked ? "open" : "locked");
                for (auto& l : L.lessons)
                    std::printf("  %-34s %-18s passes %d/%d%s  best %5.1f  %s%s\n", l.lesson.c_str(), lessonStateName(l.state), l.approved, l.needed,
                                l.optional ? " (optional)" : "", l.bestScore, l.reason.c_str(), l.overridden ? "  [override]" : "");
            }
            return 0;
        }
        if (cmd == "courses") {
            auto cs = listCourses(db, flag("--inactive"));
            for (auto& c : cs) std::printf("%-32s %d trainee(s)\n", c.first.c_str(), c.second);
            if (cs.empty()) std::printf("no trainee has a course yet (add-trainee ID --course NAME)\n");
            return 0;
        }
        if (cmd == "dashboard" && args.size() >= 2) {
            if (!db.findTrainee(args[1])) return fail("no trainee " + args[1]);
            ReportFilter f; f.from = opt("--from"); f.to = opt("--to");
            TraineeDashboard d = buildTraineeDashboard(db, args[1], f);
            std::printf("%s", dashboardText(d).c_str());
            std::string pdf = opt("--pdf");
            if (!pdf.empty()) {
                if (!exportDashboardPdf(db, d, pdf)) return fail("cannot write " + pdf);
                std::printf("wrote %s\n", pdf.c_str());
            }
            return 0;
        }
        if (cmd == "course-report") {
            if (!db.can(Perm::CourseReports)) return fail(db.currentUser() ? "course reports need a chief instructor or administrator account" : "log in first");
            ReportFilter f;
            f.course = opt("--course"); f.unit = opt("--unit"); f.level = opt("--level"); f.from = opt("--from"); f.to = opt("--to");
            f.includeInactive = flag("--inactive");
            CourseReport r = buildCourseReport(db, f);
            std::printf("%s", courseReportText(r).c_str());
            std::string pdf = opt("--pdf"), csvPrefix = opt("--csv");
            if (!pdf.empty()) {
                if (!exportCoursePdf(r, pdf)) return fail("cannot write " + pdf);
                std::printf("wrote %s\n", pdf.c_str());
            }
            if (!csvPrefix.empty()) {
                auto files = exportCourseCsvAll(r, csvPrefix);
                if (files.size() != 5) return fail("cannot write " + csvPrefix + "_*.csv");
                for (auto& fl : files) std::printf("wrote %s\n", fl.c_str());
            }
            return 0;
        }
        auto printResult = [&](const TestAttempt& a) {
            TestResult r = db.gradeAttempt(a);
            const TestDefinition* td = db.findTest(a.testId);
            std::printf("%s  %s  %s\n", a.id.c_str(), a.traineeId.c_str(), a.testTitle.c_str());
            std::printf("  status %s%s  started %s%s\n", a.status.c_str(), a.status == "abandoned" ? (" (" + a.abandonReason + ")").c_str() : "",
                        a.startedAt.c_str(), a.finishedAt.empty() ? "" : ("  finished " + a.finishedAt).c_str());
            std::printf("  result: %s\n", a.open() ? r.summary().c_str() : a.result.get("summary", a.status.c_str()).c_str());
            for (std::size_t i = 0; i < r.parts.size(); ++i) {
                auto& p = r.parts[i];
                if (!p.driven) { std::printf("  part %zu  %-44.44s not driven\n", i + 1, p.title.c_str()); continue; }
                std::printf("  part %zu  %-44.44s score %5.1f/%-3.0f crit %d serious %d minor %d  %s\n", i + 1, p.title.c_str(), p.score, p.required,
                            p.critical, p.serious, p.minor, p.passed ? "PASS" : "FAIL");
                for (auto& w : p.reasons) std::printf("            %s\n", w.c_str());
            }
            std::printf("  totals: %d critical, %d serious, %d minor\n", r.critical, r.serious, r.minor);
            if (a.open() && r.nextPart < static_cast<int>(r.parts.size())) std::printf("  next: part %d, lesson %s\n", r.nextPart + 1, r.parts[static_cast<std::size_t>(r.nextPart)].lesson.c_str());
            if (td && !td->criteriaSource.empty()) std::printf("  basis: %s\n", td->criteriaSource.c_str());
            if (td && td->placeholder()) std::printf("  note: %s\n", td->criteriaStatus.c_str());
        };
        if (cmd == "tests") {
            const Trainee* t = args.size() >= 2 ? db.findTrainee(args[1]) : nullptr;
            if (args.size() >= 2 && !t) return fail("no trainee " + args[1]);
            if (db.tests().empty()) return fail("no tests found in " + dataDir + "/tests");
            for (auto& td : db.tests()) {
                std::printf("%-22s %s  (%zu parts%s%s)\n", td.id.c_str(), td.title.c_str(), td.parts.size(), td.level.empty() ? "" : (", after level " + td.level).c_str(),
                            td.requiredForSignoff ? ", needed for level sign-off" : "");
                if (t) {
                    std::string why;
                    bool ok = db.testEligible(t->id, td.id, &why);
                    std::printf("    %s\n", ok ? "may be taken now" : ("not now: " + why).c_str());
                } else for (std::size_t i = 0; i < td.parts.size(); ++i) std::printf("    part %zu  %s\n", i + 1, td.parts[i].lesson.c_str());
            }
            if (t) for (auto* a : db.testAttemptsFor(t->id))
                std::printf("  %s  %-30s %-11s %s\n", a->startedAt.substr(0, 16).c_str(), a->testTitle.c_str(), a->status.c_str(), a->id.c_str());
            return 0;
        }
        if (cmd == "test-start" && args.size() >= 3) {
            std::string id = db.startTest(args[1], args[2], opt("--station", "ids_records"), &err);
            if (id.empty()) return fail(err);
            printResult(*db.findTestAttempt(id));
            return 0;
        }
        if (cmd == "test-part" && args.size() >= 3) {
            if (!db.recordTestPart(args[1], args[2], &err)) return fail(err);
            printResult(*db.findTestAttempt(args[1]));
            return 0;
        }
        if (cmd == "test-abandon" && args.size() >= 2) {
            if (!db.abandonTest(args[1], opt("--reason"), &err)) return fail(err);
            std::printf("%s abandoned\n", args[1].c_str());
            return 0;
        }
        if (cmd == "test-result" && args.size() >= 2) {
            const TestAttempt* a = db.findTestAttempt(args[1]);
            if (!a) return fail("no test attempt " + args[1]);
            printResult(*a);
            std::string pdf = opt("--pdf");
            if (!pdf.empty()) {
                if (!db.exportTestPdf(a->id, pdf)) return fail("cannot write " + pdf);
                std::printf("wrote %s\n", pdf.c_str());
            }
            return 0;
        }
        if (cmd == "export-tests" && args.size() >= 2) {
            if (!db.exportTestsCsv(args[1], opt("--trainee"))) return fail("cannot write " + args[1]);
            std::printf("wrote %s\n", args[1].c_str());
            return 0;
        }
        if (cmd == "signoff-level" && args.size() >= 3) {
            if (!db.signOffLevel(args[1], args[2], opt("--comment"), &err)) return fail(err);
            std::printf("level %s signed off for %s; level now %s\n", args[2].c_str(), args[1].c_str(), db.findTrainee(args[1])->level.c_str());
            return 0;
        }
        if (cmd == "override" && args.size() >= 3) {
            if (!db.overrideLesson(args[1], args[2], opt("--reason"), &err)) return fail(err);
            std::printf("override recorded: %s may take %s\n", args[1].c_str(), args[2].c_str());
            return 0;
        }
        if (cmd == "add-trainee" && args.size() >= 2) {
            Trainee t;
            if (const Trainee* e = db.findTrainee(args[1])) t = *e;
            t.id = args[1];
            t.rank = opt("--rank", t.rank); t.name = opt("--name", t.name); t.unit = opt("--unit", t.unit);
            t.course = opt("--course", t.course); t.level = opt("--level", t.level); t.notes = opt("--notes", t.notes);
            if (!db.saveTrainee(t, &err)) return fail(err);
            std::printf("saved %s\n", t.displayName().c_str());
        } else if (cmd == "list") {
            std::printf("%-16s %-6s %-28s %-16s %-12s %s\n", "ID", "Rank", "Name", "Unit", "Level", "Sessions (passed)");
            for (auto& t : db.trainees()) {
                auto h = db.sessionsFor(t.id);
                int p = 0; for (auto* s : h) p += s->passed;
                std::printf("%-16s %-6s %-28s %-16s %-12s %zu (%d)%s\n", t.id.c_str(), t.rank.c_str(), t.name.c_str(), t.unit.c_str(), t.level.c_str(),
                            h.size(), p, t.active ? "" : "  [inactive]");
            }
        } else if (cmd == "history" && args.size() >= 2) {
            const Trainee* t = db.findTrainee(args[1]);
            if (!t) { std::fprintf(stderr, "error: no trainee %s\n", args[1].c_str()); return 1; }
            std::printf("%s  unit %s  course %s  level %s\n\nLesson progress:\n", t->displayName().c_str(), t->unit.c_str(), t->course.c_str(), t->level.c_str());
            for (auto& p : db.progress(t->id))
                std::printf("  %-34s tries %d  passes %d  best %5.1f  latest %5.1f  %s\n", p.lesson.c_str(), p.attempts, p.passes, p.bestScore, p.lastScore,
                            p.passes ? "PASSED" : "not yet passed");
            std::printf("\nSessions (newest first):\n");
            for (auto* s : db.sessionsFor(t->id))
                std::printf("  %s  %-28s %-14s %5.1f/%-3.0f %s  crit %d  replay %s  [%s]\n", s->startedAt.c_str(), s->lesson.c_str(), s->vehicle.c_str(), s->score,
                            s->passMark, s->passed ? "PASS" : "FAIL", s->criticalErrors,
                            s->verified < 0 ? "not checked" : s->verified ? "verified" : "MISMATCH", s->id.c_str());
        } else if (cmd == "import" && args.size() >= 2) {
            std::string trainee = opt("--trainee");
            if (trainee.empty() || !db.findTrainee(trainee)) { std::fprintf(stderr, "error: --trainee must name an existing trainee (add-trainee first)\n"); return 1; }
            Json report = Json::loadFile(args[1]);
            Json recording;
            std::string rp = opt("--replay");
            if (rp.empty()) {   // ids_viewer writes <base>_report.json next to <base>_replay.json
                std::string r = args[1];
                auto k = r.rfind("_report.json");
                if (k != std::string::npos) { std::string cand = r.substr(0, k) + "_replay.json"; if (FILE* f = std::fopen(cand.c_str(), "rb")) { std::fclose(f); rp = cand; } }
            }
            if (!rp.empty()) recording = Json::loadFile(rp);
            if (report.has("report") && report.has("inputs")) { recording = report; report = Json(recording["report"]); }   // given a replay file
            Json info;
            std::string lessonId = report.get("lesson", "");
            try {
                Json lj = Json::loadFile(dataDir + "/lessons/" + lessonId + ".json");
                info = Json::object(); info["title"] = lj.get("title", ""); info["level"] = lj.get("level", "");
                std::string veh = lj.get("vehicle", "");
                Json vj = Json::loadFile(dataDir + "/" + veh);
                info["vehicle"] = vj.get("id", ""); info["vehicle_name"] = vj.get("name", "");
            } catch (const std::exception&) {}
            SessionRecord r = SessionRecord::fromReport(report, recording, info);
            r.traineeId = trainee; r.instructor = opt("--instructor"); r.remarks = opt("--remarks"); r.station = "imported";
            std::string id = db.addSession(r, recording, &err);
            if (id.empty()) return fail(err);
            std::printf("imported %s (score %.1f, %s)%s\n", id.c_str(), r.score, r.passed ? "PASS" : "FAIL", recording.isObject() ? " with replay" : "");
            std::string test = opt("--test");
            if (!test.empty()) {
                if (!db.recordTestPart(test, id, &err)) return fail("imported, but not added to test " + test + ": " + err);
                printResult(*db.findTestAttempt(test));
            }
        } else if (cmd == "verify" && args.size() >= 2) {
            int bad = 0;
            std::vector<SessionRecord> todo;
            for (auto& s : db.sessions()) if (args[1] == "all" || s.id == args[1]) todo.push_back(s);
            if (todo.empty()) { std::fprintf(stderr, "error: no such session\n"); return 1; }
            for (auto& s : todo) {
                Json rec = db.loadRecording(s);
                if (!rec.isObject()) { std::printf("%-60s no replay stored\n", s.id.c_str()); continue; }
                ReplayPlayer p;
                if (!p.load(rec, dataDir, &err)) { std::printf("%-60s cannot load: %s\n", s.id.c_str(), err.c_str()); ++bad; continue; }
                while (p.step(2000)) {}
                bool ok = p.hashMatches() && std::fabs(p.report()["score"].num() - s.score) < 1e-9;
                SessionRecord u = s; u.verified = ok ? 1 : 0; db.updateSession(u);
                std::printf("%-60s %s (hash %s)\n", s.id.c_str(), ok ? "MATCH" : "MISMATCH", p.replayHash().c_str());
                bad += !ok;
            }
            return bad ? 1 : 0;
        } else if (cmd == "debrief" && args.size() >= 2) {
            const SessionRecord* s = db.findSession(args[1]);
            if (!s) return fail("no such session " + args[1]);
            std::vector<ReplaySample> path;
            Json rec = db.loadRecording(*s);
            ReplayPlayer p;
            if (rec.isObject() && p.load(rec, dataDir, &err)) { while (p.step(2000)) {} path = p.samples(); }
            else std::fprintf(stderr, "note: %s; no positions\n", rec.isObject() ? ("cannot replay: " + err).c_str() : "no replay stored");
            Debrief d = buildDebrief(*s, path.empty() ? nullptr : &path);
            std::printf("%s  %s  score %.1f %s\n%d faults (%d critical, %.0f points), %d notes\n", s->id.c_str(), s->traineeId.c_str(), s->score,
                        s->passed ? "PASS" : "FAIL", d.faultCount, d.criticalCount, d.penaltyTotal, d.noteCount);
            for (auto& it : d.items) {
                std::string no = it.number ? std::to_string(it.number) : it.noteId;
                std::printf("  %-4s %7.1f s  %-13s %s%s%s\n", no.c_str(), it.t, it.kindLabel(), it.text.c_str(),
                            it.hasAudio ? "  [voice]" : "", it.havePos ? "" : "  (no position)");
            }
            std::string pdf = opt("--pdf");
            if (!pdf.empty()) {
                if (!exportDebriefPdf(*s, d, path, db.findTrainee(s->traineeId), pdf)) return fail("cannot write " + pdf);
                std::printf("wrote %s\n", pdf.c_str());
            }
        } else if (cmd == "debrief-note" && args.size() >= 3) {
            std::string wavFile = opt("--wav"), text, wav;
            if (args.size() >= 4 && args[3] != "--wav") text = args[3];
            if (!wavFile.empty()) {
                std::ifstream f(wavFile, std::ios::binary);
                if (!f) return fail("cannot read " + wavFile);
                std::ostringstream o; o << f.rdbuf(); wav = o.str();
            }
            std::string id = db.addDebriefNote(args[1], std::atof(args[2].c_str()), text, wav, &err);
            if (id.empty()) return fail(err);
            std::printf("added debrief note %s\n", id.c_str());
        } else if (cmd == "debrief-remove" && args.size() >= 3) {
            if (!db.removeDebriefNote(args[1], args[2], &err)) return fail(err);
            std::printf("removed %s\n", args[2].c_str());
        } else if (cmd == "export-csv" && args.size() >= 2) {
            if (!db.exportCsv(args[1], opt("--trainee"))) { std::fprintf(stderr, "error: cannot write %s\n", args[1].c_str()); return 1; }
            std::printf("wrote %s\n", args[1].c_str());
        } else if (cmd == "export-events" && args.size() >= 2) {
            if (!db.exportEventsCsv(args[1], opt("--trainee"))) { std::fprintf(stderr, "error: cannot write %s\n", args[1].c_str()); return 1; }
            std::printf("wrote %s\n", args[1].c_str());
        } else if ((cmd == "export-html" || cmd == "export-pdf") && args.size() >= 3) {
            bool ok = cmd == "export-html" ? db.exportHtml(args[1], args[2]) : db.exportPdf(args[1], args[2]);
            if (!ok) { std::fprintf(stderr, "error: unknown trainee or cannot write %s\n", args[2].c_str()); return 1; }
            std::printf("wrote %s\n", args[2].c_str());
        } else { usage(); return 2; }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
    return 0;
}
