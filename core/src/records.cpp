#include "ids/records.h"
#include "ids/crypto.h"
#include "ids/net.h"
#include "pdf_doc.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

namespace fs = std::filesystem;

namespace ids {

// ------------------------------------------------------------------ helpers

std::string RecordsDb::nowLocal() {
    char b[32]; std::time_t now = std::time(nullptr);
    std::strftime(b, sizeof b, "%Y-%m-%d %H:%M:%S", std::localtime(&now));
    return b;
}

static std::string fmt(const char* f, double v) { char b[64]; std::snprintf(b, sizeof b, f, v); return b; }

static bool atomicWrite(const std::string& path, const std::string& content, std::string* error) {
    std::string tmp = path + ".tmp";
    {
        std::ofstream o(tmp, std::ios::binary);
        if (!o) { if (error) *error = "cannot write " + tmp; return false; }
        o << content;
        if (!o) { if (error) *error = "write failed: " + tmp; return false; }
    }
    std::error_code ec;
    fs::rename(tmp, path, ec);
    if (ec) {  // Windows cannot rename over an existing file on some filesystems
        fs::remove(path, ec); ec.clear();
        fs::rename(tmp, path, ec);
        if (ec) { if (error) *error = "cannot replace " + path + ": " + ec.message(); return false; }
    }
    return true;
}

static std::string safeToken(const std::string& s) {
    std::string o;
    for (char c : s) o += (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-') ? c : '-';
    return o.empty() ? "x" : o;
}

static std::string csvField(const std::string& s) {
    bool q = s.find_first_of(",\"\n\r") != std::string::npos;
    if (!q) return s;
    std::string o = "\"";
    for (char c : s) { if (c == '"') o += '"'; o += c; }
    return o + "\"";
}

static std::string html(const std::string& s) {
    std::string o;
    for (char c : s) {
        switch (c) {
            case '&': o += "&amp;"; break;
            case '<': o += "&lt;"; break;
            case '>': o += "&gt;"; break;
            case '"': o += "&quot;"; break;
            default: o += c;
        }
    }
    return o;
}

// ------------------------------------------------------------------ Trainee

Json Trainee::toJson() const {
    Json j = Json::object();
    j["id"] = id; j["rank"] = rank; j["name"] = name; j["unit"] = unit; j["course"] = course;
    j["level"] = level; j["notes"] = notes; j["created_at"] = createdAt; j["active"] = active;
    j["syllabus"] = syllabus; j["level_signoffs"] = levelSignoffs; j["overrides"] = overrides;
    return j;
}

Trainee Trainee::fromJson(const Json& j) {
    Trainee t;
    t.id = j.get("id", ""); t.rank = j.get("rank", ""); t.name = j.get("name", ""); t.unit = j.get("unit", "");
    t.course = j.get("course", ""); t.level = j.get("level", "basic"); t.notes = j.get("notes", "");
    t.createdAt = j.get("created_at", ""); t.active = j.getBool("active", true);
    t.syllabus = j.get("syllabus", "");
    if (j["level_signoffs"].isArray()) t.levelSignoffs = j["level_signoffs"];
    if (j["overrides"].isArray()) t.overrides = j["overrides"];
    return t;
}

std::string Trainee::displayName() const {
    std::string s = rank.empty() ? name : rank + " " + name;
    if (s.empty()) return id;
    return s + " (" + id + ")";
}

// ------------------------------------------------------------------ SessionRecord

Json SessionRecord::toJson() const {
    Json j = Json::object();
    j["format"] = "ids-session-record-1";
    j["id"] = id; j["trainee_id"] = traineeId; j["instructor"] = instructor; j["station"] = station;
    j["started_at"] = startedAt; j["saved_at"] = savedAt;
    j["lesson"] = lesson; j["lesson_title"] = lessonTitle; j["level"] = level;
    j["vehicle"] = vehicle; j["vehicle_name"] = vehicleName;
    j["score"] = score; j["pass_mark"] = passMark; j["passed"] = passed; j["finished"] = finished;
    j["critical_errors"] = criticalErrors; j["penalty_events"] = penaltyEvents; j["finish_reason"] = finishReason;
    j["events"] = events; j["metrics"] = metrics; j["notes"] = notes; j["remarks"] = remarks;
    if (debrief.isArray() && debrief.size()) j["debrief"] = debrief;
    j["replay_file"] = replayFile; j["state_hash"] = stateHash; j["verified"] = verified;
    j["instructor_id"] = instructorId;
    Json so = Json::object();
    so["status"] = signoff; so["by"] = signoffBy; so["by_name"] = signoffName; so["at"] = signoffAt; so["comment"] = signoffComment;
    j["signoff"] = so;
    if (!testAttempt.empty()) j["test_attempt"] = testAttempt;
    return j;
}

SessionRecord SessionRecord::fromJson(const Json& j) {
    SessionRecord r;
    r.id = j.get("id", ""); r.traineeId = j.get("trainee_id", ""); r.instructor = j.get("instructor", ""); r.station = j.get("station", "");
    r.startedAt = j.get("started_at", ""); r.savedAt = j.get("saved_at", "");
    r.lesson = j.get("lesson", ""); r.lessonTitle = j.get("lesson_title", ""); r.level = j.get("level", "");
    r.vehicle = j.get("vehicle", ""); r.vehicleName = j.get("vehicle_name", "");
    r.score = j.get("score", 0.0); r.passMark = j.get("pass_mark", 70.0); r.passed = j.getBool("passed", false);
    r.finished = j.getBool("finished", false);
    r.criticalErrors = static_cast<int>(j.get("critical_errors", 0.0)); r.penaltyEvents = static_cast<int>(j.get("penalty_events", 0.0));
    r.finishReason = j.get("finish_reason", "");
    if (j["events"].isArray()) r.events = j["events"];
    if (j["metrics"].isObject()) r.metrics = j["metrics"];
    if (j["notes"].isArray()) r.notes = j["notes"];
    if (j["debrief"].isArray()) r.debrief = j["debrief"];
    r.remarks = j.get("remarks", ""); r.replayFile = j.get("replay_file", ""); r.stateHash = j.get("state_hash", "");
    r.verified = static_cast<int>(j.get("verified", -1.0));
    r.instructorId = j.get("instructor_id", "");
    const Json& so = j["signoff"];
    r.signoff = so.get("status", ""); r.signoffBy = so.get("by", ""); r.signoffName = so.get("by_name", "");
    r.signoffAt = so.get("at", ""); r.signoffComment = so.get("comment", "");
    r.testAttempt = j.get("test_attempt", "");
    return r;
}

SessionRecord SessionRecord::fromReport(const Json& report, const Json& recording, const Json& info) {
    SessionRecord r;
    r.lesson = report.get("lesson", "");
    r.score = report.get("score", 0.0); r.passMark = report.get("pass_mark", 70.0);
    r.passed = report.getBool("passed", false); r.finished = report.getBool("finished", false);
    r.finishReason = report.get("finish_reason", "");
    if (report["events"].isArray()) r.events = report["events"];
    if (report["metrics"].isObject()) r.metrics = report["metrics"];
    for (auto& e : r.events.items()) {
        if (e.getBool("critical", false)) ++r.criticalErrors;
        if (e.get("penalty", 0.0) > 0) ++r.penaltyEvents;
    }
    r.traineeId = report.get("trainee_id", "");
    if (info.isObject()) {
        r.lessonTitle = info.get("title", ""); r.level = info.get("level", "");
        r.vehicle = info.get("vehicle", ""); r.vehicleName = info.get("vehicle_name", "");
        if (r.lesson.empty()) r.lesson = info.get("lesson", info.get("id", "").c_str());
        if (r.traineeId.empty()) r.traineeId = info.get("trainee_id", "");
    }
    if (recording.isObject()) {
        r.stateHash = recording.get("final_state_hash", "");
        if (r.traineeId.empty()) r.traineeId = recording.get("trainee_id", "");
        if (r.lesson.empty()) r.lesson = recording.get("lesson", "");
        for (auto& c : recording["commands"].items()) {
            const std::string& cmd = c[1].str();
            if (cmd.rfind("note ", 0) == 0) {
                Json n = Json::object();
                n["t"] = std::round(c[0].num() * 1.0) / 100.0;   // ticks are 10 ms
                n["text"] = cmd.substr(5);
                r.notes.push(n);
            }
        }
    }
    return r;
}

// ------------------------------------------------------------------ RecordsDb

bool RecordsDb::validTraineeId(const std::string& id) {
    if (id.empty() || id.size() > 40) return false;
    return std::all_of(id.begin(), id.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '/' || c == '-' || c == '_'; });
}

// ------------------------------------------------------------------ roles and accounts

const char* const kRoles[3] = {"instructor", "chief_instructor", "admin"};

static int roleRank(const std::string& r) { return r == "admin" ? 2 : r == "chief_instructor" ? 1 : r == "instructor" ? 0 : -1; }
bool validRole(const std::string& r) { return roleRank(r) >= 0; }
const char* roleTitle(const std::string& r) { return r == "admin" ? "Administrator" : r == "chief_instructor" ? "Chief instructor" : r == "instructor" ? "Instructor" : "?"; }

bool roleAllows(const std::string& role, Perm p) {
    int k = roleRank(role);
    switch (p) {
        case Perm::RunSessions: case Perm::EditTrainees: return k >= 0;
        case Perm::SignOffSessions: case Perm::PromoteTrainees: case Perm::OverrideSyllabus: case Perm::ViewAudit:
        case Perm::CourseReports: return k >= 1;
        case Perm::ManageUsers: return k >= 2;
    }
    return false;
}

Credentials Credentials::derive(const std::string& password, int iterations) { return derive(password, toHex(randomBytes(16)), iterations); }
Credentials Credentials::derive(const std::string& password, const std::string& saltHex, int iterations) {
    Credentials c; c.salt = saltHex; c.iterations = iterations;
    c.key = toHex(pbkdf2Sha256(password, fromHex(saltHex), iterations));
    return c;
}
Json Credentials::toJson() const { Json j = Json::object(); j["salt"] = salt; j["key"] = key; j["iterations"] = iterations; return j; }
Credentials Credentials::fromJson(const Json& j) {
    Credentials c; c.salt = j.get("salt", ""); c.key = j.get("key", ""); c.iterations = static_cast<int>(j.get("iterations", 0.0)); return c;
}

static std::string lower(std::string s) { for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return s; }

bool UserAccount::validUsername(const std::string& u) {
    if (u.size() < 3 || u.size() > 32) return false;
    return std::all_of(u.begin(), u.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '-' || c == '_'; });
}

Json UserAccount::toJson(bool withSecrets) const {
    Json j = Json::object();
    j["username"] = username; j["rank"] = rank; j["name"] = name; j["role"] = role; j["active"] = active;
    j["created_at"] = createdAt; j["created_by"] = createdBy; j["last_login"] = lastLogin;
    if (withSecrets) { j["credentials"] = cred.toJson(); j["failed_logins"] = failedLogins; j["locked_until"] = static_cast<double>(lockedUntil); }
    return j;
}

UserAccount UserAccount::fromJson(const Json& j) {
    UserAccount u;
    u.username = lower(j.get("username", "")); u.rank = j.get("rank", ""); u.name = j.get("name", ""); u.role = j.get("role", "instructor");
    u.active = j.getBool("active", true); u.createdAt = j.get("created_at", ""); u.createdBy = j.get("created_by", ""); u.lastLogin = j.get("last_login", "");
    u.cred = Credentials::fromJson(j["credentials"]);
    u.failedLogins = static_cast<int>(j.get("failed_logins", 0.0)); u.lockedUntil = static_cast<long long>(j.get("locked_until", 0.0));
    return u;
}

std::string UserAccount::displayName() const {
    std::string s = rank.empty() ? name : rank + " " + name;
    return s.empty() ? username : s;
}

// ------------------------------------------------------------------ RecordsDb: open, permissions, audit


bool RecordsDb::isServerUrl(const std::string& s) { return s.rfind("ids://", 0) == 0; }

bool RecordsDb::open(const std::string& dir, std::string* error) {
    dir_ = dir; trainees_.clear(); sessions_.clear(); users_.clear(); actor_.clear(); closeRemote();
    traineeRev_.clear(); sessionRev_.clear(); attempts_.clear(); attemptRev_.clear();
    if (isServerUrl(dir)) return openRemote(dir, error);
    std::error_code ec;
    fs::create_directories(fs::path(dir) / "sessions", ec);
    fs::create_directories(fs::path(dir) / "replays", ec);
    fs::create_directories(fs::path(dir) / "tests", ec);
    if (!fs::is_directory(fs::path(dir) / "sessions")) { if (error) *error = "cannot create records folder " + dir; return false; }
    try {
        fs::path tp = fs::path(dir) / "trainees.json";
        if (fs::exists(tp)) {
            Json j = Json::loadFile(tp.string());
            for (auto& t : j["trainees"].items()) trainees_.push_back(Trainee::fromJson(t));
        }
        fs::path up = fs::path(dir) / "users.json";
        if (fs::exists(up)) {
            Json j = Json::loadFile(up.string());
            for (auto& u : j["users"].items()) users_.push_back(UserAccount::fromJson(u));
        }
        std::vector<fs::path> files;
        for (auto& e : fs::directory_iterator(fs::path(dir) / "sessions", ec))
            if (e.path().extension() == ".json") files.push_back(e.path());
        std::sort(files.begin(), files.end());
        for (auto& f : files) {
            try { sessions_.push_back(SessionRecord::fromJson(Json::loadFile(f.string()))); }
            catch (const std::exception& ex) { std::fprintf(stderr, "records: skipping %s: %s\n", f.string().c_str(), ex.what()); }
        }
        files.clear();
        for (auto& e : fs::directory_iterator(fs::path(dir) / "tests", ec))
            if (e.path().extension() == ".json") files.push_back(e.path());
        std::sort(files.begin(), files.end());
        for (auto& f : files) {
            try { attempts_.push_back(TestAttempt::fromJson(Json::loadFile(f.string()))); }
            catch (const std::exception& ex) { std::fprintf(stderr, "records: skipping %s: %s\n", f.string().c_str(), ex.what()); }
        }
    } catch (const std::exception& ex) {
        if (error) *error = ex.what();
        return false;
    }
    return true;
}

const UserAccount* RecordsDb::findUser(const std::string& username) const {
    std::string u = lower(username);
    for (auto& a : users_) if (a.username == u) return &a;
    return nullptr;
}

const UserAccount* RecordsDb::currentUser() const { return actor_.empty() ? nullptr : findUser(actor_); }

bool RecordsDb::can(Perm p) const {
    if (needsSetup()) return true;
    const UserAccount* u = currentUser();
    return u && u->active && roleAllows(u->role, p);
}

bool RecordsDb::require(Perm p, std::string* error) const {
    if (can(p)) return true;
    if (error) {
        const UserAccount* u = currentUser();
        if (!u) *error = "log in first";
        else if (!u->active) *error = "account " + u->username + " is disabled";
        else *error = std::string("a ") + roleTitle(u->role) + " may not do this";
    }
    return false;
}

void RecordsDb::actAs(const std::string& username) { actor_ = lower(username); }

void RecordsDb::audit(const std::string& action, const std::string& target, const std::string& detail) const {
    if (isRemote()) return;
    Json j = Json::object();
    j["at"] = nowLocal(); j["user"] = actor_;
    if (const UserAccount* u = currentUser()) j["user_name"] = u->displayName();
    j["action"] = action; j["target"] = target;
    if (!detail.empty()) j["detail"] = detail;
    std::ofstream o((fs::path(dir_) / "audit.jsonl").string(), std::ios::app | std::ios::binary);
    o << j.dump() << "\n";
}

std::vector<Json> RecordsDb::auditLog(std::size_t maxEntries, std::string* error) const {
    std::vector<Json> out;
    if (!require(Perm::ViewAudit, error)) return out;
    if (isRemote()) {
        Json req = Json::object(); req["op"] = "audit"; req["max"] = static_cast<double>(maxEntries);
        Json rep;
        if (!const_cast<RecordsDb*>(this)->remoteCall(req, &rep, error)) return out;
        for (auto& e : rep["entries"].items()) out.push_back(e);
        return out;
    }
    std::ifstream in((fs::path(dir_) / "audit.jsonl").string(), std::ios::binary);
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty()) continue;
        try { out.push_back(Json::parse(line)); } catch (const std::exception&) {}
        if (out.size() > maxEntries * 2) out.erase(out.begin(), out.begin() + static_cast<long>(out.size() - maxEntries));
    }
    if (out.size() > maxEntries) out.erase(out.begin(), out.begin() + static_cast<long>(out.size() - maxEntries));
    return out;
}

bool RecordsDb::writeUsers(std::string* error) const {
    Json j = Json::object();
    j["format"] = "ids-users-1";
    Json arr = Json::array();
    for (auto& u : users_) arr.push(u.toJson(true));
    j["users"] = arr;
    return atomicWrite((fs::path(dir_) / "users.json").string(), j.dump(2), error);
}

static long long unixNow() { return static_cast<long long>(std::time(nullptr)); }

bool RecordsDb::loginResult(UserAccount& u, bool ok, std::string* error) {
    if (ok) {
        u.failedLogins = 0; u.lockedUntil = 0; u.lastLogin = nowLocal();
        actor_ = u.username;
        writeUsers(nullptr);
        audit("login", u.username);
        return true;
    }
    if (++u.failedLogins >= 5) { u.lockedUntil = unixNow() + 300; u.failedLogins = 0; }
    writeUsers(nullptr);
    std::string a = actor_; actor_ = u.username; audit("login_failed", u.username); actor_ = a;
    if (error) *error = u.lockedUntil > unixNow() ? "too many wrong passwords: account locked for 5 minutes" : "wrong user name or password";
    return false;
}

static UserAccount* findMut(std::vector<UserAccount>& v, const std::string& name) {
    std::string n = lower(name);
    for (auto& u : v) if (u.username == n) return &u;
    return nullptr;
}

bool RecordsDb::login(const std::string& username, const std::string& password, std::string* error) {
    if (isRemote()) return loginRemote(username, password, error);
    actor_.clear();
    if (needsSetup()) { if (error) *error = "no accounts yet: create the first administrator"; return false; }
    UserAccount* u = findMut(users_, username);
    if (!u || !u->active) { if (error) *error = "wrong user name or password"; return false; }
    if (u->lockedUntil > unixNow()) { if (error) *error = "account locked after repeated wrong passwords: try again in a few minutes"; return false; }
    Credentials c = Credentials::derive(password, u->cred.salt, u->cred.iterations);
    return loginResult(*u, constantTimeEquals(c.key, u->cred.key), error);
}

bool RecordsDb::checkLoginProof(const std::string& username, const std::string& nonce, const std::string& proofHex, std::string* error) {
    actor_.clear();
    UserAccount* u = findMut(users_, username);
    if (!u || !u->active) { if (error) *error = "wrong user name or password"; return false; }
    if (u->lockedUntil > unixNow()) { if (error) *error = "account locked after repeated wrong passwords: try again in a few minutes"; return false; }
    std::string expect = hmacSha256(fromHex(u->cred.key), nonce);
    return loginResult(*u, constantTimeEquals(expect, fromHex(proofHex)), error);
}

void RecordsDb::logout() {
    if (!actor_.empty()) audit("logout", actor_);
    if (isRemote()) logoutRemote();
    actor_.clear();
}

bool RecordsDb::addUser(const UserAccount& in, const Credentials& c, std::string* error) {
    if (isRemote()) {
        Json req = Json::object(); req["op"] = "add_user"; req["user"] = in.toJson(false); req["credentials"] = c.toJson();
        return remoteCall(req, nullptr, error) && sync(error);
    }
    bool bootstrap = needsSetup();
    if (!bootstrap && !require(Perm::ManageUsers, error)) return false;
    UserAccount u = in;
    u.username = lower(u.username);
    if (!UserAccount::validUsername(u.username)) { if (error) *error = "user name must be 3-32 letters, digits, '.', '-' or '_'"; return false; }
    if (findUser(u.username)) { if (error) *error = "user " + u.username + " already exists"; return false; }
    if (!validRole(u.role)) { if (error) *error = "unknown role " + u.role; return false; }
    if (bootstrap && u.role != "admin") { if (error) *error = "the first account must be an administrator"; return false; }
    if (!c.valid()) { if (error) *error = "invalid password key"; return false; }
    u.cred = c; u.active = true; u.failedLogins = 0; u.lockedUntil = 0; u.lastLogin.clear();
    u.createdAt = nowLocal(); u.createdBy = bootstrap ? "(set-up)" : actor_;
    users_.push_back(u);
    std::sort(users_.begin(), users_.end(), [](const UserAccount& a, const UserAccount& b) { return a.username < b.username; });
    if (!writeUsers(error)) return false;
    audit("add_user", u.username, u.role);
    ++rev_;
    return true;
}

static int activeAdmins(const std::vector<UserAccount>& v) { int n = 0; for (auto& u : v) if (u.active && u.role == "admin") ++n; return n; }

bool RecordsDb::updateUser(const UserAccount& in, std::string* error) {
    if (isRemote()) {
        Json req = Json::object(); req["op"] = "update_user"; req["user"] = in.toJson(false);
        return remoteCall(req, nullptr, error) && sync(error);
    }
    if (!require(Perm::ManageUsers, error)) return false;
    UserAccount* u = findMut(users_, in.username);
    if (!u) { if (error) *error = "no such user " + in.username; return false; }
    if (!validRole(in.role)) { if (error) *error = "unknown role " + in.role; return false; }
    UserAccount before = *u;
    u->rank = in.rank; u->name = in.name; u->role = in.role; u->active = in.active;
    if (activeAdmins(users_) == 0) { *u = before; if (error) *error = "at least one active administrator must remain"; return false; }
    if (!in.active) u->lockedUntil = 0;
    if (!writeUsers(error)) { *u = before; return false; }
    std::string d;
    if (before.role != u->role) d += "role " + before.role + " -> " + u->role + "; ";
    if (before.active != u->active) d += u->active ? "enabled; " : "disabled; ";
    if (before.rank != u->rank || before.name != u->name) d += "name " + u->displayName();
    audit("update_user", u->username, d);
    ++rev_;
    return true;
}

bool RecordsDb::setPassword(const std::string& username, const Credentials& c, const std::string& currentPassword, std::string* error) {
    if (isRemote()) return setPasswordRemote(username, c, currentPassword, error);
    UserAccount* u = findMut(users_, username);
    if (!u) { if (error) *error = "no such user " + username; return false; }
    bool self = !actor_.empty() && lower(username) == actor_;
    bool currentOk = false;
    if (self) currentOk = constantTimeEquals(Credentials::derive(currentPassword, u->cred.salt, u->cred.iterations).key, u->cred.key);
    return setPasswordChecked(username, c, currentOk, error);
}

bool RecordsDb::setPasswordChecked(const std::string& username, const Credentials& c, bool currentOk, std::string* error) {
    UserAccount* u = findMut(users_, username);
    if (!u) { if (error) *error = "no such user " + username; return false; }
    bool self = !actor_.empty() && lower(username) == actor_;
    if (self) { if (!currentOk) { if (error) *error = "current password is wrong"; return false; } }
    else if (!require(Perm::ManageUsers, error)) return false;
    if (!c.valid()) { if (error) *error = "invalid password key"; return false; }
    u->cred = c; u->failedLogins = 0; u->lockedUntil = 0;
    if (!writeUsers(error)) return false;
    audit(self ? "change_password" : "reset_password", u->username);
    return true;
}

// ------------------------------------------------------------------ trainees and sessions

const Trainee* RecordsDb::findTrainee(const std::string& id) const {
    for (auto& t : trainees_) if (t.id == id) return &t;
    return nullptr;
}

bool RecordsDb::writeTrainees(std::string* error) const {
    Json j = Json::object();
    j["format"] = "ids-trainees-1";
    Json arr = Json::array();
    for (auto& t : trainees_) arr.push(t.toJson());
    j["trainees"] = arr;
    return atomicWrite((fs::path(dir_) / "trainees.json").string(), j.dump(2), error);
}

bool RecordsDb::saveTrainee(const Trainee& t, std::string* error) {
    if (!validTraineeId(t.id)) { if (error) *error = "service number must be 1-40 letters, digits, '/', '-' or '_'"; return false; }
    if (isRemote()) {
        Json req = Json::object(); req["op"] = "save_trainee"; req["trainee"] = t.toJson();
        return remoteCall(req, nullptr, error) && sync(error);
    }
    if (!require(Perm::EditTrainees, error)) return false;
    for (auto& e : trainees_) {
        if (e.id == t.id) {
            if (e.level != t.level && !can(Perm::PromoteTrainees)) { if (error) *error = "only a chief instructor may change a trainee's level (sign the level off instead)"; return false; }
            Trainee before = e;
            e = t;
            e.createdAt = before.createdAt.empty() ? t.createdAt : before.createdAt;
            e.levelSignoffs = before.levelSignoffs; e.overrides = before.overrides;   // changed only through sign-off / override
            if (!writeTrainees(error)) { e = before; return false; }
            touchTrainee(e.id);
            audit("update_trainee", e.id, before.level != e.level ? "level " + before.level + " -> " + e.level : "");
            return true;
        }
    }
    Trainee n = t;
    n.levelSignoffs = Json::array(); n.overrides = Json::array();
    const Syllabus* syl = syllabusFor(n);
    std::string first = syl && !syl->levels.empty() ? syl->levels.front().id : "basic";
    if (n.level != first && !can(Perm::PromoteTrainees)) { if (error) *error = "only a chief instructor may enrol a trainee above level " + first; return false; }
    if (n.createdAt.empty()) n.createdAt = nowLocal();
    trainees_.push_back(n);
    std::sort(trainees_.begin(), trainees_.end(), [](const Trainee& a, const Trainee& b) { return a.id < b.id; });
    if (!writeTrainees(error)) return false;
    touchTrainee(n.id);
    audit("add_trainee", n.id, n.displayName());
    return true;
}

std::vector<const SessionRecord*> RecordsDb::sessionsFor(const std::string& traineeId) const {
    std::vector<const SessionRecord*> out;
    for (auto it = sessions_.rbegin(); it != sessions_.rend(); ++it)
        if (traineeId.empty() || it->traineeId == traineeId) out.push_back(&*it);
    return out;
}

const SessionRecord* RecordsDb::findSession(const std::string& id) const {
    for (auto& s : sessions_) if (s.id == id) return &s;
    return nullptr;
}

bool RecordsDb::writeSession(const SessionRecord& rec, std::string* error) {
    return atomicWrite((fs::path(dir_) / "sessions" / (rec.id + ".json")).string(), rec.toJson().dump(2), error);
}

std::string RecordsDb::addSession(SessionRecord rec, const Json& recording, std::string* error) {
    if (isRemote()) {
        Json req = Json::object(); req["op"] = "add_session"; req["session"] = rec.toJson(); req["recording"] = recording;
        Json rep;
        if (!remoteCall(req, &rep, error)) return "";
        sync(nullptr);
        return rep.get("id", "");
    }
    if (!require(Perm::RunSessions, error)) return "";
    if (rec.savedAt.empty()) rec.savedAt = nowLocal();
    if (rec.startedAt.empty()) rec.startedAt = rec.savedAt;
    rec.instructorId = actor_;
    if (rec.instructor.empty()) if (const UserAccount* u = currentUser()) rec.instructor = u->displayName();
    rec.signoff.clear(); rec.signoffBy.clear(); rec.signoffName.clear(); rec.signoffAt.clear(); rec.signoffComment.clear();
    rec.testAttempt.clear();   // set only by recordTestPart
    if (rec.id.empty() || findSession(rec.id) || rec.id.find_first_of("/\\.") != std::string::npos) {
        std::string stamp;
        for (char c : rec.savedAt) if (std::isdigit(static_cast<unsigned char>(c))) stamp += c;
        if (stamp.size() >= 14) stamp = stamp.substr(0, 8) + "_" + stamp.substr(8, 6);
        std::string base = stamp + "_" + safeToken(rec.traineeId.empty() ? "unassigned" : rec.traineeId) + "_" + safeToken(rec.lesson);
        rec.id = base;
        for (int n = 2; findSession(rec.id); ++n) rec.id = base + "_" + std::to_string(n);
    }
    rec.replayFile.clear();
    if (recording.isObject()) {
        rec.replayFile = "replays/" + rec.id + ".json";
        if (rec.stateHash.empty()) rec.stateHash = recording.get("final_state_hash", "");
        if (!atomicWrite((fs::path(dir_) / rec.replayFile).string(), recording.dump(), error)) return "";
    }
    if (!writeSession(rec, error)) return "";
    sessions_.push_back(rec);
    std::stable_sort(sessions_.begin(), sessions_.end(), [](const SessionRecord& a, const SessionRecord& b) { return a.id < b.id; });
    touchSession(rec.id);
    audit("add_session", rec.id, rec.traineeId + " " + rec.lesson + " " + fmt("%.1f", rec.score) + (rec.passed ? " PASS" : " FAIL"));
    return rec.id;
}

bool RecordsDb::updateSession(const SessionRecord& rec, std::string* error) {
    if (isRemote()) {
        Json req = Json::object(); req["op"] = "update_session"; req["session"] = rec.toJson();
        return remoteCall(req, nullptr, error) && sync(error);
    }
    for (auto& s : sessions_) {
        if (s.id != rec.id) continue;
        SessionRecord n = rec;
        // fields nobody may change through an update
        n.signoff = s.signoff; n.signoffBy = s.signoffBy; n.signoffName = s.signoffName; n.signoffAt = s.signoffAt; n.signoffComment = s.signoffComment;
        n.instructorId = s.instructorId; n.replayFile = s.replayFile; n.stateHash = s.stateHash; n.savedAt = s.savedAt;
        n.testAttempt = s.testAttempt;
        n.debrief = s.debrief;   // debrief notes have their own calls
        SessionRecord onlyVerified = s; onlyVerified.verified = n.verified;
        bool verifyOnly = onlyVerified.toJson().dump() == n.toJson().dump();
        if (!verifyOnly) {
            if (!require(Perm::RunSessions, error)) return false;
            if (!s.signoff.empty()) { if (error) *error = "session " + s.id + " has been signed off and can no longer be changed"; return false; }
            if (!s.instructorId.empty() && s.instructorId != actor_ && !can(Perm::SignOffSessions)) {
                if (error) *error = "only the instructor who ran this session, or a chief instructor, may change it";
                return false;
            }
        } else if (n.verified == s.verified) return true;
        if (!writeSession(n, error)) return false;
        bool remarksChanged = n.remarks != s.remarks;
        s = n;
        touchSession(s.id);
        if (verifyOnly) audit("verify_session", s.id, s.verified == 1 ? "match" : "MISMATCH");
        else audit("update_session", s.id, remarksChanged ? "remarks" : "");
        return true;
    }
    if (error) *error = "no such session " + rec.id;
    return false;
}

bool RecordsDb::signOffSession(const std::string& id, bool approve, const std::string& comment, std::string* error) {
    if (isRemote()) {
        Json req = Json::object(); req["op"] = "signoff_session"; req["id"] = id; req["approve"] = approve; req["comment"] = comment;
        return remoteCall(req, nullptr, error) && sync(error);
    }
    if (!require(Perm::SignOffSessions, error)) return false;
    const UserAccount* me = currentUser();
    if (!me) { if (error) *error = "sign-off needs a log-in"; return false; }
    for (auto& s : sessions_) {
        if (s.id != id) continue;
        if (!s.signoff.empty()) { if (error) *error = "already " + s.signoff + " by " + s.signoffName; return false; }
        if (!s.instructorId.empty() && s.instructorId == me->username) { if (error) *error = "you cannot sign off a session you ran yourself"; return false; }
        if (!approve && comment.empty()) { if (error) *error = "give a reason for rejecting the session"; return false; }
        SessionRecord n = s;
        n.signoff = approve ? "approved" : "rejected"; n.signoffBy = me->username; n.signoffName = me->displayName();
        n.signoffAt = nowLocal(); n.signoffComment = comment;
        if (!writeSession(n, error)) return false;
        s = n;
        touchSession(s.id);
        audit(approve ? "approve_session" : "reject_session", s.id, comment);
        return true;
    }
    if (error) *error = "no such session " + id;
    return false;
}

bool RecordsDb::signOffLevel(const std::string& traineeId, const std::string& levelId, const std::string& comment, std::string* error) {
    if (isRemote()) {
        Json req = Json::object(); req["op"] = "signoff_level"; req["trainee"] = traineeId; req["level"] = levelId; req["comment"] = comment;
        return remoteCall(req, nullptr, error) && sync(error);
    }
    if (!require(Perm::PromoteTrainees, error)) return false;
    const UserAccount* me = currentUser();
    if (!me) { if (error) *error = "sign-off needs a log-in"; return false; }
    const Trainee* t = findTrainee(traineeId);
    if (!t) { if (error) *error = "no such trainee " + traineeId; return false; }
    const Syllabus* syl = syllabusFor(*t);
    if (!syl) { if (error) *error = "no syllabus loaded"; return false; }
    int li = syl->levelIndex(levelId);
    if (li < 0) { if (error) *error = "level " + levelId + " is not in syllabus " + syl->id; return false; }
    TraineeProgress P = syllabusProgress(traineeId);
    const LevelStatus& L = P.levels[static_cast<std::size_t>(li)];
    if (L.signedOff) { if (error) *error = "level " + L.title + " is already signed off"; return false; }
    if (!P.readyForLevelSignoff(li)) {
        std::string missing;
        for (auto& l : L.lessons) if (!l.optional && l.state != LessonState::Complete) missing += (missing.empty() ? "" : ", ") + l.title + " (" + lessonStateName(l.state) + ")";
        if (error) *error = !L.unlocked ? "level " + L.title + " is not unlocked" : L.credited ? "level " + L.title + " was credited on entry" : "not complete: " + missing;
        return false;
    }
    for (auto& td : tests_) {
        if (!td.requiredForSignoff || td.level != levelId || (!td.syllabus.empty() && td.syllabus != syl->id)) continue;
        if (!testPassed(traineeId, td.id)) { if (error) *error = "the trainee must pass the " + td.title + " first"; return false; }
    }
    Trainee n = *t;
    Json so = Json::object();
    so["level"] = levelId; so["by"] = me->username; so["by_name"] = me->displayName(); so["at"] = nowLocal(); so["comment"] = comment;
    std::string next = li + 1 < static_cast<int>(syl->levels.size()) ? syl->levels[static_cast<std::size_t>(li) + 1].id : "";
    if (!next.empty()) { so["next_level"] = next; n.level = next; }
    n.levelSignoffs.push(so);
    for (auto& e : trainees_) if (e.id == n.id) {
        Trainee before = e; e = n;
        if (!writeTrainees(error)) { e = before; return false; }
    }
    touchTrainee(n.id);
    audit("signoff_level", n.id, levelId + (next.empty() ? " (syllabus complete)" : " -> " + next) + (comment.empty() ? "" : ": " + comment));
    return true;
}

bool RecordsDb::overrideLesson(const std::string& traineeId, const std::string& lesson, const std::string& reason, std::string* error) {
    if (isRemote()) {
        Json req = Json::object(); req["op"] = "override_lesson"; req["trainee"] = traineeId; req["lesson"] = lesson; req["reason"] = reason;
        return remoteCall(req, nullptr, error) && sync(error);
    }
    if (!require(Perm::OverrideSyllabus, error)) return false;
    const UserAccount* me = currentUser();
    if (!me) { if (error) *error = "an override needs a log-in"; return false; }
    if (reason.empty()) { if (error) *error = "give a reason for the override"; return false; }
    for (auto& e : trainees_) {
        if (e.id != traineeId) continue;
        Trainee before = e;
        Json o = Json::object();
        o["lesson"] = lesson; o["by"] = me->username; o["by_name"] = me->displayName(); o["at"] = nowLocal(); o["reason"] = reason;
        e.overrides.push(o);
        if (!writeTrainees(error)) { e = before; return false; }
        touchTrainee(e.id);
        audit("override_lesson", e.id, lesson + ": " + reason);
        return true;
    }
    if (error) *error = "no such trainee " + traineeId;
    return false;
}

void RecordsDb::loadSyllabi(const std::string& dataDir, std::vector<std::string>* problems) {
    syllabi_ = Syllabus::loadFolder((fs::path(dataDir) / "syllabus").string(), problems);
    for (auto& syl : syllabi_)   // fill in display titles from the lesson files
        for (auto& L : syl.levels)
            for (auto& l : L.lessons) {
                fs::path lp = fs::path(dataDir) / "lessons" / (l.lesson + ".json");
                if (!fs::exists(lp)) { if (problems) problems->push_back(syl.id + ": lesson " + l.lesson + " not found in " + (fs::path(dataDir) / "lessons").string()); continue; }
                if (l.title.empty()) { try { l.title = Json::loadFile(lp.string()).get("title", ""); } catch (const std::exception&) {} }
            }
}
void RecordsDb::setSyllabi(std::vector<Syllabus> s) { syllabi_ = std::move(s); }

const Syllabus* RecordsDb::syllabusFor(const Trainee& t) const {
    for (auto& s : syllabi_) if (!t.syllabus.empty() && s.id == t.syllabus) return &s;
    for (auto& s : syllabi_) if (s.isDefault) return &s;
    return syllabi_.empty() ? nullptr : &syllabi_.front();
}

TraineeProgress RecordsDb::syllabusProgress(const std::string& traineeId) const {
    const Trainee* t = findTrainee(traineeId);
    if (!t) return {};
    const Syllabus* syl = syllabusFor(*t);
    if (!syl) return {};
    // Driving test parts are graded by the test, not counted as lesson passes.
    std::vector<const SessionRecord*> lessonSessions;
    for (auto* s : sessionsFor(traineeId)) if (s->testAttempt.empty()) lessonSessions.push_back(s);
    return evaluateSyllabus(*syl, *t, lessonSessions);
}

std::vector<const SessionRecord*> RecordsDb::awaitingSignoff() const {
    std::vector<const SessionRecord*> out;
    for (auto* s : sessionsFor("")) if (s->signoff.empty() && s->finished && s->passed && s->testAttempt.empty()) out.push_back(s);
    return out;
}

Json RecordsDb::changesSince(std::uint64_t since) const {
    Json j = Json::object();
    j["rev"] = static_cast<double>(rev_);
    Json tr = Json::array(), se = Json::array(), us = Json::array(), ta = Json::array();
    for (auto& t : trainees_) { auto it = traineeRev_.find(t.id); if (since == 0 || (it != traineeRev_.end() && it->second > since)) tr.push(t.toJson()); }
    for (auto& s : sessions_) { auto it = sessionRev_.find(s.id); if (since == 0 || (it != sessionRev_.end() && it->second > since)) se.push(s.toJson()); }
    for (auto& a : attempts_) { auto it = attemptRev_.find(a.id); if (since == 0 || (it != attemptRev_.end() && it->second > since)) ta.push(a.toJson()); }
    for (auto& u : users_) us.push(u.toJson(false));
    j["trainees"] = tr; j["sessions"] = se; j["users"] = us; j["tests"] = ta;
    j["full"] = since == 0;
    return j;
}

Json RecordsDb::loadRecording(const SessionRecord& rec) const {
    if (rec.replayFile.empty()) return Json();
    if (isRemote()) {
        Json req = Json::object(); req["op"] = "recording"; req["id"] = rec.id;
        Json rep;
        if (!const_cast<RecordsDb*>(this)->remoteCall(req, &rep, nullptr)) return Json();
        return rep["recording"];
    }
    fs::path p = fs::path(dir_) / rec.replayFile;
    if (!fs::exists(p)) return Json();
    try { return Json::loadFile(p.string()); } catch (const std::exception&) { return Json(); }
}

std::vector<LessonProgress> RecordsDb::progress(const std::string& traineeId) const {
    std::vector<LessonProgress> out;
    std::map<std::string, std::size_t> idx;
    for (auto& s : sessions_) {   // oldest first, so "last" ends up as the latest
        if (s.traineeId != traineeId) continue;
        auto it = idx.find(s.lesson);
        if (it == idx.end()) { it = idx.emplace(s.lesson, out.size()).first; out.push_back({}); out.back().lesson = s.lesson; }
        LessonProgress& p = out[it->second];
        if (!s.lessonTitle.empty()) p.title = s.lessonTitle;
        if (!s.level.empty()) p.level = s.level;
        ++p.attempts;
        if (s.passed) ++p.passes;
        p.bestScore = std::max(p.bestScore, s.score);
        p.lastScore = s.score; p.lastPassed = s.passed; p.lastDate = s.startedAt;
    }
    return out;
}

static std::string signoffText(const SessionRecord& s) {
    if (s.signoff.empty()) return s.finished && s.passed ? "awaiting sign-off" : "";
    return std::string(s.signoff == "approved" ? "approved" : "REJECTED") + " by " + s.signoffName + " " + s.signoffAt.substr(0, 16);
}

// ------------------------------------------------------------------ export: CSV

bool RecordsDb::exportCsv(const std::string& path, const std::string& traineeId) const {
    std::ofstream o(path, std::ios::binary);
    if (!o) return false;
    o << "session_id,started_at,trainee_id,rank,name,unit,course,lesson,lesson_title,level,vehicle,score,pass_mark,result,"
         "critical_errors,penalty_events,duration_s,distance_m,max_speed_kph,finish_reason,instructor,station,replay_verified,state_hash,remarks,"
         "instructor_id,signoff,signoff_by,signoff_at,signoff_comment\n";
    for (auto& s : sessions_) {
        if (!traineeId.empty() && s.traineeId != traineeId) continue;
        const Trainee* t = findTrainee(s.traineeId);
        o << csvField(s.id) << ',' << csvField(s.startedAt) << ',' << csvField(s.traineeId) << ','
          << csvField(t ? t->rank : "") << ',' << csvField(t ? t->name : "") << ',' << csvField(t ? t->unit : "") << ',' << csvField(t ? t->course : "") << ','
          << csvField(s.lesson) << ',' << csvField(s.lessonTitle) << ',' << csvField(s.level) << ',' << csvField(s.vehicle) << ','
          << fmt("%.1f", s.score) << ',' << fmt("%.0f", s.passMark) << ',' << (s.passed ? "PASS" : (s.finished ? "FAIL" : "INCOMPLETE")) << ','
          << s.criticalErrors << ',' << s.penaltyEvents << ',' << fmt("%.1f", s.metrics.get("duration_s", 0.0)) << ','
          << fmt("%.1f", s.metrics.get("distance_m", 0.0)) << ',' << fmt("%.1f", s.metrics.get("max_speed_kph", 0.0)) << ','
          << csvField(s.finishReason) << ',' << csvField(s.instructor) << ',' << csvField(s.station) << ','
          << (s.verified < 0 ? "not checked" : s.verified ? "match" : "MISMATCH") << ',' << csvField(s.stateHash) << ',' << csvField(s.remarks) << ','
          << csvField(s.instructorId) << ',' << csvField(s.signoff) << ',' << csvField(s.signoffName) << ',' << csvField(s.signoffAt) << ',' << csvField(s.signoffComment) << '\n';
    }
    return static_cast<bool>(o);
}

bool RecordsDb::exportEventsCsv(const std::string& path, const std::string& traineeId) const {
    std::ofstream o(path, std::ios::binary);
    if (!o) return false;
    o << "session_id,trainee_id,lesson,time_s,kind,rule,message,penalty,critical\n";
    for (auto& s : sessions_) {
        if (!traineeId.empty() && s.traineeId != traineeId) continue;
        for (auto& e : s.events.items())
            o << csvField(s.id) << ',' << csvField(s.traineeId) << ',' << csvField(s.lesson) << ',' << fmt("%.2f", e.get("t", 0.0)) << ",score,"
              << csvField(e.get("rule", "")) << ',' << csvField(e.get("message", "")) << ',' << fmt("%.1f", e.get("penalty", 0.0)) << ','
              << (e.getBool("critical", false) ? "yes" : "no") << '\n';
        for (auto& n : s.notes.items())
            o << csvField(s.id) << ',' << csvField(s.traineeId) << ',' << csvField(s.lesson) << ',' << fmt("%.2f", n.get("t", 0.0)) << ",note,,"
              << csvField(n.get("text", "")) << ",0,no\n";
    }
    return static_cast<bool>(o);
}

// ------------------------------------------------------------------ export: HTML


bool RecordsDb::exportHtml(const std::string& traineeId, const std::string& path) const {
    const Trainee* t = findTrainee(traineeId);
    if (!t) return false;
    std::ofstream o(path, std::ios::binary);
    if (!o) return false;
    auto sess = sessionsFor(traineeId);
    int passes = 0; double sum = 0;
    for (auto* s : sess) { passes += s->passed; sum += s->score; }
    o << "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><title>Trainee record " << html(t->id) << "</title><style>"
         "body{font-family:Segoe UI,Arial,sans-serif;margin:28px;color:#111}h1{font-size:20px;margin:0}h2{font-size:15px;margin:22px 0 6px;border-bottom:2px solid #335}"
         "table{border-collapse:collapse;width:100%;font-size:12px}th,td{border:1px solid #bbb;padding:4px 6px;text-align:left}th{background:#e4e8f0}"
         ".pass{color:#0a6b2d;font-weight:bold}.fail{color:#a00;font-weight:bold}.muted{color:#666;font-size:11px}.sig{margin-top:40px;display:flex;gap:60px}"
         ".sig div{border-top:1px solid #000;width:220px;padding-top:4px;font-size:12px}@media print{h2{page-break-after:avoid}.session{page-break-inside:avoid}}"
         "</style></head><body>";
    o << "<h1>Indigenous Driving Simulator: trainee performance record</h1><p class=\"muted\">Generated " << html(nowLocal()) << "</p>";
    o << "<h2>Trainee</h2><table><tr><th>Service number</th><td>" << html(t->id) << "</td><th>Rank</th><td>" << html(t->rank)
      << "</td></tr><tr><th>Name</th><td>" << html(t->name) << "</td><th>Unit</th><td>" << html(t->unit)
      << "</td></tr><tr><th>Course</th><td>" << html(t->course) << "</td><th>Training level</th><td>" << html(t->level) << "</td></tr>";
    if (!t->notes.empty()) o << "<tr><th>Notes</th><td colspan=3>" << html(t->notes) << "</td></tr>";
    o << "</table>";
    o << "<h2>Summary</h2><p>" << sess.size() << " assessed sessions, " << passes << " passed"
      << (sess.empty() ? "" : ", average score " + fmt("%.1f", sum / sess.size())) << ".</p>";
    TraineeProgress sp = syllabusProgress(traineeId);
    if (!sp.levels.empty()) {
        o << "<h2>Syllabus: " << html(sp.syllabusTitle) << "</h2><table><tr><th>Level</th><th>Lesson</th><th>Status</th><th>Qualifying passes</th><th>Best</th></tr>";
        for (auto& L : sp.levels) {
            std::string lv = L.title + (L.credited ? " (credited on entry)" : L.signedOff ? " (signed off by " + L.signedOffBy + " " + L.signedOffAt.substr(0, 10) + ")" : "");
            for (auto& l : L.lessons)
                o << "<tr><td>" << html(lv) << "</td><td>" << html(l.title) << (l.optional ? " (optional)" : "") << "</td><td class=\""
                  << (l.state == LessonState::Complete ? "pass" : "") << "\">" << html(lessonStateName(l.state)) << (l.overridden ? " (override)" : "") << "</td><td>"
                  << l.approved << " of " << l.needed << (l.qualifying > l.approved ? " (+" + std::to_string(l.qualifying - l.approved) + " awaiting)" : "") << "</td><td>" << fmt("%.1f", l.bestScore) << "</td></tr>";
        }
        o << "</table>";
    }
    o << "<h2>Lesson progress</h2><table><tr><th>Lesson</th><th>Level</th><th>Attempts</th><th>Passes</th><th>Best</th><th>Latest</th><th>Status</th></tr>";
    for (auto& p : progress(traineeId))
        o << "<tr><td>" << html(p.title.empty() ? p.lesson : p.title) << "</td><td>" << html(p.level) << "</td><td>" << p.attempts << "</td><td>" << p.passes
          << "</td><td>" << fmt("%.1f", p.bestScore) << "</td><td>" << fmt("%.1f", p.lastScore) << " (" << html(p.lastDate) << ")</td><td class=\""
          << (p.passes ? "pass\">PASSED" : "fail\">NOT YET PASSED") << "</td></tr>";
    o << "</table>";
    o << "<h2>Session history</h2><table><tr><th>Date</th><th>Lesson</th><th>Vehicle</th><th>Score</th><th>Result</th><th>Critical</th><th>Instructor</th><th>Replay</th><th>Sign-off</th></tr>";
    for (auto* s : sess)
        o << "<tr><td>" << html(s->startedAt) << "</td><td>" << html(s->lessonTitle.empty() ? s->lesson : s->lessonTitle) << "</td><td>" << html(s->vehicleName.empty() ? s->vehicle : s->vehicleName)
          << "</td><td>" << fmt("%.1f", s->score) << " / " << fmt("%.0f", s->passMark) << "</td><td class=\"" << (s->passed ? "pass\">PASS" : "fail\">FAIL")
          << "</td><td>" << s->criticalErrors << "</td><td>" << html(s->instructor) << "</td><td>"
          << (s->verified < 0 ? "not checked" : s->verified ? "verified" : "MISMATCH") << "</td><td>" << html(signoffText(*s)) << "</td></tr>";
    o << "</table>";
    for (auto* s : sess) {
        o << "<div class=\"session\"><h2>" << html(s->startedAt) << ": " << html(s->lessonTitle.empty() ? s->lesson : s->lessonTitle) << "</h2>";
        o << "<p>Score <b>" << fmt("%.1f", s->score) << "</b> (pass mark " << fmt("%.0f", s->passMark) << "), <span class=\"" << (s->passed ? "pass\">PASS" : "fail\">FAIL")
          << "</span>. Finish: " << html(s->finishReason) << ". Duration " << fmt("%.0f", s->metrics.get("duration_s", 0.0)) << " s, distance "
          << fmt("%.0f", s->metrics.get("distance_m", 0.0)) << " m, max speed " << fmt("%.0f", s->metrics.get("max_speed_kph", 0.0)) << " km/h.</p>";
        if (s->events.size()) {
            o << "<table><tr><th>Time (s)</th><th>Rule</th><th>Event</th><th>Penalty</th></tr>";
            for (auto& e : s->events.items())
                o << "<tr><td>" << fmt("%.1f", e.get("t", 0.0)) << "</td><td>" << html(e.get("rule", "")) << "</td><td>" << html(e.get("message", ""))
                  << "</td><td>" << (e.getBool("critical", false) ? "<span class=fail>CRITICAL</span>" : fmt("%.1f", e.get("penalty", 0.0))) << "</td></tr>";
            o << "</table>";
        } else o << "<p>No penalties.</p>";
        for (auto& n : s->notes.items()) o << "<p class=muted>Note at " << fmt("%.1f", n.get("t", 0.0)) << " s: " << html(n.get("text", "")) << "</p>";
        if (!s->remarks.empty()) o << "<p><b>Instructor remarks:</b> " << html(s->remarks) << "</p>";
        if (!s->signoff.empty()) o << "<p><b>Chief instructor sign-off:</b> " << html(signoffText(*s)) << (s->signoffComment.empty() ? "" : ": " + html(s->signoffComment)) << "</p>";
        o << "</div>";
    }
    o << "<div class=sig><div>Instructor signature / date</div><div>Trainee signature / date</div><div>Chief instructor</div></div>";
    o << "<p class=muted>" << kDisclaimer << "</p></body></html>\n";
    return static_cast<bool>(o);
}

// ------------------------------------------------------------------ export: PDF

static std::string pdfEscape(const std::string& s) {
    std::string o;
    for (unsigned char c : s) {
        if (c == '(' || c == ')' || c == '\\') { o += '\\'; o += static_cast<char>(c); }
        else if (c >= 32 && c < 127) o += static_cast<char>(c);
        else if (c >= 0x80 && c < 0xC0) {}   // UTF-8 continuation byte: dropped
        else o += '?';
    }
    return o;
}

PdfWriter::PdfWriter() {}
void PdfWriter::newPage() { pages_.emplace_back(); }

void PdfWriter::text(double x, double y, double size, const std::string& s, bool bold, double r, double g, double b) {
    if (pages_.empty()) newPage();
    char buf[160];
    std::snprintf(buf, sizeof buf, "BT %.3f %.3f %.3f rg /%s %.1f Tf %.2f %.2f Td (", r, g, b, bold ? "F2" : "F1", size, x, kHeight - y);
    pages_.back() += buf + pdfEscape(s) + ") Tj ET\n";
}

void PdfWriter::line(double x1, double y1, double x2, double y2, double width, double gray) {
    if (pages_.empty()) newPage();
    char buf[160];
    std::snprintf(buf, sizeof buf, "%.3f G %.2f w %.2f %.2f m %.2f %.2f l S\n", gray, width, x1, kHeight - y1, x2, kHeight - y2);
    pages_.back() += buf;
}

void PdfWriter::line(double x1, double y1, double x2, double y2, double width, double r, double g, double b) {
    if (pages_.empty()) newPage();
    char buf[200];
    std::snprintf(buf, sizeof buf, "%.3f %.3f %.3f RG %.2f w 1 J %.2f %.2f m %.2f %.2f l S\n", r, g, b, width, x1, kHeight - y1, x2, kHeight - y2);
    pages_.back() += buf;
}

void PdfWriter::box(double x, double y, double w, double h, double r, double g, double b) {
    if (pages_.empty()) newPage();
    char buf[160];
    std::snprintf(buf, sizeof buf, "%.3f %.3f %.3f rg %.2f %.2f %.2f %.2f re f\n", r, g, b, x, kHeight - y - h, w, h);
    pages_.back() += buf;
}

double PdfWriter::textWidth(const std::string& s, double size, bool bold) {
    double w = 0;
    for (unsigned char c : s) {
        double cw = 0.55;
        if (c == ' ' || c == 'i' || c == 'l' || c == 'j' || c == '.' || c == ',' || c == ':' || c == 'I' || c == '\'' || c == '|') cw = 0.28;
        else if (c == 'm' || c == 'w' || c == 'M' || c == 'W') cw = 0.85;
        else if (std::isupper(c)) cw = 0.68;
        else if (std::isdigit(c)) cw = 0.556;
        w += cw;
    }
    return w * size * (bold ? 1.05 : 1.0);
}

bool PdfWriter::save(const std::string& path) const {
    std::vector<std::string> objs;   // object bodies, numbered from 1
    std::size_t nPages = pages_.empty() ? 1 : pages_.size();
    // 1 catalog, 2 pages, 3 F1, 4 F2, then (page, content) pairs
    objs.push_back("<< /Type /Catalog /Pages 2 0 R >>");
    std::string kids;
    for (std::size_t i = 0; i < nPages; ++i) kids += std::to_string(5 + 2 * i) + " 0 R ";
    objs.push_back("<< /Type /Pages /Kids [" + kids + "] /Count " + std::to_string(nPages) + " >>");
    objs.push_back("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>");
    objs.push_back("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica-Bold /Encoding /WinAnsiEncoding >>");
    for (std::size_t i = 0; i < nPages; ++i) {
        std::string content = pages_.empty() ? std::string() : pages_[i];
        char mb[64]; std::snprintf(mb, sizeof mb, "%.2f %.2f", kWidth, kHeight);
        objs.push_back("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 " + std::string(mb) + "] /Resources << /Font << /F1 3 0 R /F2 4 0 R >> >> /Contents " +
                       std::to_string(6 + 2 * i) + " 0 R >>");
        objs.push_back("<< /Length " + std::to_string(content.size()) + " >>\nstream\n" + content + "endstream");
    }
    std::string out = "%PDF-1.4\n%\xE2\xE3\xCF\xD3\n";
    std::vector<std::size_t> offsets;
    for (std::size_t i = 0; i < objs.size(); ++i) {
        offsets.push_back(out.size());
        out += std::to_string(i + 1) + " 0 obj\n" + objs[i] + "\nendobj\n";
    }
    std::size_t xref = out.size();
    out += "xref\n0 " + std::to_string(objs.size() + 1) + "\n0000000000 65535 f \n";
    for (auto off : offsets) { char b[32]; std::snprintf(b, sizeof b, "%010zu 00000 n \n", off); out += b; }
    out += "trailer\n<< /Size " + std::to_string(objs.size() + 1) + " /Root 1 0 R >>\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n";
    std::ofstream o(path, std::ios::binary);
    if (!o) return false;
    o << out;
    return static_cast<bool>(o);
}


bool RecordsDb::exportPdf(const std::string& traineeId, const std::string& path) const {
    const Trainee* t = findTrainee(traineeId);
    if (!t) return false;
    auto sess = sessionsFor(traineeId);
    PdfDoc d;
    d.footer = "IDS trainee record " + t->id + "  |  generated " + nowLocal();
    d.start();
    d.w.text(d.margin, d.y + 16, 16, "Indigenous Driving Simulator", true, 0.12, 0.16, 0.35);
    d.y += 22;
    d.w.text(d.margin, d.y + 12, 12, "Trainee performance record", false, 0.2, 0.2, 0.2);
    d.y += 18;

    d.heading("Trainee");
    d.table({0.2, 0.3, 0.2, 0.3}, {"Service number", t->id, "Rank", t->rank},
            {{"Name", t->name, "Unit", t->unit}, {"Course", t->course, "Training level", t->level}});
    if (!t->notes.empty()) d.para("Notes: " + t->notes);

    int passes = 0; double sum = 0;
    for (auto* s : sess) { passes += s->passed; sum += s->score; }
    d.heading("Summary");
    d.para(std::to_string(sess.size()) + " assessed sessions, " + std::to_string(passes) + " passed" +
           (sess.empty() ? std::string(".") : ", average score " + fmt("%.1f", sum / sess.size()) + "."));

    std::vector<std::vector<std::string>> rows;
    TraineeProgress sp = syllabusProgress(traineeId);
    if (!sp.levels.empty()) {
        d.heading("Syllabus: " + sp.syllabusTitle);
        for (auto& L : sp.levels)
            for (auto& l : L.lessons)
                rows.push_back({L.title + (L.credited ? " (credited)" : L.signedOff ? " (signed off)" : ""), l.title + (l.optional ? " (optional)" : ""),
                                std::string(lessonStateName(l.state)) + (l.overridden ? " (override)" : ""),
                                std::to_string(l.approved) + " of " + std::to_string(l.needed), fmt("%.1f", l.bestScore)});
        d.table({0.22, 0.4, 0.18, 0.12, 0.08}, {"Level", "Lesson", "Status", "Passes", "Best"}, rows, 2);
        for (auto& so : t->levelSignoffs.items())
            d.para("Level " + so.get("level", "") + " signed off by " + so.get("by_name", "") + " on " + so.get("at", "") + (so.get("comment", "").empty() ? "" : ": " + so.get("comment", "")), 8.5);
        rows.clear();
    }
    d.heading("Lesson progress");
    for (auto& p : progress(traineeId))
        rows.push_back({p.title.empty() ? p.lesson : p.title, p.level, std::to_string(p.attempts), std::to_string(p.passes),
                        fmt("%.1f", p.bestScore), fmt("%.1f", p.lastScore), p.passes ? "PASSED" : "NOT YET PASSED"});
    d.table({0.38, 0.11, 0.08, 0.07, 0.08, 0.1, 0.18}, {"Lesson", "Level", "Tries", "Passes", "Best", "Latest", "Status"}, rows, 6);

    d.heading("Session history");
    rows.clear();
    for (auto* s : sess)
        rows.push_back({s->startedAt.substr(0, 16), s->lessonTitle.empty() ? s->lesson : s->lessonTitle, s->vehicle,
                        fmt("%.1f", s->score) + "/" + fmt("%.0f", s->passMark), s->passed ? "PASS" : "FAIL", std::to_string(s->criticalErrors),
                        s->instructor, s->verified < 0 ? "not checked" : s->verified ? "verified" : "MISMATCH",
                        s->signoff.empty() ? (s->passed && s->finished ? "awaiting" : "") : s->signoff == "approved" ? "approved" : "REJECTED"});
    d.table({0.14, 0.25, 0.1, 0.09, 0.06, 0.05, 0.12, 0.1, 0.09}, {"Date", "Lesson", "Vehicle", "Score", "Result", "Crit.", "Instructor", "Replay", "Sign-off"}, rows, 4);

    for (auto* s : sess) {
        d.heading(s->startedAt.substr(0, 16) + "  " + (s->lessonTitle.empty() ? s->lesson : s->lessonTitle));
        d.para("Score " + fmt("%.1f", s->score) + " (pass mark " + fmt("%.0f", s->passMark) + "): " + (s->passed ? "PASS" : "FAIL") + ".  Finish: " + s->finishReason +
               ".  Duration " + fmt("%.0f", s->metrics.get("duration_s", 0.0)) + " s, distance " + fmt("%.0f", s->metrics.get("distance_m", 0.0)) +
               " m, max speed " + fmt("%.0f", s->metrics.get("max_speed_kph", 0.0)) + " km/h.  Vehicle: " + (s->vehicleName.empty() ? s->vehicle : s->vehicleName) + ".",
               9, false, s->passed ? 0.0 : 0.5, s->passed ? 0.3 : 0.0, 0.0);
        rows.clear();
        for (auto& e : s->events.items())
            rows.push_back({fmt("%.1f", e.get("t", 0.0)), e.get("rule", ""), e.get("message", ""), e.getBool("critical", false) ? "CRITICAL" : (e.get("penalty", 0.0) > 0 ? fmt("-%.1f", e.get("penalty", 0.0)) : std::string("0"))});
        if (!rows.empty()) d.table({0.1, 0.2, 0.55, 0.15}, {"Time (s)", "Rule", "Event", "Penalty"}, rows, 3);
        else d.para("No penalties recorded.", 9);
        for (auto& n : s->notes.items()) d.para("Instructor note at " + fmt("%.1f", n.get("t", 0.0)) + " s: " + n.get("text", ""), 8.5);
        if (!s->remarks.empty()) d.para("Instructor remarks: " + s->remarks, 9, true);
        if (!s->signoff.empty()) d.para("Chief instructor sign-off: " + signoffText(*s) + (s->signoffComment.empty() ? "" : ": " + s->signoffComment), 9, true);
    }

    d.need(90); d.y += 50;
    double cw = (PdfWriter::kWidth - 2 * d.margin) / 3;
    const char* sig[] = {"Instructor signature / date", "Trainee signature / date", "Chief instructor"};
    for (int i = 0; i < 3; ++i) {
        d.w.line(d.margin + i * cw, d.y, d.margin + i * cw + cw - 20, d.y, 0.6);
        d.w.text(d.margin + i * cw, d.y + 11, 8, sig[i]);
    }
    d.y += 24;
    d.para(kDisclaimer, 7.5, false, 0.4, 0.4, 0.4);
    return d.w.save(path);
}

// ------------------------------------------------------------------ driving tests

void RecordsDb::loadTests(const std::string& dataDir, std::vector<std::string>* problems) {
    tests_ = TestDefinition::loadFolder((fs::path(dataDir) / "tests").string(), problems);
    for (auto& td : tests_)   // display titles from the lesson files; report parts whose lesson is missing
        for (auto& p : td.parts) {
            fs::path lp = fs::path(dataDir) / "lessons" / (p.lesson + ".json");
            if (!fs::exists(lp)) { if (problems) problems->push_back("test " + td.id + ": lesson " + p.lesson + " not found"); continue; }
            if (p.title.empty()) { try { p.title = Json::loadFile(lp.string()).get("title", ""); } catch (const std::exception&) {} }
        }
}

const TestDefinition* RecordsDb::findTest(const std::string& id) const {
    for (auto& t : tests_) if (t.id == id) return &t;
    return nullptr;
}

std::vector<const TestAttempt*> RecordsDb::testAttemptsFor(const std::string& traineeId) const {
    std::vector<const TestAttempt*> out;
    for (auto it = attempts_.rbegin(); it != attempts_.rend(); ++it)
        if (traineeId.empty() || it->traineeId == traineeId) out.push_back(&*it);
    return out;
}

const TestAttempt* RecordsDb::findTestAttempt(const std::string& id) const {
    for (auto& a : attempts_) if (a.id == id) return &a;
    return nullptr;
}

const TestAttempt* RecordsDb::openTestAttempt(const std::string& traineeId) const {
    for (auto& a : attempts_) if (a.traineeId == traineeId && a.open()) return &a;
    return nullptr;
}

bool RecordsDb::testPassed(const std::string& traineeId, const std::string& testId) const {
    for (auto& a : attempts_) if (a.traineeId == traineeId && a.testId == testId && a.status == "passed") return true;
    return false;
}

bool RecordsDb::testEligible(const std::string& traineeId, const std::string& testId, std::string* why) const {
    const Trainee* t = findTrainee(traineeId);
    if (!t) { if (why) *why = "no such trainee " + traineeId; return false; }
    const TestDefinition* td = findTest(testId);
    if (!td) { if (why) *why = "no such test " + testId; return false; }
    return ids::testEligible(*td, *t, syllabusProgress(traineeId), testAttemptsFor(traineeId), nowLocal(), why);
}

TestResult RecordsDb::gradeAttempt(const TestAttempt& a) const {
    const TestDefinition* td = findTest(a.testId);
    if (!td) { TestResult r; r.reasons.push_back("test definition " + a.testId + " is not loaded"); return r; }
    std::vector<const SessionRecord*> ss;
    for (auto& id : a.sessions) if (const SessionRecord* s = findSession(id)) ss.push_back(s);
    return gradeTest(*td, a.sessions, ss);
}

bool RecordsDb::writeAttempt(const TestAttempt& a, std::string* error) {
    return atomicWrite((fs::path(dir_) / "tests" / (a.id + ".json")).string(), a.toJson().dump(2), error);
}

std::string RecordsDb::startTest(const std::string& traineeId, const std::string& testId, const std::string& station, std::string* error) {
    if (isRemote()) {
        Json req = Json::object(); req["op"] = "start_test"; req["trainee"] = traineeId; req["test"] = testId; req["station"] = station;
        Json rep;
        if (!remoteCall(req, &rep, error)) return "";
        sync(nullptr);
        return rep.get("id", "");
    }
    if (!require(Perm::RunSessions, error)) return "";
    std::string why;
    if (!testEligible(traineeId, testId, &why)) { if (error) *error = "not eligible: " + why; return ""; }
    const TestDefinition* td = findTest(testId);
    if (td->criteria.independentExaminer && !actor_.empty())
        for (auto& s : sessions_)
            if (s.traineeId == traineeId && s.testAttempt.empty() && s.instructorId == actor_) {
                if (error) *error = "the test needs an independent examiner: you have instructed this trainee (session " + s.id + ")";
                return "";
            }
    TestAttempt a;
    a.testId = td->id; a.testTitle = td->title; a.traineeId = traineeId; a.station = station;
    a.startedAt = nowLocal(); a.examinerId = actor_;
    if (const UserAccount* u = currentUser()) a.examiner = u->displayName();
    std::string stamp;
    for (char c : a.startedAt) if (std::isdigit(static_cast<unsigned char>(c))) stamp += c;
    if (stamp.size() >= 14) stamp = stamp.substr(0, 8) + "_" + stamp.substr(8, 6);
    std::string base = stamp + "_" + safeToken(traineeId) + "_" + safeToken(td->id);
    a.id = base;
    for (int n = 2; findTestAttempt(a.id); ++n) a.id = base + "_" + std::to_string(n);
    a.result = gradeAttempt(a).toJson();
    if (!writeAttempt(a, error)) return "";
    attempts_.push_back(a);
    std::stable_sort(attempts_.begin(), attempts_.end(), [](const TestAttempt& x, const TestAttempt& y) { return x.id < y.id; });
    touchAttempt(a.id);
    audit("start_test", a.id, traineeId + " " + td->id);
    return a.id;
}

bool RecordsDb::recordTestPart(const std::string& attemptId, const std::string& sessionId, std::string* error) {
    if (isRemote()) {
        Json req = Json::object(); req["op"] = "test_part"; req["id"] = attemptId; req["session"] = sessionId;
        return remoteCall(req, nullptr, error) && sync(error);
    }
    if (!require(Perm::RunSessions, error)) return false;
    auto it = std::find_if(attempts_.begin(), attempts_.end(), [&](const TestAttempt& a) { return a.id == attemptId; });
    if (it == attempts_.end()) { if (error) *error = "no such test attempt " + attemptId; return false; }
    if (!it->open()) { if (error) *error = "test attempt " + attemptId + " is already " + it->status; return false; }
    const TestDefinition* td = findTest(it->testId);
    if (!td) { if (error) *error = "test definition " + it->testId + " is not loaded"; return false; }
    auto sit = std::find_if(sessions_.begin(), sessions_.end(), [&](const SessionRecord& s) { return s.id == sessionId; });
    if (sit == sessions_.end()) { if (error) *error = "no such session " + sessionId; return false; }
    if (sit->traineeId != it->traineeId) { if (error) *error = "session " + sessionId + " belongs to another trainee"; return false; }
    if (!sit->testAttempt.empty()) { if (error) *error = "session " + sessionId + " is already part of test " + sit->testAttempt; return false; }
    if (sit->startedAt < it->startedAt) { if (error) *error = "session " + sessionId + " was driven before the test started"; return false; }
    std::size_t part = it->sessions.size();
    if (part >= td->parts.size()) { if (error) *error = "all parts of the test are already driven"; return false; }
    if (sit->lesson != td->parts[part].lesson) {
        if (error) *error = "part " + std::to_string(part + 1) + " of the test is " + td->parts[part].lesson + ", not " + sit->lesson;
        return false;
    }
    TestAttempt n = *it;
    n.sessions.push_back(sessionId);
    TestResult r = gradeAttempt(n);
    n.result = r.toJson();
    if (r.decided) { n.status = r.passed ? "passed" : "failed"; n.finishedAt = nowLocal(); }
    SessionRecord sn = *sit;
    sn.testAttempt = n.id;
    if (!writeSession(sn, error)) return false;
    *sit = sn;
    touchSession(sn.id);
    if (!writeAttempt(n, error)) return false;
    *it = n;
    touchAttempt(n.id);
    audit("test_part", n.id, sessionId + " part " + std::to_string(part + 1) + (r.decided ? std::string(" -> ") + (r.passed ? "PASS" : "FAIL") : ""));
    return true;
}

bool RecordsDb::abandonTest(const std::string& attemptId, const std::string& reason, std::string* error) {
    if (isRemote()) {
        Json req = Json::object(); req["op"] = "abandon_test"; req["id"] = attemptId; req["reason"] = reason;
        return remoteCall(req, nullptr, error) && sync(error);
    }
    if (!require(Perm::RunSessions, error)) return false;
    auto it = std::find_if(attempts_.begin(), attempts_.end(), [&](const TestAttempt& a) { return a.id == attemptId; });
    if (it == attempts_.end()) { if (error) *error = "no such test attempt " + attemptId; return false; }
    if (!it->open()) { if (error) *error = "test attempt " + attemptId + " is already " + it->status; return false; }
    if (reason.empty()) { if (error) *error = "give a reason for abandoning the test"; return false; }
    if (!it->examinerId.empty() && it->examinerId != actor_ && !can(Perm::SignOffSessions)) {
        if (error) *error = "only the examiner who started this test, or a chief instructor, may abandon it";
        return false;
    }
    // A test that can only end in FAIL is graded, not abandoned.
    TestResult r = gradeAttempt(*it);
    if (!r.reasons.empty()) { if (error) *error = "the test has already been failed (" + r.reasons.front() + ") and cannot be abandoned"; return false; }
    TestAttempt n = *it;
    n.status = "abandoned"; n.abandonReason = reason; n.finishedAt = nowLocal();
    n.result = r.toJson();
    if (!writeAttempt(n, error)) return false;
    *it = n;
    touchAttempt(n.id);
    audit("abandon_test", n.id, reason);
    return true;
}

bool RecordsDb::exportTestsCsv(const std::string& path, const std::string& traineeId) const {
    std::ofstream o(path, std::ios::binary);
    if (!o) return false;
    o << "attempt_id,test,test_title,trainee_id,rank,name,course,started_at,finished_at,status,parts_driven,parts_total,"
         "critical,serious,minor,average_score,reasons,examiner,station,sessions,abandon_reason\n";
    for (auto& a : attempts_) {
        if (!traineeId.empty() && a.traineeId != traineeId) continue;
        const Trainee* t = findTrainee(a.traineeId);
        const Json& r = a.result;
        std::string reasons, ss;
        for (auto& x : r["reasons"].items()) reasons += (reasons.empty() ? "" : "; ") + x.str();
        for (auto& x : a.sessions) ss += (ss.empty() ? "" : " ") + x;
        o << csvField(a.id) << ',' << csvField(a.testId) << ',' << csvField(a.testTitle) << ',' << csvField(a.traineeId) << ','
          << csvField(t ? t->rank : "") << ',' << csvField(t ? t->name : "") << ',' << csvField(t ? t->course : "") << ','
          << csvField(a.startedAt) << ',' << csvField(a.finishedAt) << ',' << (a.status == "passed" ? "PASS" : a.status == "failed" ? "FAIL" : a.status) << ','
          << a.sessions.size() << ',' << r["parts"].size() << ','
          << r.get("critical", 0.0) << ',' << r.get("serious", 0.0) << ',' << r.get("minor", 0.0) << ',' << fmt("%.1f", r.get("average_score", 0.0)) << ','
          << csvField(reasons) << ',' << csvField(a.examiner) << ',' << csvField(a.station) << ',' << csvField(ss) << ',' << csvField(a.abandonReason) << '\n';
    }
    return static_cast<bool>(o);
}

bool RecordsDb::exportTestPdf(const std::string& attemptId, const std::string& path) const {
    const TestAttempt* a = findTestAttempt(attemptId);
    if (!a) return false;
    const Trainee* t = findTrainee(a->traineeId);
    const TestDefinition* td = findTest(a->testId);
    TestResult r = gradeAttempt(*a);
    const Json& stored = a->result;
    PdfDoc d;
    d.footer = "IDS driving test result " + a->id + "  |  generated " + nowLocal();
    d.start();
    d.w.text(d.margin, d.y + 16, 16, "Indigenous Driving Simulator", true, 0.12, 0.16, 0.35);
    d.y += 22;
    d.w.text(d.margin, d.y + 12, 12, "Driving test result: " + (a->testTitle.empty() ? a->testId : a->testTitle), false, 0.2, 0.2, 0.2);
    d.y += 26;

    // the result banner
    bool pass = a->status == "passed", fail = a->status == "failed";
    std::string banner = pass ? "PASS" : fail ? "FAIL" : a->status == "abandoned" ? "ABANDONED (no result)" : "IN PROGRESS (no result yet)";
    double br = pass ? 0.86 : fail ? 0.98 : 0.93, bg = pass ? 0.95 : fail ? 0.87 : 0.93, bb = pass ? 0.88 : fail ? 0.85 : 0.93;
    d.w.box(d.margin, d.y, PdfWriter::kWidth - 2 * d.margin, 34, br, bg, bb);
    d.w.text(d.margin + 12, d.y + 23, 18, banner, true, pass ? 0.0 : fail ? 0.65 : 0.3, pass ? 0.42 : fail ? 0.0 : 0.3, pass ? 0.18 : 0.0);
    d.y += 44;

    d.heading("Candidate and test");
    d.table({0.2, 0.3, 0.2, 0.3}, {"Service number", a->traineeId, "Rank", t ? t->rank : ""},
            {{"Name", t ? t->name : "", "Unit", t ? t->unit : ""},
             {"Course", t ? t->course : "", "Test", a->testId},
             {"Started", a->startedAt.substr(0, 16), "Finished", a->finishedAt.substr(0, 16)},
             {"Examiner", a->examiner, "Station", a->station}});

    d.heading("Result by part");
    std::vector<std::vector<std::string>> rows;
    const Json& parts = stored["parts"];
    for (auto& p : parts.items())
        rows.push_back({p.get("title", ""), p.getBool("driven", false) ? fmt("%.1f", p.get("score", 0.0)) + "/" + fmt("%.0f", p.get("required", 0.0)) : "-",
                        p.getBool("driven", false) ? fmt("%.0f", p.get("critical", 0.0)) : "", p.getBool("driven", false) ? fmt("%.0f", p.get("serious", 0.0)) : "",
                        p.getBool("driven", false) ? fmt("%.0f", p.get("minor", 0.0)) : "",
                        !p.getBool("driven", false) ? (fail ? "not driven (stopped)" : "not driven") : p.getBool("passed", false) ? "PASS" : "FAIL"});
    d.table({0.42, 0.14, 0.1, 0.1, 0.1, 0.14}, {"Part", "Score", "Critical", "Serious", "Minor", "Part result"}, rows, 5);
    d.para("Totals: " + fmt("%.0f", stored.get("critical", 0.0)) + " critical, " + fmt("%.0f", stored.get("serious", 0.0)) + " serious, " +
           fmt("%.0f", stored.get("minor", 0.0)) + " minor faults; average score " + fmt("%.1f", stored.get("average_score", 0.0)) + ".", 9.5, true);
    if (fail) {
        d.heading("Why the test was failed");
        for (auto& x : stored["reasons"].items()) d.para("- " + x.str(), 9.5, false, 0.6, 0.0, 0.0);
    }
    if (a->status == "abandoned") d.para("Abandoned: " + a->abandonReason, 9.5, true);
    if (stored.get("summary", "") != r.summary() && td)
        d.para("Note: a re-grade with the test definition loaded now gives \"" + r.summary() + "\". The result above is the one recorded when the test ended.", 8.5, false, 0.5, 0.3, 0.0);

    if (td) {
        d.heading("Pass criteria");
        const TestCriteria& c = td->criteria;
        d.para("Each part: " + std::string(c.minPartScore >= 0 ? "score at least " + fmt("%.0f", c.minPartScore) : "the lesson's own pass mark") +
               ", no more than " + std::to_string(c.maxCritical) + " critical errors in the whole test. Whole test: at most " + std::to_string(c.maxSerious) +
               " serious faults (an event costing " + fmt("%.0f", c.seriousPenalty) + " points or more) and at most " + std::to_string(c.maxMinor) + " minor faults" +
               (c.minAverageScore >= 0 ? ", average score at least " + fmt("%.0f", c.minAverageScore) : std::string()) + ".", 9);
        if (!td->criteriaSource.empty()) d.para("Basis: " + td->criteriaSource, 8.5);
        if (!td->criteriaStatus.empty()) d.para(td->criteriaStatus, 8.5, true, td->placeholder() ? 0.6 : 0.0, td->placeholder() ? 0.35 : 0.42, 0.0);
    }

    d.heading("Faults recorded");
    for (std::size_t i = 0; i < a->sessions.size(); ++i) {
        const SessionRecord* s = findSession(a->sessions[i]);
        if (!s) continue;
        rows.clear();
        double sp = td ? td->criteria.seriousPenalty : 15;
        for (auto& e : s->events.items()) {
            double pen = e.get("penalty", 0.0);
            bool crit = e.getBool("critical", false);
            if (!crit && pen <= 0) continue;
            rows.push_back({fmt("%.1f", e.get("t", 0.0)), e.get("rule", ""), e.get("message", ""), crit ? "CRITICAL" : pen >= sp ? "serious" : "minor"});
        }
        d.para("Part " + std::to_string(i + 1) + ": " + (s->lessonTitle.empty() ? s->lesson : s->lessonTitle) + "  (session " + s->id + ")", 9.5, true);
        if (!rows.empty()) d.table({0.1, 0.2, 0.55, 0.15}, {"Time (s)", "Rule", "Event", "Class"}, rows);
        else d.para("No faults.", 9);
    }

    d.need(90); d.y += 50;
    double cw = (PdfWriter::kWidth - 2 * d.margin) / 3;
    const char* sig[] = {"Examiner signature / date", "Candidate signature / date", "Chief instructor"};
    for (int i = 0; i < 3; ++i) {
        d.w.line(d.margin + i * cw, d.y, d.margin + i * cw + cw - 20, d.y, 0.6);
        d.w.text(d.margin + i * cw, d.y + 11, 8, sig[i]);
    }
    d.y += 24;
    d.para(kDisclaimer, 7.5, false, 0.4, 0.4, 0.4);
    return d.w.save(path);
}

}  // namespace ids
