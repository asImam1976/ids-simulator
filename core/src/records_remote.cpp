// Shared records server (RecordsServer) and the client side of RecordsDb ("ids://HOST:PORT").
//
// Frames are length-prefixed JSON over TCP (net.h). A connection starts with "hello", which returns a
// random nonce. Log-in is challenge-response: the client asks for the user's salt, derives the PBKDF2
// key from the password locally and sends HMAC(key, nonce). The password never leaves the instructor's
// PC, and a captured log-in cannot be replayed on another connection. New passwords travel as a
// salted key, not as text. Traffic is not encrypted: keep the server on the training network.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include "ids/crypto.h"
#include "ids/debrief.h"
#include "ids/net.h"
#include "ids/records.h"

namespace fs = std::filesystem;

namespace ids {

static const char* kProto = "ids-records-1";

class RecordsClient {
public:
    std::string host;
    int port = RecordsServer::kDefaultPort;
    TcpConnection conn;
    std::string nonce, epoch;
    std::string user, key;   // remembered after log-in (raw PBKDF2 key, not the password) to re-authenticate after a drop

    bool connect(std::string* error) {
        if (!conn.connect(host, port, 4000, error)) return false;
        Json h = Json::object(); h["op"] = "hello"; h["proto"] = kProto;
        Json rep;
        if (!exchange(h, &rep, error)) { conn.close(); return false; }
        nonce = fromHex(rep.get("nonce", ""));
        epoch = rep.get("epoch", "");
        if (!user.empty() && !key.empty()) {
            Json l = Json::object(); l["op"] = "login"; l["user"] = user; l["proof"] = toHex(hmacSha256(key, nonce));
            if (!exchange(l, &rep, error)) { conn.close(); return false; }
        }
        return true;
    }
    bool exchange(const Json& req, Json* reply, std::string* error) {
        if (!conn.sendFrame(req.dump())) { if (error) *error = "connection to records server lost"; conn.close(); return false; }
        std::string f;
        int r = conn.recvFrame(f, 30000);
        if (r != 1) { if (error) *error = r == 0 ? "records server did not answer" : "connection to records server lost"; conn.close(); return false; }
        Json j;
        try { j = Json::parse(f); } catch (const std::exception&) { if (error) *error = "bad reply from records server"; return false; }
        if (!j.getBool("ok", false)) { if (error) *error = j.get("error", "refused by records server"); if (reply) *reply = j; return false; }
        if (reply) *reply = j;
        return true;
    }
    // One retry after reconnecting, for a dropped connection (server restart, network blip).
    bool call(const Json& req, Json* reply, std::string* error) {
        std::string e;
        if (!conn.valid() && !connect(&e)) { if (error) *error = e; return false; }
        if (exchange(req, reply, &e)) return true;
        if (conn.valid()) { if (error) *error = e; return false; }   // a refusal, not a dropped link
        if (!connect(&e)) { if (error) *error = e; return false; }
        return exchange(req, reply, error);
    }
};

// ------------------------------------------------------------------ RecordsDb client side

RecordsDb::RecordsDb() = default;
RecordsDb::~RecordsDb() = default;
void RecordsDb::closeRemote() { client_.reset(); }

bool RecordsDb::openRemote(const std::string& url, std::string* error) {
    std::string hp = url.substr(6);
    while (!hp.empty() && hp.back() == '/') hp.pop_back();
    auto c = std::make_unique<RecordsClient>();
    auto k = hp.rfind(':');
    if (k != std::string::npos) { c->port = std::atoi(hp.substr(k + 1).c_str()); hp = hp.substr(0, k); }
    c->host = hp;
    if (c->host.empty() || c->port <= 0) { if (error) *error = "bad records server address " + url; return false; }
    if (!c->connect(error)) return false;
    client_ = std::move(c);
    remoteRev_ = 0; remoteEpoch_ = client_->epoch;
    return sync(error);
}

bool RecordsDb::remoteCall(Json req, Json* reply, std::string* error) {
    if (!client_) { if (error) *error = "not connected"; return false; }
    return client_->call(req, reply, error);
}

void RecordsDb::applyChanges(const Json& ch) {
    bool full = ch.getBool("full", false);
    if (full) { trainees_.clear(); sessions_.clear(); attempts_.clear(); }
    for (auto& tj : ch["trainees"].items()) {
        Trainee t = Trainee::fromJson(tj);
        auto it = std::find_if(trainees_.begin(), trainees_.end(), [&](const Trainee& e) { return e.id == t.id; });
        if (it != trainees_.end()) *it = t; else trainees_.push_back(t);
    }
    for (auto& sj : ch["sessions"].items()) {
        SessionRecord s = SessionRecord::fromJson(sj);
        auto it = std::find_if(sessions_.begin(), sessions_.end(), [&](const SessionRecord& e) { return e.id == s.id; });
        if (it != sessions_.end()) *it = s; else sessions_.push_back(s);
    }
    for (auto& aj : ch["tests"].items()) {
        TestAttempt a = TestAttempt::fromJson(aj);
        auto it = std::find_if(attempts_.begin(), attempts_.end(), [&](const TestAttempt& e) { return e.id == a.id; });
        if (it != attempts_.end()) *it = a; else attempts_.push_back(a);
    }
    std::stable_sort(attempts_.begin(), attempts_.end(), [](const TestAttempt& a, const TestAttempt& b) { return a.id < b.id; });
    std::sort(trainees_.begin(), trainees_.end(), [](const Trainee& a, const Trainee& b) { return a.id < b.id; });
    std::stable_sort(sessions_.begin(), sessions_.end(), [](const SessionRecord& a, const SessionRecord& b) { return a.id < b.id; });
    if (ch["users"].isArray()) {
        users_.clear();
        for (auto& u : ch["users"].items()) users_.push_back(UserAccount::fromJson(u));
    }
    remoteRev_ = static_cast<std::uint64_t>(ch.get("rev", 0.0));
}

bool RecordsDb::sync(std::string* error) {
    if (!client_) return true;
    Json req = Json::object(); req["op"] = "sync"; req["since"] = static_cast<double>(remoteRev_); req["epoch"] = remoteEpoch_;
    Json rep;
    if (!client_->call(req, &rep, error)) return false;
    if (rep.get("epoch", "") != remoteEpoch_ || client_->epoch != remoteEpoch_) {
        // the server restarted: its revision numbers start again, so fetch everything
        remoteEpoch_ = rep.get("epoch", "");
        client_->epoch = remoteEpoch_;
        if (!rep["changes"].getBool("full", false)) {
            req["since"] = 0.0; req["epoch"] = remoteEpoch_;
            if (!client_->call(req, &rep, error)) return false;
        }
    }
    applyChanges(rep["changes"]);
    return true;
}

bool RecordsDb::loginRemote(const std::string& username, const std::string& password, std::string* error) {
    actor_.clear(); client_->user.clear(); client_->key.clear();
    if (!client_->conn.valid() && !client_->connect(error)) return false;
    Json req = Json::object(); req["op"] = "salt"; req["user"] = username;
    Json rep;
    if (!client_->call(req, &rep, error)) return false;
    if (rep.getBool("needs_setup", false)) { if (error) *error = "the records server has no accounts yet: create the first administrator on the server PC"; return false; }
    std::string key = pbkdf2Sha256(password, fromHex(rep.get("salt", "")), static_cast<int>(rep.get("iterations", 0.0)));
    req = Json::object(); req["op"] = "login"; req["user"] = username; req["proof"] = toHex(hmacSha256(key, client_->nonce));
    if (!client_->call(req, &rep, error)) return false;
    UserAccount u = UserAccount::fromJson(rep["user"]);
    actor_ = u.username;
    client_->user = u.username; client_->key = key;
    remoteRev_ = 0;   // full refresh with the rights of this user
    return sync(error);
}

void RecordsDb::logoutRemote() {
    Json req = Json::object(); req["op"] = "logout";
    client_->call(req, nullptr, nullptr);
    client_->user.clear(); client_->key.clear();
}

bool RecordsDb::setPasswordRemote(const std::string& username, const Credentials& c, const std::string& currentPassword, std::string* error) {
    Json req = Json::object(); req["op"] = "set_password"; req["user"] = username; req["credentials"] = c.toJson();
    if (!actor_.empty() && UserAccount::validUsername(username) && findUser(username) && findUser(username)->username == actor_) {
        Json s = Json::object(); s["op"] = "salt"; s["user"] = username;
        Json rep;
        if (!client_->call(s, &rep, error)) return false;
        std::string oldKey = pbkdf2Sha256(currentPassword, fromHex(rep.get("salt", "")), static_cast<int>(rep.get("iterations", 0.0)));
        req["current_proof"] = toHex(hmacSha256(oldKey, client_->nonce));
        if (!remoteCall(req, nullptr, error)) return false;
        client_->key = fromHex(c.key);   // re-authenticate with the new password after a drop
        return true;
    }
    return remoteCall(req, nullptr, error);
}

// ------------------------------------------------------------------ server

struct RecordsServer::Client {
    std::unique_ptr<TcpConnection> conn;
    std::string nonce, user;
    bool hello = false;
};

RecordsServer::RecordsServer() = default;
RecordsServer::~RecordsServer() { stop(); }
int RecordsServer::clientCount() const { return static_cast<int>(clients_.size()); }

bool RecordsServer::start(const std::string& recordsDir, const std::string& dataDir, int port, std::string* error, const std::string& bindAddress) {
    if (RecordsDb::isServerUrl(recordsDir)) { if (error) *error = "the server needs a records folder, not a server address"; return false; }
    if (!db_.open(recordsDir, error)) return false;
    std::vector<std::string> problems;
    db_.loadSyllabi(dataDir, &problems);
    db_.loadTests(dataDir, &problems);
    for (auto& p : problems) if (log) log("syllabus/test problem: " + p);
    listener_ = std::make_unique<TcpListener>();
    if (!listener_->listen(port, bindAddress)) { if (error) *error = "cannot listen on TCP port " + std::to_string(port) + " (in use?)"; listener_.reset(); return false; }
    secret_ = randomBytes(32);
    epoch_ = toHex(randomBytes(8));
    return true;
}

void RecordsServer::stop() { clients_.clear(); listener_.reset(); }

void RecordsServer::poll(int timeoutMs) {
    if (!listener_) return;
    std::vector<long long> fds{listener_->fd()};
    for (auto& c : clients_) fds.push_back(c->conn->fd());
    std::vector<bool> ready;
    if (waitReadable(fds, timeoutMs, ready) <= 0) return;
    if (ready[0]) {
        std::string peer;
        for (long long fd; (fd = listener_->accept(&peer)) >= 0;) {
            auto c = std::make_unique<Client>();
            c->conn = std::make_unique<TcpConnection>(fd);
            c->conn->peer = peer;
            c->nonce = randomBytes(16);
            if (log) log("connection from " + peer);
            clients_.push_back(std::move(c));
        }
    }
    for (std::size_t i = 0; i < clients_.size(); ++i) {
        Client& c = *clients_[i];
        bool alive = true;
        if (i + 1 < ready.size() && ready[i + 1]) alive = c.conn->pump();
        std::string frame;
        while (alive && c.conn->popFrame(frame)) {
            Json reply;
            try {
                Json req = Json::parse(frame);
                db_.actAs(c.user);
                reply = handle(c, req);
            } catch (const std::exception& ex) {
                reply = Json::object(); reply["ok"] = false; reply["error"] = std::string("bad request: ") + ex.what();
            }
            db_.actAs("");
            if (!c.conn->sendFrame(reply.dump())) alive = false;
        }
        if (!alive) {
            if (log) log("disconnected " + c.conn->peer + (c.user.empty() ? "" : " (" + c.user + ")"));
            clients_.erase(clients_.begin() + static_cast<long>(i));
            --i;
        }
    }
}

Json RecordsServer::handle(Client& c, const Json& req) {
    Json r = Json::object();
    r["ok"] = true;
    std::string op = req.get("op", ""), err;
    auto fail = [&](const std::string& e) { Json f = Json::object(); f["ok"] = false; f["error"] = e; return f; };
    if (op == "hello") {
        if (req.get("proto", "") != kProto) return fail("this records server speaks " + std::string(kProto) + "; update the instructor station");
        c.hello = true; c.nonce = randomBytes(16); c.user.clear();
        r["nonce"] = toHex(c.nonce); r["epoch"] = epoch_; r["proto"] = kProto; r["needs_setup"] = db_.needsSetup();
        return r;
    }
    if (!c.hello) return fail("say hello first");
    if (op == "salt") {
        const UserAccount* u = db_.findUser(req.get("user", ""));
        r["needs_setup"] = db_.needsSetup();
        // an unknown name gets a stable made-up salt, so the reply does not reveal which names exist
        r["salt"] = u ? u->cred.salt : toHex(hmacSha256(secret_, req.get("user", ""))).substr(0, 32);
        r["iterations"] = u ? u->cred.iterations : Credentials::kDefaultIterations;
        return r;
    }
    if (op == "login") {
        c.user.clear();
        if (!db_.checkLoginProof(req.get("user", ""), c.nonce, req.get("proof", ""), &err)) return fail(err);
        c.user = db_.currentUser()->username;
        r["user"] = db_.currentUser()->toJson(false);
        if (log) log("login " + c.user + " from " + c.conn->peer);
        return r;
    }
    if (op == "logout") { if (!c.user.empty()) { db_.audit("logout", c.user); } c.user.clear(); return r; }
    if (op == "sync") {
        std::uint64_t since = req.get("epoch", "") == epoch_ ? static_cast<std::uint64_t>(req.get("since", 0.0)) : 0;
        r["epoch"] = epoch_;
        if (c.user.empty() && !db_.needsSetup()) {   // before log-in only the account list (for the log-in screen) is shared
            Json ch = Json::object(); ch["rev"] = 0.0; ch["full"] = true; ch["trainees"] = Json::array(); ch["sessions"] = Json::array();
            Json us = Json::array(); for (auto& u : db_.users()) if (u.active) { Json p = Json::object(); p["username"] = u.username; p["rank"] = u.rank; p["name"] = u.name; p["role"] = u.role; us.push(p); }
            ch["users"] = us;
            r["changes"] = ch;
            return r;
        }
        r["changes"] = db_.changesSince(since);
        return r;
    }
    if (c.user.empty() && !db_.needsSetup()) return fail("log in first");
    if (op == "recording") {
        const SessionRecord* s = db_.findSession(req.get("id", ""));
        if (!s) return fail("no such session");
        r["recording"] = db_.loadRecording(*s);
        return r;
    }
    if (op == "save_trainee") { if (!db_.saveTrainee(Trainee::fromJson(req["trainee"]), &err)) return fail(err); return r; }
    if (op == "add_session") {
        std::string id = db_.addSession(SessionRecord::fromJson(req["session"]), req["recording"], &err);
        if (id.empty()) return fail(err);
        r["id"] = id;
        return r;
    }
    if (op == "update_session") { if (!db_.updateSession(SessionRecord::fromJson(req["session"]), &err)) return fail(err); return r; }
    if (op == "add_debrief_note") {
        std::string wav;
        if (!req.get("audio", "").empty() && !base64Decode(req.get("audio", ""), &wav)) return fail("bad voice note data");
        std::string id = db_.addDebriefNote(req.get("session", ""), req.get("t", 0.0), req.get("text", ""), wav, &err);
        if (id.empty()) return fail(err);
        r["id"] = id;
        return r;
    }
    if (op == "remove_debrief_note") { if (!db_.removeDebriefNote(req.get("session", ""), req.get("id", ""), &err)) return fail(err); return r; }
    if (op == "debrief_audio") {
        std::string wav = db_.loadDebriefAudio(req.get("session", ""), req.get("id", ""));
        if (wav.empty()) return fail("no such voice note");
        r["audio"] = base64Encode(wav);
        return r;
    }
    if (op == "signoff_session") { if (!db_.signOffSession(req.get("id", ""), req.getBool("approve", false), req.get("comment", ""), &err)) return fail(err); return r; }
    if (op == "signoff_level") { if (!db_.signOffLevel(req.get("trainee", ""), req.get("level", ""), req.get("comment", ""), &err)) return fail(err); return r; }
    if (op == "override_lesson") { if (!db_.overrideLesson(req.get("trainee", ""), req.get("lesson", ""), req.get("reason", ""), &err)) return fail(err); return r; }
    if (op == "start_test") {
        std::string id = db_.startTest(req.get("trainee", ""), req.get("test", ""), req.get("station", ""), &err);
        if (id.empty()) return fail(err);
        r["id"] = id;
        return r;
    }
    if (op == "test_part") { if (!db_.recordTestPart(req.get("id", ""), req.get("session", ""), &err)) return fail(err); return r; }
    if (op == "abandon_test") { if (!db_.abandonTest(req.get("id", ""), req.get("reason", ""), &err)) return fail(err); return r; }
    if (op == "add_user") {
        if (db_.needsSetup()) return fail("create the first administrator on the server PC (ids_records add-user)");
        if (!db_.addUser(UserAccount::fromJson(req["user"]), Credentials::fromJson(req["credentials"]), &err)) return fail(err);
        return r;
    }
    if (op == "update_user") { if (!db_.updateUser(UserAccount::fromJson(req["user"]), &err)) return fail(err); return r; }
    if (op == "set_password") {
        std::string target = req.get("user", "");
        bool currentOk = false;
        if (const UserAccount* u = db_.findUser(target); u && u->username == c.user)
            currentOk = constantTimeEquals(hmacSha256(fromHex(u->cred.key), c.nonce), fromHex(req.get("current_proof", "")));
        if (!db_.setPasswordChecked(target, Credentials::fromJson(req["credentials"]), currentOk, &err)) return fail(err);
        return r;
    }
    if (op == "audit") {
        auto entries = db_.auditLog(static_cast<std::size_t>(std::clamp(req.get("max", 500.0), 1.0, 5000.0)), &err);
        if (!err.empty()) return fail(err);
        Json a = Json::array(); for (auto& e : entries) a.push(e);
        r["entries"] = a;
        return r;
    }
    return fail("unknown request " + op);
}

}  // namespace ids
