// IDS Engine - update check and offline update folders (see ids/update.h, docs/UPDATES.md).
#include "ids/update.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "ids/crypto.h"

#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#endif

#ifndef IDS_VERSION_STRING
#define IDS_VERSION_STRING "0.0.0"
#endif

namespace fs = std::filesystem;

namespace ids {

// ---------------------------------------------------------------- versions

Version Version::parse(const std::string& s) {
    Version v;
    // first "<digits>.<digits>.<digits>" in the text, optionally followed by "-pre"
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (!std::isdigit(static_cast<unsigned char>(s[i])) || (i > 0 && std::isdigit(static_cast<unsigned char>(s[i - 1])))) continue;
        int parts[3] = {0, 0, 0};
        std::size_t p = i;
        bool ok = true;
        for (int k = 0; k < 3 && ok; ++k) {
            if (p >= s.size() || !std::isdigit(static_cast<unsigned char>(s[p]))) { ok = false; break; }
            long n = 0;
            while (p < s.size() && std::isdigit(static_cast<unsigned char>(s[p])) && n < 100000) n = n * 10 + (s[p++] - '0');
            parts[k] = static_cast<int>(n);
            if (k < 2) { if (p < s.size() && s[p] == '.') ++p; else ok = false; }
        }
        if (!ok) continue;
        v.major = parts[0]; v.minor = parts[1]; v.patch = parts[2]; v.valid = true;
        if (p + 1 < s.size() && s[p] == '-' && std::isalpha(static_cast<unsigned char>(s[p + 1]))) {
            std::size_t e = p + 1;
            while (e < s.size() && std::isalnum(static_cast<unsigned char>(s[e]))) ++e;
            std::string pre = s.substr(p + 1, e - p - 1);
            // "-win64", "-ubuntu24", "-macos" and "-amd64" are parts of file names, not pre-release tags
            std::string low = pre; for (auto& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (low.rfind("win", 0) != 0 && low.rfind("ubuntu", 0) != 0 && low.rfind("amd", 0) != 0 && low.rfind("macos", 0) != 0 && low.rfind("setup", 0) != 0) v.pre = pre;
        }
        return v;
    }
    return v;
}

std::string Version::str() const {
    std::string s = std::to_string(major) + "." + std::to_string(minor) + "." + std::to_string(patch);
    return pre.empty() ? s : s + "-" + pre;
}

int compareVersions(const Version& a, const Version& b) {
    if (a.major != b.major) return a.major < b.major ? -1 : 1;
    if (a.minor != b.minor) return a.minor < b.minor ? -1 : 1;
    if (a.patch != b.patch) return a.patch < b.patch ? -1 : 1;
    if (a.pre == b.pre) return 0;
    if (a.pre.empty()) return 1;
    if (b.pre.empty()) return -1;
    return a.pre < b.pre ? -1 : 1;
}

std::string currentVersion() { return IDS_VERSION_STRING; }

// ---------------------------------------------------------------- settings

UpdateConfig UpdateConfig::load(const std::string& dataDir) {
    UpdateConfig c;
    std::error_code ec;
    const std::string p = dataDir + "/update.json";
    if (!fs::exists(p, ec)) return c;
    try {
        Json j = Json::loadFile(p);
        c.enabled = j.getBool("enabled", c.enabled);
        c.repo = j.get("repo", c.repo.c_str());
        c.checkIntervalHours = j.get("check_interval_hours", c.checkIntervalHours);
        c.allowPrerelease = j.getBool("allow_prerelease", c.allowPrerelease);
        c.offlineFolder = j.get("offline_folder", "");
        c.timeoutSeconds = j.get("timeout_s", c.timeoutSeconds);
    } catch (...) {}
    return c;
}

// ---------------------------------------------------------------- release data

static std::string lower(std::string s) { for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return s; }

static bool releaseFrom(const Json& r, ReleaseInfo& out) {
    if (!r.isObject() || !r.has("tag_name")) return false;
    if (r.getBool("draft", false)) return false;
    ReleaseInfo rel;
    rel.tag = r["tag_name"].str();
    rel.name = r.get("name", rel.tag.c_str());
    rel.notes = r.get("body", "");
    rel.pageUrl = r.get("html_url", "");
    rel.published = r.get("published_at", "");
    rel.prerelease = r.getBool("prerelease", false);
    rel.version = Version::parse(rel.tag);
    rel.source = "github";
    if (!rel.version.valid) return false;
    for (const auto& a : r["assets"].items()) {
        ReleaseAsset as;
        as.name = a.get("name", "");
        as.url = a.get("browser_download_url", "");
        as.size = a.get("size", 0.0);
        std::string d = a.get("digest", "");           // "sha256:<hex>" on GitHub release assets
        if (d.rfind("sha256:", 0) == 0) as.sha256 = lower(d.substr(7));
        if (!as.name.empty()) rel.assets.push_back(as);
    }
    out = rel;
    return true;
}

bool parseGithubRelease(const Json& j, ReleaseInfo& out, bool allowPrerelease, const std::string& platform) {
    auto fits = [&](const ReleaseInfo& r) { return !(r.prerelease && !allowPrerelease) && (platform.empty() || pickAsset(r, platform)); };
    if (j.isObject()) {
        ReleaseInfo r;
        if (!releaseFrom(j, r) || !fits(r)) return false;
        out = r;
        return true;
    }
    bool found = false;
    for (const auto& it : j.items()) {
        ReleaseInfo r;
        if (!releaseFrom(it, r) || !fits(r)) continue;
        if (!found || compareVersions(r.version, out.version) > 0) { out = r; found = true; }
    }
    return found;
}

void applyChecksumList(const std::string& text, ReleaseInfo& rel) {
    std::istringstream is(text);
    for (std::string line; std::getline(is, line);) {
        std::istringstream ls(line);
        std::string hex, file;
        ls >> hex >> file;
        if (hex.size() != 64 || file.empty()) continue;
        if (file[0] == '*') file = file.substr(1);     // binary-mode marker of sha256sum
        file = fs::path(file).filename().string();
        for (auto& a : rel.assets)
            if (a.name == file && a.sha256.empty()) a.sha256 = lower(hex);
    }
}

const ReleaseAsset* pickAsset(const ReleaseInfo& rel, const std::string& platform) {
    auto ends = [](const std::string& s, const std::string& e) { return s.size() >= e.size() && s.compare(s.size() - e.size(), e.size(), e) == 0; };
    const ReleaseAsset* best = nullptr;
    for (const auto& a : rel.assets) {
        std::string n = lower(a.name);
        bool fit = false;
        if (platform == "windows") fit = n.find("win64") != std::string::npos && ends(n, ".exe");
        else if (platform == "deb-station") fit = n.find("station_") != std::string::npos && ends(n, ".deb");
        else if (platform == "deb-instructor") fit = n.find("instructor_") != std::string::npos && ends(n, ".deb");
        else if (platform == "deb-common") fit = n.find("common_") != std::string::npos && ends(n, ".deb");
        else if (platform == "macos") fit = n.find("macos") != std::string::npos && ends(n, ".dmg");
        else if (platform.rfind("ubuntu", 0) == 0) fit = n.find(platform) != std::string::npos && ends(n, ".tar.gz");
        if (fit && !best) best = &a;
    }
    // an Ubuntu release with no bundle of its own: fall back to the newest Ubuntu bundle there is
    if (!best && platform.rfind("ubuntu", 0) == 0)
        for (const auto& a : rel.assets)
            if (lower(a.name).find("ubuntu") != std::string::npos && ends(lower(a.name), ".tar.gz") && (!best || a.name > best->name)) best = &a;
    return best;
}

std::string thisPlatform() {
#ifdef _WIN32
    return "windows";
#elif defined(__APPLE__)
    return "macos";
#else
    std::ifstream f("/etc/os-release");
    std::string line, id, ver;
    while (std::getline(f, line)) {
        auto val = [&](const std::string& k) { std::string v = line.substr(k.size()); v.erase(std::remove(v.begin(), v.end(), '"'), v.end()); return v; };
        if (line.rfind("ID=", 0) == 0) id = val("ID=");
        if (line.rfind("VERSION_ID=", 0) == 0) ver = val("VERSION_ID=");
    }
    return id == "ubuntu" && !ver.empty() ? "ubuntu" + ver : "ubuntu24.04";
#endif
}

std::string sha256File(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return "";
    std::ostringstream ss; ss << f.rdbuf();
    return toHex(sha256(ss.str()));
}

bool scanOfflineFolder(const std::string& folder, const std::string& platform, ReleaseInfo& out) {
    std::error_code ec;
    if (folder.empty() || !fs::is_directory(folder, ec)) return false;
    ReleaseInfo all;
    std::string sums;
    for (const auto& e : fs::directory_iterator(folder, ec)) {
        if (!e.is_regular_file(ec)) continue;
        std::string n = e.path().filename().string(), ln = lower(n);
        if (ln.rfind("sha256sums", 0) == 0) {
            std::ifstream f(e.path(), std::ios::binary); std::ostringstream ss; ss << f.rdbuf(); sums += ss.str() + "\n";
            continue;
        }
        if (ln.size() > 7 && ln.compare(ln.size() - 7, 7, ".sha256") == 0) continue;
        ReleaseAsset a;
        a.name = n; a.url = e.path().string(); a.size = static_cast<double>(e.file_size(ec));
        std::ifstream side(e.path().string() + ".sha256");
        std::string hex;
        if (side >> hex && hex.size() == 64) a.sha256 = lower(hex);
        all.assets.push_back(a);
    }
    applyChecksumList(sums, all);
    // newest version of the right kind of file
    bool found = false;
    for (const auto& a : all.assets) {
        ReleaseInfo one;
        one.assets = {a};
        if (!pickAsset(one, platform)) continue;
        Version v = Version::parse(a.name);
        if (!v.valid) continue;
        if (!found || compareVersions(v, out.version) > 0) {
            out = ReleaseInfo{};
            out.version = v; out.tag = "v" + v.str(); out.name = a.name; out.assets = {a};
            out.source = folder; out.pageUrl = folder;
            found = true;
        }
    }
    return found;
}

// ---------------------------------------------------------------- status

static std::string isoNow() {
    std::time_t t = std::time(nullptr);
    char b[32]; std::strftime(b, sizeof b, "%Y-%m-%dT%H:%M:%SZ", std::gmtime(&t));
    return b;
}

Json UpdateStatus::toJson() const {
    Json j = Json::object();
    j["state"] = state; j["current"] = current; j["latest"] = latest; j["message"] = message;
    j["page_url"] = pageUrl; j["source"] = source; j["checked_at"] = checkedAt;
    j["checked_epoch"] = static_cast<double>(std::time(nullptr));
    return j;
}

UpdateStatus UpdateStatus::fromJson(const Json& j) {
    UpdateStatus s;
    s.state = j.get("state", ""); s.current = j.get("current", ""); s.latest = j.get("latest", "");
    s.message = j.get("message", ""); s.pageUrl = j.get("page_url", ""); s.source = j.get("source", "");
    s.checkedAt = j.get("checked_at", "");
    return s;
}

std::string updateStatusPath() {
#ifdef _WIN32
    const char* base = std::getenv("LOCALAPPDATA");
    std::string dir = std::string(base ? base : ".") + "\\IDS-Simulator";
#elif defined(__APPLE__)
    const char* home = std::getenv("HOME");
    std::string dir = std::string(home ? home : ".") + "/Library/Application Support/IDS-Simulator";
#else
    const char* xdg = std::getenv("XDG_STATE_HOME");
    const char* home = std::getenv("HOME");
    std::string dir = xdg && *xdg ? std::string(xdg) + "/ids-simulator" : std::string(home ? home : ".") + "/.local/state/ids-simulator";
#endif
    return (fs::path(dir) / "update_status.json").string();
}

bool checkDue(const UpdateConfig& cfg, const std::string& statusPath) {
    if (!cfg.enabled) return false;
    std::error_code ec;
    if (!fs::exists(statusPath, ec)) return true;
    try {
        double last = Json::loadFile(statusPath).get("checked_epoch", 0.0);
        return static_cast<double>(std::time(nullptr)) - last > cfg.checkIntervalHours * 3600.0;
    } catch (...) { return true; }
}

// ---------------------------------------------------------------- HTTPS

#ifdef _WIN32
static std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), &w[0], n);
    return w;
}

static bool winGet(const std::string& url, std::string* body, std::ofstream* file, double timeout, std::string* err) {
    std::wstring wurl = widen(url);
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof uc;
    wchar_t host[256] = {0}, path[2048] = {0};
    uc.lpszHostName = host; uc.dwHostNameLength = 255;
    uc.lpszUrlPath = path; uc.dwUrlPathLength = 2047;
    wchar_t extra[2048] = {0};
    uc.lpszExtraInfo = extra; uc.dwExtraInfoLength = 2047;
    if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc)) { if (err) *err = "bad URL"; return false; }
    std::wstring fullPath = std::wstring(path) + extra;
    HINTERNET ses = WinHttpOpen(L"ids-simulator-updater", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) ses = WinHttpOpen(L"ids-simulator-updater", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) { if (err) *err = "WinHTTP unavailable"; return false; }
    int ms = static_cast<int>(timeout * 1000);
    WinHttpSetTimeouts(ses, ms, ms, ms, ms * 10);
    bool ok = false;
    HINTERNET con = WinHttpConnect(ses, host, uc.nPort, 0);
    HINTERNET req = con ? WinHttpOpenRequest(con, L"GET", fullPath.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                             uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0) : nullptr;
    if (req) {
        const wchar_t* hdr = L"Accept: application/vnd.github+json\r\n";
        if (WinHttpSendRequest(req, hdr, static_cast<DWORD>(-1L), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(req, nullptr)) {
            DWORD status = 0, len = sizeof status;
            WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &len, WINHTTP_NO_HEADER_INDEX);
            if (status == 200) {
                ok = true;
                for (;;) {
                    DWORD avail = 0;
                    if (!WinHttpQueryDataAvailable(req, &avail)) { ok = false; break; }
                    if (avail == 0) break;
                    std::string chunk(avail, '\0');
                    DWORD got = 0;
                    if (!WinHttpReadData(req, &chunk[0], avail, &got)) { ok = false; break; }
                    chunk.resize(got);
                    if (body) *body += chunk;
                    if (file) file->write(chunk.data(), static_cast<std::streamsize>(chunk.size()));
                }
                if (!ok && err) *err = "download interrupted";
            } else if (err) *err = "HTTP " + std::to_string(status);
        } else if (err) *err = "no connection (offline?)";
    } else if (err) *err = "no connection (offline?)";
    if (req) WinHttpCloseHandle(req);
    if (con) WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);
    return ok;
}
#else
// curl on Linux. URLs and paths are checked to hold only safe characters before they reach the shell.
static bool safeForShell(const std::string& s) {
    if (s.empty()) return false;
    for (char c : s)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || std::string(":/._~%?&=+-@,#").find(c) != std::string::npos)) return false;
    return true;
}
static bool curlRun(const std::string& url, const std::string* outPath, std::string* body, double timeout, std::string* err) {
    if (url.rfind("https://", 0) != 0 || !safeForShell(url) || (outPath && !safeForShell(*outPath))) { if (err) *err = "refused unsafe URL or path"; return false; }
    char t[32]; std::snprintf(t, sizeof t, "%d", static_cast<int>(timeout));
    // the HTTP status goes on a last line of its own, so "404: no release yet" can be told from "offline"
    std::string cmd = "curl -sSL --connect-timeout " + std::string(t) + (outPath ? " --max-time 1800" : std::string(" --max-time ") + t) +
                      " -A ids-simulator-updater -H 'Accept: application/vnd.github+json' -w '\\n%{http_code}' ";
    if (outPath) cmd += "-o '" + *outPath + "' ";
    cmd += "'" + url + "' 2>/dev/null";
    FILE* p = popen(cmd.c_str(), "r");
    if (!p) { if (err) *err = "curl not available"; return false; }
    std::string out;
    char buf[8192];
    std::size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, p)) > 0) out.append(buf, n);
    int rc = pclose(p);
    std::size_t nl = out.rfind('\n');
    std::string code = nl == std::string::npos ? out : out.substr(nl + 1);
    if (body) *body = nl == std::string::npos ? std::string() : out.substr(0, nl);
    if (rc == 127 * 256) { if (err) *err = "curl not installed"; return false; }
    if (code == "000" || code.empty()) { if (err) *err = "no connection (offline?)"; return false; }
    if (code != "200") { if (err) *err = "HTTP " + code; return false; }
    return rc == 0;
}
#endif

bool httpGet(const std::string& url, std::string& body, double timeoutSeconds, std::string* err) {
    body.clear();
#ifdef _WIN32
    return winGet(url, &body, nullptr, timeoutSeconds, err);
#else
    return curlRun(url, nullptr, &body, timeoutSeconds, err);
#endif
}

bool httpDownload(const std::string& url, const std::string& path, double timeoutSeconds, std::string* err) {
#ifdef _WIN32
    std::ofstream f(path, std::ios::binary);
    if (!f) { if (err) *err = "cannot write " + path; return false; }
    bool ok = winGet(url, nullptr, &f, timeoutSeconds, err);
    f.close();
    if (!ok) { std::error_code ec; fs::remove(path, ec); }
    return ok;
#else
    bool ok = curlRun(url, &path, nullptr, timeoutSeconds, err);
    if (!ok) { std::error_code ec; fs::remove(path, ec); }
    return ok;
#endif
}

// ---------------------------------------------------------------- check

UpdateStatus checkForUpdate(const UpdateConfig& cfg, ReleaseInfo* releaseOut) {
    UpdateStatus st;
    st.current = currentVersion();
    st.checkedAt = isoNow();
    Version cur = Version::parse(st.current);
    const std::string plat = thisPlatform();
    ReleaseInfo best;
    bool have = false;
    std::string netErr;

    ReleaseInfo off;
    if (!cfg.offlineFolder.empty() && scanOfflineFolder(cfg.offlineFolder, plat, off)) { best = off; have = true; }

    std::string body;
    // The release list, not /releases/latest: "latest" can be a tag published with no files yet
    // (or one about to be deleted), and only a release with a file for this computer counts.
    const std::string api = "https://api.github.com/repos/" + cfg.repo + "/releases?per_page=30";
    if (httpGet(api, body, cfg.timeoutSeconds, &netErr)) {
        try {
            ReleaseInfo gh;
            if (parseGithubRelease(Json::parse(body), gh, cfg.allowPrerelease, plat)) {
                // checksum files attached to the release (SHA256SUMS-*.txt) for assets without a digest
                for (const auto& a : gh.assets) {
                    if (lower(a.name).rfind("sha256sums", 0) != 0) continue;
                    std::string sums;
                    if (httpGet(a.url, sums, cfg.timeoutSeconds)) applyChecksumList(sums, gh);
                }
                if (!have || compareVersions(gh.version, best.version) > 0) { best = gh; have = true; }
            }
        } catch (...) { netErr = "unreadable reply from the release page"; }
    } else if (!have) {
        if (netErr == "HTTP 404") {   // the repository answers but has no published release yet
            st.state = "up_to_date"; st.latest = st.current;
            st.message = "no release published yet on " + cfg.repo;
            return st;
        }
        st.state = "offline";
        st.message = "could not reach the release page: " + netErr;
        return st;
    }
    if (!have) { st.state = "up_to_date"; st.latest = st.current; st.message = "no published release has a file for this computer (" + plat + ") yet"; return st; }
    st.latest = best.version.str();
    st.pageUrl = best.pageUrl;
    st.source = best.source;
    if (releaseOut) *releaseOut = best;
    if (compareVersions(best.version, cur) > 0) {
        st.state = "available";
        st.message = "version " + st.latest + " is available (this station has " + st.current + ")";
    } else {
        st.state = "up_to_date";
        st.message = "this station has the latest version (" + st.current + ")";
    }
    return st;
}

}  // namespace ids
