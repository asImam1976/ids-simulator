// IDS Engine - tests for deployment features: on-screen languages (i18n.h, docs/LANGUAGES.md),
// the update check (update.h, docs/UPDATES.md) and offline licences (licence.h, docs/LICENSING.md).
// No network: the update tests use recorded GitHub replies and a temporary offline folder.
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include "ids/crypto.h"
#include "ids/i18n.h"
#include "ids/licence.h"
#include "ids/update.h"
#include "monocypher.h"

using namespace ids;
namespace fs = std::filesystem;

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, ...) do { if (cond) { ++g_pass; } else { ++g_fail; std::printf("  FAIL %s:%d: %s  ", __FILE__, __LINE__, #cond); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static const std::string D = IDS_DATA_DIR;

static fs::path tempDir(const std::string& name) {
    fs::path p = fs::temp_directory_path() / ("ids_deploy_" + name + "_" + std::to_string(std::rand()));
    fs::remove_all(p);
    fs::create_directories(p);
    return p;
}

// ---------------------------------------------------------------- languages

static void testLanguageFiles() {
    std::printf("language files\n");
    auto langs = Lang::available(D);
    std::set<std::string> codes;
    for (auto& l : langs) codes.insert(l.code);
    CHECK(codes.count("en") && codes.count("ha") && codes.count("yo") && codes.count("ig"), "found %zu languages", langs.size());
    CHECK(!langs.empty() && langs[0].code == "en", "English first");

    Lang en; en.load(D, "en");
    Json enj = Json::loadFile(D + "/lang/en.json");
    for (const char* code : {"ha", "yo", "ig"}) {
        Lang L;
        std::string err;
        CHECK(L.load(D, code, &err), "%s: %s", code, err.c_str());
        CHECK(L.needsReview(), "%s should stay marked as a draft until a native speaker reviews it", code);
        // every English key has a translation, none empty, and placeholders match
        Json lj = Json::loadFile(D + "/lang/" + std::string(code) + ".json");
        for (const auto& [k, v] : enj["strings"].members()) {
            CHECK(lj["strings"].has(k), "%s lacks %s", code, k.c_str());
            if (k == "lang.review_note") continue;
            const std::string& t = lj["strings"][k].str();
            CHECK(!t.empty(), "%s %s empty", code, k.c_str());
            for (int n = 0; n < 6; ++n) {
                std::string ph = "{" + std::to_string(n) + "}";
                CHECK((v.str().find(ph) != std::string::npos) == (t.find(ph) != std::string::npos), "%s %s placeholder %s", code, k.c_str(), ph.c_str());
            }
        }
        // the font glyph list covers every character the language uses
        auto cps = L.codepoints();
        std::set<int> have(cps.begin(), cps.end());
        for (const auto& [k, v] : lj["strings"].members())
            for (int c : utf8Decode(v.str())) CHECK(have.count(c), "%s %s: U+%04X not in glyph list", code, k.c_str(), c);
    }
    Lang ha; ha.load(D, "ha");
    CHECK(ha.tr("hud.handbrake") == "BIRKIN HANNU", "ha handbrake: %s", ha.tr("hud.handbrake").c_str());
    CHECK(ha.tr("no.such.key") == "no.such.key", "unknown key falls back to itself");
    CHECK(en.trf("hud.air", {"7.5"}) == "air 7.5 bar", "en trf: %s", en.trf("hud.air", {"7.5"}).c_str());
}

static void testFallbackAndLog() {
    std::printf("fallback and log translation\n");
    Lang L;
    CHECK(L.loadText(R"({"strings":{"a":"Alpha {0}","b":"Bravo"}})",
                     R"({"code":"xx","name":"Test","strings":{"a":"Alfa {0} {1}"},"phrases":{"engine stalled":"E-STALL","SCORE":"PTS","stall":"ST"}})"), "load");
    CHECK(L.trf("a", {"1", "2"}) == "Alfa 1 2", "%s", L.trf("a", {"1", "2"}).c_str());
    CHECK(L.tr("b") == "Bravo", "missing key falls back to English");
    std::string line = "[   12.00] SCORE stall: engine stalled (-10.0)";
    std::string t = L.translateLog(line);
    CHECK(t == "[   12.00] PTS ST: E-STALL (-10.0)", "%s", t.c_str());
    CHECK(L.translateLog("installation") == "installation", "no match inside a word: %s", L.translateLog("installation").c_str());
    CHECK(L.translateLog("stalled") == "stalled", "whole words only: %s", L.translateLog("stalled").c_str());
    Lang bad;
    CHECK(!bad.loadText("", "{not json"), "bad JSON refused");
    CHECK(bad.isEnglish(), "bad file leaves English");
    Lang none;
    CHECK(!none.load(D, "zz"), "unknown language");
    CHECK(none.isEnglish() && none.tr("hud.belt") == "BELT", "unknown language -> English");
}

static void testUtf8() {
    std::printf("utf-8\n");
    std::string yo = "Ẹ̀RỌ";   // E-dot-below + combining grave, R, O-dot-below
    auto cps = utf8Decode(yo);
    CHECK(cps.size() == 4 && cps[0] == 0x1EB8 && cps[1] == 0x300 && cps[3] == 0x1ECC, "decode %zu", cps.size());
    std::string back;
    for (int c : cps) back += utf8Encode(c);
    CHECK(back == yo, "round trip");
    CHECK(utf8Truncate(yo, 1) == "Ẹ̀", "truncate keeps the tone mark with its letter: '%s'", utf8Truncate(yo, 1).c_str());
    CHECK(utf8Truncate("ƙasa", 2) == "ƙa", "no split inside ƙ");
    CHECK(utf8Truncate("abc", 10) == "abc", "short text unchanged");
}

// ---------------------------------------------------------------- updates

static const char* kRelease = R"({
  "tag_name": "v0.1.1", "name": "IDS Simulator 0.1.1", "draft": false, "prerelease": false,
  "html_url": "https://github.com/asImam1976/ids-simulator/releases/tag/v0.1.1", "body": "notes",
  "assets": [
    {"name": "IDS-Simulator-0.1.1-win64-setup.exe", "size": 21000000, "digest": "sha256:AAAA000000000000000000000000000000000000000000000000000000000000",
     "browser_download_url": "https://github.com/asImam1976/ids-simulator/releases/download/v0.1.1/IDS-Simulator-0.1.1-win64-setup.exe"},
    {"name": "ids-simulator-0.1.1-ubuntu22.04-amd64.tar.gz", "size": 1, "browser_download_url": "https://x/22.tar.gz"},
    {"name": "ids-simulator-0.1.1-ubuntu24.04-amd64.tar.gz", "size": 1, "browser_download_url": "https://x/24.tar.gz"},
    {"name": "ids-simulator-station_0.1.1_amd64.deb", "size": 1, "browser_download_url": "https://x/st.deb"},
    {"name": "IDS-Simulator-0.1.1-macos-universal.dmg", "size": 1, "browser_download_url": "https://x/mac.dmg"},
    {"name": "SHA256SUMS-ubuntu24.04.txt", "size": 1, "browser_download_url": "https://x/sums"}
  ]})";

static void testVersions() {
    std::printf("versions\n");
    Version a = Version::parse("v0.1.1"), b = Version::parse("0.1.0"), c = Version::parse("v0.2.0-rc1"), d = Version::parse("0.2.0");
    CHECK(a.valid && a.major == 0 && a.minor == 1 && a.patch == 1, "parse v0.1.1");
    CHECK(compareVersions(a, b) > 0 && compareVersions(b, a) < 0 && compareVersions(a, a) == 0, "order");
    CHECK(c.pre == "rc1" && compareVersions(c, d) < 0 && compareVersions(c, a) > 0, "pre-release before its release");
    Version f = Version::parse("IDS-Simulator-0.1.2-win64-setup.exe");
    CHECK(f.valid && f.patch == 2 && f.pre.empty(), "from installer name: %s", f.str().c_str());
    Version m = Version::parse("IDS-Simulator-0.1.2-macos-universal.dmg");
    CHECK(m.valid && m.patch == 2 && m.pre.empty(), "from disk image name: %s", m.str().c_str());
    Version g = Version::parse("ids-simulator-station_0.10.3_amd64.deb");
    CHECK(g.valid && g.minor == 10 && g.patch == 3, "from deb name: %s", g.str().c_str());
    CHECK(!Version::parse("SHA256SUMS.txt").valid, "no version in checksum file name");
    CHECK(Version::parse(currentVersion()).valid, "this build has a version: %s", currentVersion().c_str());
}

static void testReleaseParsing() {
    std::printf("release parsing\n");
    ReleaseInfo r;
    CHECK(parseGithubRelease(Json::parse(kRelease), r), "parse");
    CHECK(r.version.str() == "0.1.1" && r.assets.size() == 6, "version %s, %zu assets", r.version.str().c_str(), r.assets.size());
    const ReleaseAsset* w = pickAsset(r, "windows");
    CHECK(w && w->name == "IDS-Simulator-0.1.1-win64-setup.exe", "windows asset");
    const ReleaseAsset* m = pickAsset(r, "macos");
    CHECK(m && m->name == "IDS-Simulator-0.1.1-macos-universal.dmg", "macOS disk image");
    CHECK(w && w->sha256.size() == 64 && w->sha256[0] == 'a', "GitHub digest read, lower-cased");
    const ReleaseAsset* u = pickAsset(r, "ubuntu22.04");
    CHECK(u && u->name.find("22.04") != std::string::npos, "ubuntu 22.04 bundle");
    const ReleaseAsset* u26 = pickAsset(r, "ubuntu26.04");
    CHECK(u26 && u26->name.find("24.04") != std::string::npos, "unknown Ubuntu falls back to the newest bundle");
    CHECK(pickAsset(r, "deb-station") && !pickAsset(r, "deb-instructor"), "deb packages");
    std::string h = std::string(64, 'b');
    applyChecksumList(h + "  ids-simulator-0.1.1-ubuntu24.04-amd64.tar.gz\n" + std::string(64, 'c') + " *IDS-Simulator-0.1.1-win64-setup.exe\n", r);
    CHECK(pickAsset(r, "ubuntu24.04")->sha256 == h, "checksum list fills a missing digest");
    CHECK(pickAsset(r, "windows")->sha256[0] == 'a', "but never replaces GitHub's own digest");

    // a list of releases: newest stable, pre-releases only when allowed; drafts never
    Json arr = Json::parse(std::string("[") + R"({"tag_name":"v0.3.0-rc1","prerelease":true,"assets":[]},)" +
                           R"({"tag_name":"v0.4.0","draft":true,"assets":[]},)" + kRelease + "]");
    ReleaseInfo s, p;
    CHECK(parseGithubRelease(arr, s) && s.version.str() == "0.1.1", "stable: %s", s.version.str().c_str());
    CHECK(parseGithubRelease(arr, p, true) && p.version.str() == "0.3.0-rc1", "with pre-releases: %s", p.version.str().c_str());
    // v0.2.0 tagged with no files (or still building) must not be offered over v0.1.1 that has them
    Json withEmpty = Json::parse(std::string("[") + R"({"tag_name":"v0.2.0","prerelease":false,"assets":[]},)" +
                                 R"({"tag_name":"v0.3.0","prerelease":false,"assets":[{"name":"notes.txt","browser_download_url":"https://x/n"}]},)" + kRelease + "]");
    ReleaseInfo e1, e2, e3;
    CHECK(parseGithubRelease(withEmpty, e1, false, "windows") && e1.version.str() == "0.1.1", "empty v0.2.0 skipped: %s", e1.version.str().c_str());
    CHECK(parseGithubRelease(withEmpty, e2, false, "ubuntu24.04") && e2.version.str() == "0.1.1", "ubuntu too: %s", e2.version.str().c_str());
    CHECK(!parseGithubRelease(Json::parse(R"([{"tag_name":"v0.2.0","assets":[]}])"), e3, false, "windows"), "only empty releases: nothing to offer");
    CHECK(!parseGithubRelease(Json::parse("[]"), e3, false, "windows"), "no releases at all");
    ReleaseInfo none;
    CHECK(!parseGithubRelease(Json::parse(R"({"message":"Not Found"})"), none), "404 reply is not a release");
}

static void testOfflineFolder() {
    // offline files use version 90.x so they stay newer than this build after every version bump
    std::printf("offline update folder\n");
    fs::path dir = tempDir("updates");
    auto put = [&](const std::string& n, const std::string& body) { std::ofstream(dir / n, std::ios::binary) << body; };
    put("IDS-Simulator-0.1.1-win64-setup.exe", "old installer");
    put("IDS-Simulator-90.0.3-win64-setup.exe", "new installer");
    put("IDS-Simulator-90.0.3-win64-setup.exe.sha256", toHex(sha256("new installer")) + "  IDS-Simulator-90.0.3-win64-setup.exe\n");
    put("ids-simulator-90.0.2-ubuntu24.04-amd64.tar.gz", "bundle");
    put("SHA256SUMS-ubuntu24.04.txt", toHex(sha256("bundle")) + "  ids-simulator-90.0.2-ubuntu24.04-amd64.tar.gz\n");
    put("IDS-Simulator-90.0.2-macos-universal.dmg", "disk image");
    put("notes.txt", "x");
    ReleaseInfo w, u;
    CHECK(scanOfflineFolder(dir.string(), "windows", w), "windows installer found");
    CHECK(w.version.str() == "90.0.3" && w.assets.size() == 1, "newest: %s", w.version.str().c_str());
    CHECK(!w.assets.empty() && w.assets[0].sha256 == toHex(sha256("new installer")), "sidecar .sha256 read");
    CHECK(!w.assets.empty() && sha256File(w.assets[0].url) == w.assets[0].sha256, "file matches its checksum");
    CHECK(scanOfflineFolder(dir.string(), "ubuntu24.04", u) && !u.assets.empty() && u.assets[0].sha256 == toHex(sha256("bundle")), "SHA256SUMS file read");
    ReleaseInfo x;
    CHECK(!scanOfflineFolder((dir / "missing").string(), "windows", x), "missing folder");

    // the full check with no network: the offline folder still answers
    UpdateConfig cfg;
    cfg.repo = "invalid/does-not-exist";
    cfg.offlineFolder = dir.string();
    cfg.timeoutSeconds = 2;
    ReleaseInfo got;
    UpdateStatus st = checkForUpdate(cfg, &got);
    // whether or not this machine is online, the newest offline installer (90.0.3) is newer than this build
    if (thisPlatform() == "windows") CHECK(st.state == "available" && st.latest == "90.0.3", "%s %s", st.state.c_str(), st.message.c_str());
    else CHECK(st.state == "available" && st.latest == "90.0.2", "%s %s", st.state.c_str(), st.message.c_str());
    UpdateConfig off;
    off.repo = "invalid/does-not-exist"; off.timeoutSeconds = 2;
    UpdateStatus so = checkForUpdate(off);
    CHECK(so.state == "offline" || so.state == "up_to_date", "no folder and no release: %s (%s)", so.state.c_str(), so.message.c_str());
    UpdateStatus rt = UpdateStatus::fromJson(st.toJson());
    CHECK(rt.state == st.state && rt.latest == st.latest, "status round trip");
    fs::remove_all(dir);
}

static void testUpdateConfig() {
    std::printf("update settings\n");
    fs::path dir = tempDir("ucfg");
    UpdateConfig d = UpdateConfig::load(dir.string());
    CHECK(d.enabled && d.repo == "asImam1976/ids-simulator", "defaults without a file");
    std::ofstream(dir / "update.json") << R"({"enabled": false, "offline_folder": "\\\\INSTRUCTOR\\ids-updates", "check_interval_hours": 6})";
    UpdateConfig c = UpdateConfig::load(dir.string());
    CHECK(!c.enabled && c.offlineFolder == "\\\\INSTRUCTOR\\ids-updates" && c.checkIntervalHours == 6, "file read: %s", c.offlineFolder.c_str());
    CHECK(!checkDue(c, (dir / "none.json").string()), "disabled: never due");
    UpdateConfig e;
    CHECK(checkDue(e, (dir / "none.json").string()), "no earlier check: due");
    UpdateStatus st; st.state = "up_to_date";
    st.toJson().saveFile((dir / "s.json").string());
    CHECK(!checkDue(e, (dir / "s.json").string()), "just checked: not due");
    CHECK(fs::exists(D + "/update.example.json"), "example settings ship");
    fs::remove_all(dir);
}

// ---------------------------------------------------------------- licences

static void testCrypto() {
    std::printf("signatures\n");
    // BLAKE2b-512("abc") known answer (RFC 7693 appendix A) - checks the bundled Monocypher build
    uint8_t h[64];
    crypto_blake2b(h, 64, reinterpret_cast<const uint8_t*>("abc"), 3);
    CHECK(toHex(std::string(reinterpret_cast<char*>(h), 8)) == "ba80a53f981c4d0d", "blake2b: %s", toHex(std::string(reinterpret_cast<char*>(h), 8)).c_str());
    std::string sk, pk;
    CHECK(licence::generateKeyPair(sk, pk) && sk.size() == 128 && pk.size() == 64, "key pair");
    std::string sig = licence::sign("hello", sk);
    CHECK(sig.size() == 128, "signature length");
    CHECK(licence::verify("hello", sig, pk), "verifies");
    CHECK(!licence::verify("hellO", sig, pk), "changed text fails");
    std::string sk2, pk2; licence::generateKeyPair(sk2, pk2);
    CHECK(!licence::verify("hello", sig, pk2), "other key fails");
    std::string bad = sig; bad[10] = bad[10] == '0' ? '1' : '0';
    CHECK(!licence::verify("hello", bad, pk), "changed signature fails");
    CHECK(sk.substr(64) == pk, "public key is the second half of the secret");
    CHECK(licence::keyId(pk).size() == 8 && licence::keyId(pk) != licence::keyId(pk2), "key ids");
}

static void testStationId() {
    std::printf("station ID\n");
    std::string a = licence::stationIdFrom("4c4c4544-0042-3510-8051-b4c04f4e4d32"), b = licence::stationIdFrom("4c4c4544-0042-3510-8051-b4c04f4e4d32\n");
    CHECK(a == b && a.size() == 19 && a[4] == '-' && a[9] == '-' && a[14] == '-', "format %s", a.c_str());
    CHECK(a != licence::stationIdFrom("another-machine"), "differs per machine");
    CHECK(licence::stationId().size() == 19, "this machine: %s", licence::stationId().c_str());
}

static void testLicenceFlow() {
    std::printf("licence issue and check\n");
    std::string sk, pk;
    licence::generateKeyPair(sk, pk);
    LicenceData d;
    d.id = "NA-TEST-001"; d.issuedTo = "Nigerian Army"; d.site = "Test school";
    d.issued = "2026-12-11"; d.expires = "2027-12-31"; d.graceDays = 30; d.maxStations = 3;
    d.stations = {{"AAAA-BBBB-CCCC-DDDD", "Rig 1", "station"}, {"1111-2222-3333-4444", "Instructor", "instructor"}};
    std::string err;
    Json f = licence::makeLicenceFile(d, sk, &err);
    CHECK(!f.isNull(), "signed: %s", err.c_str());
    CHECK(f["key_id"].str() == licence::keyId(pk), "key id in file");
    // the file survives being written and read again
    fs::path dir = tempDir("lic");
    f.saveFile((dir / "licence.json").string());
    Json g = Json::loadFile((dir / "licence.json").string());

    LicenceStatus s1 = licence::check(g, {pk}, "AAAA-BBBB-CCCC-DDDD", "2027-06-01");
    CHECK(s1.state == LicenceState::Valid && s1.usable(), "valid: %s", s1.message.c_str());
    CHECK(s1.daysLeft == 213, "days left %d", s1.daysLeft);
    LicenceStatus s2 = licence::check(g, {pk}, "AAAA-BBBB-CCCC-DDDD", "2028-01-10");
    CHECK(s2.state == LicenceState::Grace && s2.usable(), "grace: %s", s2.message.c_str());
    LicenceStatus s3 = licence::check(g, {pk}, "AAAA-BBBB-CCCC-DDDD", "2028-03-01");
    CHECK(s3.state == LicenceState::Expired && !s3.usable(), "expired: %s", s3.message.c_str());
    LicenceStatus s4 = licence::check(g, {pk}, "9999-9999-9999-9999", "2027-06-01");
    CHECK(s4.state == LicenceState::NotListed && !s4.usable(), "other station: %s", s4.message.c_str());
    std::string sk2, pk2; licence::generateKeyPair(sk2, pk2);
    LicenceStatus s5 = licence::check(g, {pk2}, "AAAA-BBBB-CCCC-DDDD", "2027-06-01");
    CHECK(s5.state == LicenceState::BadSignature, "other issuer: %s", s5.message.c_str());
    LicenceStatus s5b = licence::check(g, {pk2, pk}, "AAAA-BBBB-CCCC-DDDD", "2027-06-01");
    CHECK(s5b.state == LicenceState::Valid, "any trusted key will do");

    // editing the payload (adding a station or moving the date) breaks the signature
    Json t = g;
    std::string p = t["payload"].str();
    std::size_t at = p.find("2027-12-31");
    p.replace(at, 10, "2099-12-31");
    t["payload"] = p;
    LicenceStatus s6 = licence::check(t, {pk}, "AAAA-BBBB-CCCC-DDDD", "2027-06-01");
    CHECK(s6.state == LicenceState::BadSignature, "tampered date: %s", s6.message.c_str());
    LicenceStatus s7 = licence::check(Json::parse("{\"x\":1}"), {pk}, "AAAA-BBBB-CCCC-DDDD", "2027-06-01");
    CHECK(s7.state == LicenceState::Unreadable, "not a licence");

    // limits, site-wide entries and no end date
    LicenceData big = d;
    big.stations.push_back({"5", "a", "station"}); big.stations.push_back({"6", "b", "station"});
    CHECK(licence::makeLicenceFile(big, sk, &err).isNull() && err.find("allows 3") != std::string::npos, "max stations enforced at issue: %s", err.c_str());
    LicenceData site = d;
    site.stations = {{"*", "Any station", "station"}}; site.expires = "";
    LicenceStatus s8 = licence::check(licence::makeLicenceFile(site, sk), {pk}, "ANY0-0000-0000-0000", "2040-01-01");
    CHECK(s8.state == LicenceState::Valid, "site licence, no end date: %s", s8.message.c_str());
    CHECK(licence::makeLicenceFile(d, "zz").isNull(), "bad key refused");

    int days = 0;
    CHECK(licence::daysBetween("2024-02-28", "2024-03-01", days) && days == 2, "leap year %d", days);
    CHECK(!licence::daysBetween("2024-13-01", "2024-03-01", days), "bad date");

    // request file
    Json r = licence::makeRequest("Rig 9", "station", "Test school");
    CHECK(r["format"].str() == "ids-licence-request-1" && r["station_id"].str() == licence::stationId() && r["name"].str() == "Rig 9", "request");
    fs::remove_all(dir);
}

static void testInstalled() {
    std::printf("installed licence and policy\n");
    fs::path data = tempDir("data");
    // nothing set up: not configured, usable, no warning
    LicenceStatus a = licence::checkInstalled(data.string());
    CHECK(a.state == LicenceState::NotConfigured && a.usable() && !a.shouldWarn() && !a.shouldBlock(), "fresh station: %s", a.message.c_str());
    // policy block without a licence: blocked
    fs::create_directories(data / "licence");
    std::ofstream(data / "licence" / "policy.json") << R"({"mode":"block","contact":"Simulator admin"})";
    LicenceStatus b = licence::checkInstalled(data.string());
    CHECK(b.mode == "block" && b.shouldBlock() && b.message.find("Simulator admin") != std::string::npos, "block, no licence: %s", b.message.c_str());
    // key + licence for this station: valid
    std::string sk, pk;
    licence::generateKeyPair(sk, pk);
    std::ofstream(data / "licence" / "issuer.pub") << "# comment\n" << pk << "\n";
    LicenceData d;
    d.id = "NA-T"; d.issued = licence::today(); d.expires = "2099-12-31";
    d.stations = {{licence::stationId(), "This PC", "station"}};
    licence::makeLicenceFile(d, sk).saveFile((data / "licence" / "licence.json").string());
    LicenceStatus c = licence::checkInstalled(data.string());
    CHECK(c.state == LicenceState::Valid && !c.shouldBlock() && !c.shouldWarn(), "licensed: %s %s", licenceStateName(c.state), c.message.c_str());
    CHECK(c.toJson()["station_name"].str() == "This PC", "station name in the register");
    // warn mode with a licence for another PC: runs, with a warning
    std::ofstream(data / "licence" / "policy.json") << R"({"mode":"warn"})";
    d.stations = {{"0000-0000-0000-0000", "Other", "station"}};
    licence::makeLicenceFile(d, sk).saveFile((data / "licence" / "licence.json").string());
    LicenceStatus w = licence::checkInstalled(data.string());
    CHECK(w.state == LicenceState::NotListed && w.shouldWarn() && !w.shouldBlock(), "warn: %s", w.message.c_str());
    fs::remove_all(data);
}

int main() {
    std::srand(static_cast<unsigned>(std::time(nullptr)));
    testLanguageFiles();
    testFallbackAndLog();
    testUtf8();
    testVersions();
    testReleaseParsing();
    testOfflineFolder();
    testUpdateConfig();
    testCrypto();
    testStationId();
    testLicenceFlow();
    testInstalled();
    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
