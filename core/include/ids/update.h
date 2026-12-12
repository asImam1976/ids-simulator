// IDS Engine - update check against the GitHub release page, and offline update folders
// (docs/UPDATES.md). Optional: settings in data/update.json, and a station without internet just
// reports "offline" and carries on. Nothing is installed without a person starting it; downloads
// are checked against the SHA-256 that GitHub (or the release's SHA256SUMS file) lists.
#pragma once
#include <string>
#include <vector>

#include "ids/json.h"

namespace ids {

struct Version {
    int major = 0, minor = 0, patch = 0;
    std::string pre;              // "rc1" in v0.2.0-rc1; empty for a normal release
    bool valid = false;
    static Version parse(const std::string& s);   // "v0.1.1", "0.1.1", "IDS-Simulator-0.1.1-win64-setup.exe"
    std::string str() const;
};
int compareVersions(const Version& a, const Version& b);   // <0, 0, >0 (a pre-release sorts before its release)

std::string currentVersion();     // this build, from CMake's project version

struct UpdateConfig {
    bool enabled = true;           // check at start of the instructor station
    std::string repo = "asImam1976/ids-simulator";
    double checkIntervalHours = 24;
    bool allowPrerelease = false;
    std::string offlineFolder;     // shared folder or USB path with installers (checked before the internet)
    double timeoutSeconds = 6;
    static UpdateConfig load(const std::string& dataDir);   // defaults when data/update.json is missing
};

struct ReleaseAsset {
    std::string name, url, sha256;   // sha256 lower-case hex, may be empty
    double size = 0;
};

struct ReleaseInfo {
    std::string tag, name, notes, pageUrl, published;
    bool prerelease = false;
    Version version;
    std::vector<ReleaseAsset> assets;
    std::string source;             // "github" or the offline folder
};

// GitHub REST "release" object (or an array of them: the newest allowed one is taken). With a
// platform, only releases that carry a file for that platform count, so a tag published without
// installers (an empty or half-built release) is never offered as an update.
bool parseGithubRelease(const Json& j, ReleaseInfo& out, bool allowPrerelease = false, const std::string& platform = "");
// "<hex>  <file>" lines (sha256sum format) into asset checksums where the asset has none.
void applyChecksumList(const std::string& text, ReleaseInfo& rel);

// Which download fits this computer: "windows" -> the win64 installer; "ubuntu24.04" etc. -> the
// install bundle for that release; "deb-station" / "deb-instructor" -> the .deb packages.
const ReleaseAsset* pickAsset(const ReleaseInfo& rel, const std::string& platform);
std::string thisPlatform();         // "windows" or "ubuntu<release>" (from /etc/os-release)

// Newest installer in an offline update folder (USB stick or the instructor PC's share). Each
// installer may have a "<file>.sha256" or a SHA256SUMS*.txt next to it.
bool scanOfflineFolder(const std::string& folder, const std::string& platform, ReleaseInfo& out);

struct UpdateStatus {
    std::string state;              // "up_to_date", "available", "offline", "error", "disabled"
    std::string current, latest, message, pageUrl, source;
    std::string checkedAt;          // ISO time
    Json toJson() const;
    static UpdateStatus fromJson(const Json& j);
};

// Fetches a URL (HTTPS) into memory or a file. WinHTTP on Windows, curl elsewhere.
bool httpGet(const std::string& url, std::string& body, double timeoutSeconds, std::string* err = nullptr);
bool httpDownload(const std::string& url, const std::string& path, double timeoutSeconds, std::string* err = nullptr);

// Checks the offline folder (if set) and then GitHub. Never throws; no network -> state "offline".
UpdateStatus checkForUpdate(const UpdateConfig& cfg, ReleaseInfo* release = nullptr);

std::string sha256File(const std::string& path);   // lower-case hex, "" if unreadable
// Where the last check result is kept: %LOCALAPPDATA%\IDS-Simulator or ~/.local/state/ids-simulator.
std::string updateStatusPath();
bool checkDue(const UpdateConfig& cfg, const std::string& statusPath);

}  // namespace ids
