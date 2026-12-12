// IDS Engine - offline licences and the station register (docs/LICENSING.md).
//
// Built for barracks with no internet: nothing here ever goes online. The licence issuer (the
// Nigerian Army's simulator administrator) keeps a signing key on an offline PC; each station has a
// station ID worked out from its own machine ID. Stations send a small request file (USB stick or
// the instructor PC's share), the issuer signs one licence file listing every station of the site,
// and the same file is copied to every station. Stations check it with the issuer's public key.
//
// Checking is off unless a site turns it on (data/licence/policy.json "mode": off | warn | block),
// so installing this changes nothing on stations already in use.
#pragma once
#include <string>
#include <vector>

#include "ids/json.h"

namespace ids {

struct LicensedStation {
    std::string id;       // "ABCD-EF01-2345-6789", or "*" for any station of the site
    std::string name;     // "Rig 3", "Instructor PC"
    std::string role = "station";   // station | instructor | records_server
};

struct LicenceData {
    std::string id;                 // "NA-2026-001"
    std::string issuedTo;           // "Nigerian Army ..."
    std::string site;               // barracks / school
    std::string issued, expires;    // YYYY-MM-DD; expires empty = no end date
    int graceDays = 30;             // keeps working (with a warning) this long after expiry
    int maxStations = 0;            // 0 = no limit
    int serial = 1;                 // goes up on every re-issue (adding or removing a station)
    std::vector<std::string> features;   // informational: "driving", "armoured", "articulated" ...
    std::vector<LicensedStation> stations;
    std::string notes;
    Json toJson() const;
    static LicenceData fromJson(const Json& j);
    const LicensedStation* find(const std::string& stationId) const;
};

enum class LicenceState { NotConfigured, Valid, Grace, Expired, NotListed, BadSignature, Unreadable, Missing, ClockBack };
const char* licenceStateName(LicenceState s);

struct LicenceStatus {
    LicenceState state = LicenceState::NotConfigured;
    std::string message;
    std::string stationId;
    std::string mode = "off";       // policy: off | warn | block
    int daysLeft = 0;               // to expiry (negative in grace)
    LicenceData data;
    bool usable() const { return state == LicenceState::Valid || state == LicenceState::Grace || state == LicenceState::NotConfigured; }
    // What the station should do under its policy: show nothing, show a warning, or refuse to run.
    bool shouldWarn() const { return mode != "off" && state != LicenceState::Valid; }
    bool shouldBlock() const { return mode == "block" && !usable(); }
    Json toJson() const;
};

struct LicencePolicy {
    std::string mode = "off";
    std::string contact;            // shown on unlicensed stations ("Simulator admin, ext 2214")
    static LicencePolicy load(const std::string& dir);
};

namespace licence {

// This computer's station ID (hash of the OS machine ID: /etc/machine-id, or the Windows MachineGuid).
std::string stationId();
std::string stationIdFrom(const std::string& machineId);
std::string hostName();

// Issuer keys (EdDSA, Monocypher). Hex text: secret 128 chars, public 64 chars.
bool generateKeyPair(std::string& secretHex, std::string& publicHex);
std::string sign(const std::string& message, const std::string& secretHex);   // signature hex, "" on bad key
bool verify(const std::string& message, const std::string& signatureHex, const std::string& publicHex);
std::string keyId(const std::string& publicHex);   // first 8 hex chars of SHA-256 of the key

// Licence file: {"format":"ids-licence-1","key_id":..,"payload":"<licence JSON text>","signature":..}.
// The signature covers the payload text exactly, so it never depends on how JSON is re-written.
Json makeLicenceFile(const LicenceData& d, const std::string& secretHex, std::string* err = nullptr);
bool openLicenceFile(const Json& file, const std::vector<std::string>& trustedKeys, LicenceData& out, std::string* err = nullptr);

// Request file a station sends to the issuer.
Json makeRequest(const std::string& name, const std::string& role, const std::string& site);

// Days between two YYYY-MM-DD dates (b - a); false on a bad date.
bool daysBetween(const std::string& a, const std::string& b, int& days);
std::string today();   // local date, YYYY-MM-DD

// Pure check (tests): the licence file against trusted keys, this station and a date.
LicenceStatus check(const Json& file, const std::vector<std::string>& trustedKeys, const std::string& stationId, const std::string& date);

// Folders searched for issuer keys (*.pub), licence.json and policy.json: <data>/licence, then
// %ProgramData%\IDS-Simulator\licence (Windows) or /etc/ids-simulator/licence (Linux).
std::vector<std::string> licenceDirs(const std::string& dataDir);
std::vector<std::string> trustedKeys(const std::string& dataDir);

// The installed licence of this station, with the site policy and a clock-turned-back check.
LicenceStatus checkInstalled(const std::string& dataDir);

}  // namespace licence
}  // namespace ids
