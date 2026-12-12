// IDS Engine - offline licences and the station register (see ids/licence.h, docs/LICENSING.md).
#include "ids/licence.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "ids/crypto.h"
#include "ids/update.h"
#include "monocypher.h"

#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
#ifndef RRF_SUBKEY_WOW6464KEY
#define RRF_SUBKEY_WOW6464KEY 0x00010000
#endif
#else
#include <unistd.h>
#ifdef __APPLE__
#include <uuid/uuid.h>
#endif
#endif

#ifndef IDS_VERSION_STRING
#define IDS_VERSION_STRING "0.0.0"
#endif

namespace fs = std::filesystem;

namespace ids {

const char* licenceStateName(LicenceState s) {
    switch (s) {
        case LicenceState::NotConfigured: return "not_configured";
        case LicenceState::Valid: return "valid";
        case LicenceState::Grace: return "grace";
        case LicenceState::Expired: return "expired";
        case LicenceState::NotListed: return "station_not_listed";
        case LicenceState::BadSignature: return "bad_signature";
        case LicenceState::Unreadable: return "unreadable";
        case LicenceState::Missing: return "missing";
        case LicenceState::ClockBack: return "clock_turned_back";
    }
    return "?";
}

// ---------------------------------------------------------------- licence data

Json LicenceData::toJson() const {
    Json j = Json::object();
    j["id"] = id; j["issued_to"] = issuedTo; j["site"] = site;
    j["issued"] = issued; j["expires"] = expires;
    j["grace_days"] = graceDays; j["max_stations"] = maxStations; j["serial"] = serial;
    Json f = Json::array();
    for (const auto& x : features) f.push(x);
    j["features"] = f;
    Json st = Json::array();
    for (const auto& s : stations) {
        Json e = Json::object();
        e["id"] = s.id; e["name"] = s.name; e["role"] = s.role;
        st.push(e);
    }
    j["stations"] = st;
    if (!notes.empty()) j["notes"] = notes;
    return j;
}

LicenceData LicenceData::fromJson(const Json& j) {
    LicenceData d;
    d.id = j.get("id", ""); d.issuedTo = j.get("issued_to", ""); d.site = j.get("site", "");
    d.issued = j.get("issued", ""); d.expires = j.get("expires", "");
    d.graceDays = static_cast<int>(j.get("grace_days", 30.0));
    d.maxStations = static_cast<int>(j.get("max_stations", 0.0));
    d.serial = static_cast<int>(j.get("serial", 1.0));
    for (const auto& f : j["features"].items()) d.features.push_back(f.str());
    for (const auto& s : j["stations"].items()) {
        LicensedStation e;
        e.id = s.get("id", ""); e.name = s.get("name", ""); e.role = s.get("role", "station");
        if (!e.id.empty()) d.stations.push_back(e);
    }
    d.notes = j.get("notes", "");
    return d;
}

const LicensedStation* LicenceData::find(const std::string& stationId) const {
    for (const auto& s : stations) if (s.id == stationId) return &s;
    for (const auto& s : stations) if (s.id == "*") return &s;
    return nullptr;
}

Json LicenceStatus::toJson() const {
    Json j = Json::object();
    j["state"] = licenceStateName(state); j["message"] = message; j["station_id"] = stationId;
    j["mode"] = mode; j["licence_id"] = data.id; j["site"] = data.site; j["expires"] = data.expires;
    j["days_left"] = daysLeft; j["serial"] = data.serial;
    if (const LicensedStation* s = data.find(stationId)) j["station_name"] = s->name;
    return j;
}

static std::string readText(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return {};
    std::ostringstream ss; ss << f.rdbuf();
    return ss.str();
}

static std::string trim(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    std::size_t b = 0;
    while (b < s.size() && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    return s.substr(b);
}

LicencePolicy LicencePolicy::load(const std::string& dir) {
    LicencePolicy p;
    std::error_code ec;
    if (!fs::exists(dir + "/policy.json", ec)) return p;
    try {
        Json j = Json::loadFile(dir + "/policy.json");
        std::string m = j.get("mode", "off");
        if (m == "off" || m == "warn" || m == "block") p.mode = m;
        p.contact = j.get("contact", "");
    } catch (...) {}
    return p;
}

namespace licence {

// ---------------------------------------------------------------- station ID

std::string stationIdFrom(const std::string& machineId) {
    std::string h = toHex(sha256("ids-station-v1|" + trim(machineId)));
    std::string out;
    for (int i = 0; i < 16; ++i) {
        if (i && i % 4 == 0) out += '-';
        out += static_cast<char>(std::toupper(static_cast<unsigned char>(h[static_cast<std::size_t>(i)])));
    }
    return out;
}

static std::string machineId() {
#ifdef _WIN32
    char buf[128] = {0};
    DWORD size = sizeof buf;
    if (RegGetValueA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Cryptography", "MachineGuid", RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, buf, &size) == ERROR_SUCCESS)
        return buf;
    return hostName();
#elif defined(__APPLE__)
    uuid_t u{};
    timespec wait{1, 0};
    if (gethostuuid(u, &wait) == 0) {   // the Mac's hardware UUID (IOPlatformUUID)
        uuid_string_t s;
        uuid_unparse_upper(u, s);
        return s;
    }
    return hostName();
#else
    for (const char* p : {"/etc/machine-id", "/var/lib/dbus/machine-id"}) {
        std::string s = trim(readText(p));
        if (!s.empty()) return s;
    }
    return hostName();
#endif
}

std::string stationId() {
    if (const char* o = std::getenv("IDS_STATION_ID_SOURCE")) return stationIdFrom(o);   // tests / cloned images
    return stationIdFrom(machineId());
}

std::string hostName() {
    char b[256] = {0};
#ifdef _WIN32
    DWORD n = sizeof b;
    if (GetComputerNameA(b, &n)) return b;
    return "unknown";
#else
    if (gethostname(b, sizeof b - 1) == 0) return b;
    return "unknown";
#endif
}

// ---------------------------------------------------------------- signatures

bool generateKeyPair(std::string& secretHex, std::string& publicHex) {
    std::string seed = randomBytes(32);
    if (seed.size() != 32) return false;
    uint8_t s[32], sk[64], pk[32];
    std::memcpy(s, seed.data(), 32);
    crypto_eddsa_key_pair(sk, pk, s);   // wipes s
    secretHex = toHex(std::string(reinterpret_cast<char*>(sk), 64));
    publicHex = toHex(std::string(reinterpret_cast<char*>(pk), 32));
    crypto_wipe(sk, sizeof sk);
    return true;
}

std::string sign(const std::string& message, const std::string& secretHex) {
    std::string sk = fromHex(trim(secretHex));
    if (sk.size() != 64) return "";
    uint8_t sig[64];
    crypto_eddsa_sign(sig, reinterpret_cast<const uint8_t*>(sk.data()), reinterpret_cast<const uint8_t*>(message.data()), message.size());
    std::fill(sk.begin(), sk.end(), '\0');
    return toHex(std::string(reinterpret_cast<char*>(sig), 64));
}

bool verify(const std::string& message, const std::string& signatureHex, const std::string& publicHex) {
    std::string sig = fromHex(trim(signatureHex)), pk = fromHex(trim(publicHex));
    if (sig.size() != 64 || pk.size() != 32) return false;
    return crypto_eddsa_check(reinterpret_cast<const uint8_t*>(sig.data()), reinterpret_cast<const uint8_t*>(pk.data()),
                              reinterpret_cast<const uint8_t*>(message.data()), message.size()) == 0;
}

std::string keyId(const std::string& publicHex) {
    std::string pk = fromHex(trim(publicHex));
    return pk.empty() ? "" : toHex(sha256(pk)).substr(0, 8);
}

Json makeLicenceFile(const LicenceData& d, const std::string& secretHex, std::string* err) {
    if (d.maxStations > 0 && static_cast<int>(d.stations.size()) > d.maxStations) {
        if (err) *err = "licence lists " + std::to_string(d.stations.size()) + " stations but allows " + std::to_string(d.maxStations);
        return Json();
    }
    std::string sk = fromHex(trim(secretHex));
    if (sk.size() != 64) { if (err) *err = "not an issuer secret key"; return Json(); }
    std::string pubHex = toHex(sk.substr(32));   // Monocypher keeps the public key in the second half
    std::string payload = d.toJson().dump(2);
    Json f = Json::object();
    f["format"] = "ids-licence-1";
    f["key_id"] = keyId(pubHex);
    f["payload"] = payload;
    f["signature"] = sign(payload, secretHex);
    return f;
}

bool openLicenceFile(const Json& file, const std::vector<std::string>& trustedKeys, LicenceData& out, std::string* err) {
    if (!file.isObject() || file.get("format", "") != "ids-licence-1" || !file["payload"].isString()) {
        if (err) *err = "not an IDS licence file";
        return false;
    }
    const std::string& payload = file["payload"].str();
    const std::string sig = file.get("signature", "");
    bool ok = false;
    for (const auto& k : trustedKeys) if (verify(payload, sig, k)) { ok = true; break; }
    if (!ok) {
        if (err) *err = trustedKeys.empty() ? "no issuer key installed on this station" : "signature does not match any installed issuer key (file changed, or signed by another issuer)";
        return false;
    }
    try { out = LicenceData::fromJson(Json::parse(payload)); }
    catch (const std::exception& e) { if (err) *err = std::string("licence text unreadable: ") + e.what(); return false; }
    return true;
}

Json makeRequest(const std::string& name, const std::string& role, const std::string& site) {
    Json r = Json::object();
    r["format"] = "ids-licence-request-1";
    r["station_id"] = stationId();
    r["name"] = name.empty() ? hostName() : name;
    r["role"] = role.empty() ? "station" : role;
    r["host"] = hostName();
    r["site"] = site;
    r["software_version"] = IDS_VERSION_STRING;
    r["created"] = today();
    return r;
}

// ---------------------------------------------------------------- dates

static bool parseDate(const std::string& s, long& days) {
    int y = 0, m = 0, d = 0;
    if (s.size() != 10 || std::sscanf(s.c_str(), "%4d-%2d-%2d", &y, &m, &d) != 3 || m < 1 || m > 12 || d < 1 || d > 31) return false;
    // days from civil (Howard Hinnant)
    y -= m <= 2;
    const long era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153 * static_cast<unsigned>(m + (m > 2 ? -3 : 9)) + 2) / 5 + static_cast<unsigned>(d) - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    days = era * 146097 + static_cast<long>(doe) - 719468;
    return true;
}

bool daysBetween(const std::string& a, const std::string& b, int& days) {
    long da = 0, db = 0;
    if (!parseDate(a, da) || !parseDate(b, db)) return false;
    days = static_cast<int>(db - da);
    return true;
}

std::string today() {
    std::time_t t = std::time(nullptr);
    char b[16]; std::strftime(b, sizeof b, "%Y-%m-%d", std::localtime(&t));
    return b;
}

// ---------------------------------------------------------------- checks

LicenceStatus check(const Json& file, const std::vector<std::string>& keys, const std::string& sid, const std::string& date) {
    LicenceStatus st;
    st.stationId = sid;
    std::string err;
    if (!openLicenceFile(file, keys, st.data, &err)) {
        st.state = file.isObject() && file.get("format", "") == "ids-licence-1" ? LicenceState::BadSignature : LicenceState::Unreadable;
        st.message = err;
        return st;
    }
    const LicensedStation* me = st.data.find(sid);
    if (!me) {
        st.state = LicenceState::NotListed;
        st.message = "station " + sid + " is not on licence " + st.data.id + " (send this station's request file to the issuer)";
        return st;
    }
    if (st.data.expires.empty()) {
        st.state = LicenceState::Valid; st.daysLeft = 99999;
        st.message = "licence " + st.data.id + " valid (no end date)";
        return st;
    }
    int left = 0;
    if (!daysBetween(date, st.data.expires, left)) { st.state = LicenceState::Unreadable; st.message = "bad expiry date in licence"; return st; }
    st.daysLeft = left;
    if (left >= 0) { st.state = LicenceState::Valid; st.message = "licence " + st.data.id + " valid until " + st.data.expires; }
    else if (-left <= st.data.graceDays) {
        st.state = LicenceState::Grace;
        st.message = "licence " + st.data.id + " expired on " + st.data.expires + "; " + std::to_string(st.data.graceDays + left) + " days of grace left";
    } else { st.state = LicenceState::Expired; st.message = "licence " + st.data.id + " expired on " + st.data.expires; }
    return st;
}

std::vector<std::string> licenceDirs(const std::string& dataDir) {
    std::vector<std::string> d = {dataDir + "/licence"};
#ifdef _WIN32
    const char* pd = std::getenv("ProgramData");
    d.push_back(std::string(pd ? pd : "C:\\ProgramData") + "\\IDS-Simulator\\licence");
#elif defined(__APPLE__)
    d.push_back("/Library/Application Support/IDS-Simulator/licence");
#else
    d.push_back("/etc/ids-simulator/licence");
#endif
    return d;
}

std::vector<std::string> trustedKeys(const std::string& dataDir) {
    std::vector<std::string> keys;
    std::error_code ec;
    for (const auto& dir : licenceDirs(dataDir))
        for (const auto& e : fs::directory_iterator(dir, ec)) {
            if (e.path().extension() != ".pub") continue;
            std::string k = trim(readText(e.path().string()));
            // the file may carry comment lines; the key is the 64-hex-char line
            std::istringstream is(k);
            for (std::string l; std::getline(is, l);) { l = trim(l); if (l.size() == 64 && fromHex(l).size() == 32) keys.push_back(l); }
        }
    return keys;
}

LicenceStatus checkInstalled(const std::string& dataDir) {
    std::error_code ec;
    LicencePolicy pol;
    std::string licPath;
    for (const auto& dir : licenceDirs(dataDir)) {
        LicencePolicy p = LicencePolicy::load(dir);
        if (fs::exists(dir + "/policy.json", ec) && pol.mode == "off") pol = p;
        if (licPath.empty() && fs::exists(dir + "/licence.json", ec)) licPath = dir + "/licence.json";
    }
    std::vector<std::string> keys = trustedKeys(dataDir);
    LicenceStatus st;
    if (keys.empty() && licPath.empty()) {
        st.stationId = stationId();
        st.state = pol.mode == "off" ? LicenceState::NotConfigured : LicenceState::Missing;
        st.message = pol.mode == "off" ? "licensing not set up on this station" : "no issuer key or licence installed";
    } else if (licPath.empty()) {
        st.stationId = stationId();
        st.state = LicenceState::Missing;
        st.message = "no licence.json installed (ids_licence install FILE)";
    } else {
        Json f;
        try { f = Json::loadFile(licPath); } catch (...) {}
        st = check(f, keys, stationId(), today());
    }
    st.mode = pol.mode;
    if (!pol.contact.empty() && !st.usable()) st.message += " - contact " + pol.contact;

    // clock turned back: keep the latest date this station has seen next to the update status
    const std::string seen = (fs::path(updateStatusPath()).parent_path() / "licence_seen.json").string();
    std::string last;
    try { if (fs::exists(seen, ec)) last = Json::loadFile(seen).get("date", ""); } catch (...) {}
    int back = 0;
    const std::string now = today();
    if (!last.empty() && daysBetween(now, last, back) && back > 1 && st.state != LicenceState::NotConfigured) {
        st.state = LicenceState::ClockBack;
        st.message = "the computer's date (" + now + ") is earlier than one already seen (" + last + "); set the correct date";
    } else if (last.empty() || back < 0) {
        fs::create_directories(fs::path(seen).parent_path(), ec);
        Json j = Json::object(); j["date"] = now;
        try { j.saveFile(seen); } catch (...) {}
    }
    return st;
}

}  // namespace licence
}  // namespace ids
