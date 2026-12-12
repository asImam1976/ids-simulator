// ids_licence - offline licences and the station register (docs/LICENSING.md). Never goes online.
//
// On the issuer's offline PC (once):     ids_licence keygen --out issuer
// On each station:                       ids_licence request --name "Rig 3" --out rig3.req.json
// Issuer, with all the request files:    ids_licence issue --key issuer/issuer.key --id NA-2026-001
//                                            --to "Nigerian Army" --site "..." --expires 2027-12-31
//                                            --request rig1.req.json --request rig2.req.json --out licence.json
// On each station (with the issuer.pub): ids_licence trust issuer.pub && ids_licence install licence.json
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "ids/licence.h"
#include "ids/update.h"

using namespace ids;
namespace fs = std::filesystem;

static void usage() {
    std::printf(
        "usage: ids_licence <command> [options]\n"
        "  id                                  print this computer's station ID\n"
        "  request [--name N] [--role R] [--site S] [--out FILE]\n"
        "                                      write this station's request file for the issuer\n"
        "  status [--data DIR] [--json]        licence state of this station\n"
        "  trust KEY.pub [--data DIR]          install the issuer's public key on this station\n"
        "  install LICENCE.json [--data DIR]   check and install a licence on this station\n"
        "  policy off|warn|block [--contact TEXT] [--data DIR]\n"
        "                                      what stations do without a valid licence (default off)\n"
        "  show LICENCE.json [--key KEY.pub]   list a licence and its stations\n"
        "issuer (on the offline issuing PC):\n"
        "  keygen --out DIR                    new issuer key pair: DIR/issuer.key (keep secret), DIR/issuer.pub\n"
        "  issue --key issuer.key --id ID --to ORG --site SITE [--expires YYYY-MM-DD] [--grace DAYS]\n"
        "        [--max N] [--feature F]... [--request FILE]... [--station ID:NAME[:ROLE]]... [--notes T] --out FILE\n"
        "  add --licence FILE --key issuer.key [--request FILE]... [--station ID:NAME[:ROLE]]... --out FILE\n"
        "  remove --licence FILE --key issuer.key --station ID... --out FILE\n"
        "  renew --licence FILE --key issuer.key --expires YYYY-MM-DD --out FILE\n"
        "roles: station, instructor, records_server. --station '*:Any station' licenses every PC of the site.\n");
}

static std::string readText(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    std::ostringstream ss; ss << f.rdbuf();
    return ss.str();
}

static std::string keyLine(const std::string& text, std::size_t len) {
    std::istringstream is(text);
    for (std::string l; std::getline(is, l);) {
        while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.pop_back();
        if (l.size() == len) return l;
    }
    return "";
}

static bool addStationArg(LicenceData& d, const std::string& spec) {
    std::vector<std::string> parts;
    std::string cur;
    for (char c : spec) { if (c == ':') { parts.push_back(cur); cur.clear(); } else cur += c; }
    parts.push_back(cur);
    if (parts[0].empty()) return false;
    LicensedStation s;
    s.id = parts[0]; s.name = parts.size() > 1 ? parts[1] : parts[0]; s.role = parts.size() > 2 ? parts[2] : "station";
    for (auto& e : d.stations) if (e.id == s.id) { e = s; return true; }
    d.stations.push_back(s);
    return true;
}

static bool addRequest(LicenceData& d, const std::string& path) {
    try {
        Json r = Json::loadFile(path);
        if (r.get("format", "") != "ids-licence-request-1" || r.get("station_id", "").empty()) { std::fprintf(stderr, "%s is not a station request file\n", path.c_str()); return false; }
        return addStationArg(d, r["station_id"].str() + ":" + r.get("name", "") + ":" + r.get("role", "station"));
    } catch (const std::exception& e) { std::fprintf(stderr, "%s: %s\n", path.c_str(), e.what()); return false; }
}

static void printLicence(const LicenceData& d) {
    std::printf("licence %s (serial %d)\n  issued to %s, site %s\n  issued %s, expires %s (grace %d days)\n",
                d.id.c_str(), d.serial, d.issuedTo.c_str(), d.site.c_str(), d.issued.c_str(), d.expires.empty() ? "never" : d.expires.c_str(), d.graceDays);
    if (!d.features.empty()) { std::printf("  features:"); for (auto& f : d.features) std::printf(" %s", f.c_str()); std::printf("\n"); }
    std::printf("  stations (%zu%s):\n", d.stations.size(), d.maxStations > 0 ? (" of " + std::to_string(d.maxStations)).c_str() : "");
    for (auto& s : d.stations) std::printf("    %-20s %-14s %s\n", s.id.c_str(), s.role.c_str(), s.name.c_str());
}

static bool writeSigned(const LicenceData& d, const std::string& keyPath, const std::string& out) {
    std::string secret = keyLine(readText(keyPath), 128);
    if (secret.empty()) { std::fprintf(stderr, "%s is not an issuer secret key\n", keyPath.c_str()); return false; }
    std::string err;
    Json f = licence::makeLicenceFile(d, secret, &err);
    if (f.isNull()) { std::fprintf(stderr, "cannot sign: %s\n", err.c_str()); return false; }
    f.saveFile(out);
    printLicence(d);
    std::printf("signed licence written to %s (key %s)\n", out.c_str(), f["key_id"].str().c_str());
    return true;
}

// The licence folder in the data directory (created if needed); writing may need administrator rights.
static std::string licenceDir(const std::string& dataDir) {
    std::string d = licence::licenceDirs(dataDir).front();
    std::error_code ec;
    fs::create_directories(d, ec);
    return d;
}

int main(int argc, char** argv) {
    if (argc < 2) { usage(); return 2; }
    std::string cmd = argv[1];
    std::string dataDir = "data", out, key, lic, id, to, site, expires, name, role, notes, contact, pub;
    int grace = 30, maxN = 0;
    bool json = false;
    std::vector<std::string> requests, stations, features, positional;
    for (int i = 2; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "--data") dataDir = next();
        else if (a == "--out") out = next();
        else if (a == "--key") key = next();
        else if (a == "--licence") lic = next();
        else if (a == "--id") id = next();
        else if (a == "--to") to = next();
        else if (a == "--site") site = next();
        else if (a == "--expires") expires = next();
        else if (a == "--grace") grace = std::atoi(next().c_str());
        else if (a == "--max") maxN = std::atoi(next().c_str());
        else if (a == "--feature") features.push_back(next());
        else if (a == "--request") requests.push_back(next());
        else if (a == "--station") stations.push_back(next());
        else if (a == "--name") name = next();
        else if (a == "--role") role = next();
        else if (a == "--notes") notes = next();
        else if (a == "--contact") contact = next();
        else if (a == "--json") json = true;
        else if (a == "--help" || a == "-h") { usage(); return 0; }
        else if (!a.empty() && a[0] != '-') positional.push_back(a);
        else { usage(); return 2; }
    }
    try {
        if (cmd == "id") { std::printf("%s\n", licence::stationId().c_str()); return 0; }
        if (cmd == "request") {
            Json r = licence::makeRequest(name, role, site);
            if (out.empty()) out = "station_" + r["station_id"].str() + ".req.json";
            r.saveFile(out);
            std::printf("station %s (%s): request written to %s\nSend it to the licence issuer (USB stick or shared folder).\n",
                        r["station_id"].str().c_str(), r["name"].str().c_str(), out.c_str());
            return 0;
        }
        if (cmd == "status") {
            LicenceStatus st = licence::checkInstalled(dataDir);
            if (json) { std::puts(st.toJson().dump(2).c_str()); return 0; }
            std::printf("station ID %s\nstate %s: %s\npolicy %s\n", st.stationId.c_str(), licenceStateName(st.state), st.message.c_str(), st.mode.c_str());
            return st.usable() ? 0 : 1;
        }
        if (cmd == "trust") {
            if (positional.empty()) { usage(); return 2; }
            std::string k = keyLine(readText(positional[0]), 64);
            if (k.empty()) { std::fprintf(stderr, "%s is not an issuer public key\n", positional[0].c_str()); return 1; }
            std::string dest = licenceDir(dataDir) + "/issuer_" + licence::keyId(k) + ".pub";
            std::ofstream f(dest);
            f << "# IDS licence issuer public key " << licence::keyId(k) << "\n" << k << "\n";
            if (!f) { std::fprintf(stderr, "cannot write %s (run as administrator?)\n", dest.c_str()); return 1; }
            std::printf("issuer key %s trusted: %s\n", licence::keyId(k).c_str(), dest.c_str());
            return 0;
        }
        if (cmd == "install") {
            if (positional.empty()) { usage(); return 2; }
            Json f = Json::loadFile(positional[0]);
            LicenceStatus st = licence::check(f, licence::trustedKeys(dataDir), licence::stationId(), licence::today());
            if (st.state == LicenceState::BadSignature || st.state == LicenceState::Unreadable) {
                std::fprintf(stderr, "not installed: %s\n", st.message.c_str()); return 1;
            }
            // a re-issued licence must not be replaced by an older one
            std::string dest = licenceDir(dataDir) + "/licence.json";
            std::error_code ec;
            if (fs::exists(dest, ec)) {
                LicenceData old;
                if (licence::openLicenceFile(Json::loadFile(dest), licence::trustedKeys(dataDir), old) && old.id == st.data.id && old.serial > st.data.serial) {
                    std::fprintf(stderr, "not installed: this station already has serial %d of %s, newer than serial %d\n", old.serial, old.id.c_str(), st.data.serial);
                    return 1;
                }
            }
            f.saveFile(dest);
            std::printf("installed %s (serial %d) to %s\nthis station: %s\n", st.data.id.c_str(), st.data.serial, dest.c_str(), st.message.c_str());
            return 0;
        }
        if (cmd == "policy") {
            if (positional.empty() || (positional[0] != "off" && positional[0] != "warn" && positional[0] != "block")) { usage(); return 2; }
            Json p = Json::object();
            p["mode"] = positional[0];
            if (!contact.empty()) p["contact"] = contact;
            std::string dest = licenceDir(dataDir) + "/policy.json";
            p.saveFile(dest);
            std::printf("licence policy %s written to %s\n", positional[0].c_str(), dest.c_str());
            return 0;
        }
        if (cmd == "show") {
            if (positional.empty()) { usage(); return 2; }
            Json f = Json::loadFile(positional[0]);
            std::vector<std::string> keys = key.empty() ? licence::trustedKeys(dataDir) : std::vector<std::string>{keyLine(readText(key), 64)};
            LicenceData d;
            std::string err;
            if (!licence::openLicenceFile(f, keys, d, &err)) {
                std::fprintf(stderr, "signature NOT verified: %s\n", err.c_str());
                try { d = LicenceData::fromJson(Json::parse(f["payload"].str())); } catch (...) { return 1; }
                printLicence(d);
                return 1;
            }
            std::printf("signature verified (key %s)\n", f.get("key_id", "").c_str());
            printLicence(d);
            return 0;
        }
        if (cmd == "keygen") {
            if (out.empty()) { usage(); return 2; }
            std::error_code ec;
            fs::create_directories(out, ec);
            std::string kp = out + "/issuer.key", pp = out + "/issuer.pub";
            if (fs::exists(kp, ec)) { std::fprintf(stderr, "%s already exists; not overwritten\n", kp.c_str()); return 1; }
            std::string sk, pk;
            if (!licence::generateKeyPair(sk, pk)) { std::fprintf(stderr, "no random source\n"); return 1; }
            std::ofstream(kp) << "# IDS licence ISSUER SECRET KEY - keep on the offline issuing PC, back it up, never copy to stations\n" << sk << "\n";
            std::ofstream(pp) << "# IDS licence issuer public key " << licence::keyId(pk) << " - install on every station (ids_licence trust)\n" << pk << "\n";
            std::printf("issuer key %s:\n  secret %s (keep safe)\n  public %s (copy to stations)\n", licence::keyId(pk).c_str(), kp.c_str(), pp.c_str());
            return 0;
        }
        if (cmd == "issue" || cmd == "add" || cmd == "remove" || cmd == "renew") {
            if (key.empty() || out.empty()) { usage(); return 2; }
            LicenceData d;
            if (cmd == "issue") {
                if (id.empty() || to.empty()) { std::fprintf(stderr, "issue needs --id and --to\n"); return 2; }
                d.id = id; d.issuedTo = to; d.site = site; d.expires = expires; d.graceDays = grace; d.maxStations = maxN;
                d.features = features; d.notes = notes; d.serial = 1;
            } else {
                if (lic.empty()) { usage(); return 2; }
                std::string pubOfKey;
                {   // check the old licence against this issuer key before building on it
                    std::string secret = keyLine(readText(key), 128);
                    if (secret.size() == 128) pubOfKey = secret.substr(64);
                }
                std::string err;
                if (!licence::openLicenceFile(Json::loadFile(lic), {pubOfKey}, d, &err)) { std::fprintf(stderr, "%s: %s\n", lic.c_str(), err.c_str()); return 1; }
                d.serial += 1;
                if (cmd == "renew") { if (expires.empty()) { usage(); return 2; } d.expires = expires; }
                if (maxN > 0) d.maxStations = maxN;
                if (cmd == "remove") {
                    for (const auto& sid : stations) {
                        std::size_t before = d.stations.size();
                        d.stations.erase(std::remove_if(d.stations.begin(), d.stations.end(), [&](const LicensedStation& s) { return s.id == sid; }), d.stations.end());
                        if (d.stations.size() == before) std::fprintf(stderr, "warning: station %s was not on the licence\n", sid.c_str());
                    }
                    stations.clear();
                }
            }
            d.issued = licence::today();
            for (const auto& r : requests) if (!addRequest(d, r)) return 1;
            for (const auto& s : stations) if (!addStationArg(d, s)) { std::fprintf(stderr, "bad --station %s\n", s.c_str()); return 2; }
            if (!expires.empty()) { int dd = 0; if (!licence::daysBetween(d.issued, expires, dd)) { std::fprintf(stderr, "bad date %s (use YYYY-MM-DD)\n", expires.c_str()); return 2; } }
            return writeSigned(d, key, out) ? 0 : 1;
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
    usage();
    return 2;
}
