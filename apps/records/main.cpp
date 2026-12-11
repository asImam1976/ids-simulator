// ids_records - trainee records from the command line: add trainees, import sessions saved by a
// driver station, list history and progress, export CSV/HTML/PDF and verify stored replays.
// The graphical instructor station (ids_instructor) uses the same records folder.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "ids/records.h"
#include "ids/replay_player.h"

using namespace ids;

static void usage() {
    std::puts(
        "ids_records - IDS trainee records\n"
        "\n"
        "  ids_records [--db DIR] [--data DIR] COMMAND ...      (defaults: --db records --data data)\n"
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
        "  export-pdf ID FILE                      trainee record as PDF\n");
}

int main(int argc, char** argv) {
    std::string dbDir = "records", dataDir = "data";
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--db" && i + 1 < argc) dbDir = argv[++i];
        else if (a == "--data" && i + 1 < argc) dataDir = argv[++i];
        else if (a == "-h" || a == "--help") { usage(); return 0; }
        else args.push_back(a);
    }
    if (args.empty()) { usage(); return 2; }
    auto opt = [&](const std::string& name, const std::string& def = "") -> std::string {
        for (std::size_t i = 0; i + 1 < args.size(); ++i) if (args[i] == name) return args[i + 1];
        return def;
    };
    RecordsDb db;
    std::string err;
    if (!db.open(dbDir, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    const std::string cmd = args[0];
    try {
        if (cmd == "add-trainee" && args.size() >= 2) {
            Trainee t;
            if (const Trainee* e = db.findTrainee(args[1])) t = *e;
            t.id = args[1];
            t.rank = opt("--rank", t.rank); t.name = opt("--name", t.name); t.unit = opt("--unit", t.unit);
            t.course = opt("--course", t.course); t.level = opt("--level", t.level); t.notes = opt("--notes", t.notes);
            if (!db.saveTrainee(t, &err)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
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
            if (id.empty()) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
            std::printf("imported %s (score %.1f, %s)%s\n", id.c_str(), r.score, r.passed ? "PASS" : "FAIL", recording.isObject() ? " with replay" : "");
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
