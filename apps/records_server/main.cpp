// ids_records_server - shared trainee records for several instructor stations.
//
// Run it on one PC (the records PC). It keeps the normal records folder (trainees, sessions, replays,
// accounts, audit log) and answers instructor stations and ids_records over TCP (default port 9300).
// Instructor stations then open the records with --records ids://HOST[:PORT] instead of a folder, so
// every station sees the same trainees, sessions and sign-offs. The server checks every change against
// the logged-in user's role. Create the first administrator on this PC before starting it:
//
//   ids_records --db records add-user admin --role admin --name "Records admin"
//   ids_records_server --records records --data data --port 9300
#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <string>
#include "ids/records.h"

using namespace ids;

static std::atomic<bool> gRun{true};
static void onSignal(int) { gRun = false; }

static void logLine(const std::string& s) {
    char b[32]; std::time_t now = std::time(nullptr);
    std::strftime(b, sizeof b, "%Y-%m-%d %H:%M:%S", std::localtime(&now));
    std::printf("%s  %s\n", b, s.c_str());
    std::fflush(stdout);
}

int main(int argc, char** argv) {
    std::string records = "records", data = "data", bind = "0.0.0.0";
    int port = RecordsServer::kDefaultPort;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "--records") records = next();
        else if (a == "--data") data = next();
        else if (a == "--port") port = std::atoi(next().c_str());
        else if (a == "--bind") bind = next();
        else {
            std::printf("usage: ids_records_server [--records DIR] [--data DIR] [--port N] [--bind ADDRESS]\n"
                        "Defaults: --records records --data data --port %d --bind 0.0.0.0\n"
                        "Instructor stations connect with: ids_instructor --records ids://THIS_PC:%d\n", RecordsServer::kDefaultPort, RecordsServer::kDefaultPort);
            return a == "-h" || a == "--help" ? 0 : 2;
        }
    }
    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);
    RecordsServer server;
    server.log = logLine;
    std::string err;
    if (!server.start(records, data, port, &err, bind)) { std::fprintf(stderr, "error: %s\n", err.c_str()); return 1; }
    RecordsDb& db = server.db();
    logLine("IDS records server on " + bind + ":" + std::to_string(port) + ", records folder " + records);
    logLine(std::to_string(db.trainees().size()) + " trainees, " + std::to_string(db.sessions().size()) + " sessions, " +
            std::to_string(db.users().size()) + " accounts, " + std::to_string(db.syllabi().size()) + " syllabus file(s)");
    if (db.needsSetup())
        logLine("WARNING: no accounts yet. Until an administrator is created (ids_records --db " + records +
                " add-user NAME --role admin) anyone on the network can change the records.");
    while (gRun) server.poll(250);
    logLine("stopped");
    return 0;
}
