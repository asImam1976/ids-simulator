// ids_update - check for a newer IDS Simulator, download it, or install it from an offline folder.
// See docs/UPDATES.md. Nothing installs unless someone runs "ids_update install".
//
//   ids_update                          check (offline folder first, then the GitHub release page)
//   ids_update download --to E:\ids     save the installer + .sha256 for USB / the instructor share
//   ids_update install [--from DIR]     verify the SHA-256, then start the installer
//   ids_update status                   the result of the last check
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

#include "ids/update.h"

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#else
#include <unistd.h>
#endif

using namespace ids;
namespace fs = std::filesystem;

static void usage() {
    std::printf(
        "usage: ids_update [check] [--data DIR] [--from FOLDER] [--json] [--quiet]\n"
        "       ids_update download [--to FOLDER] [--platform P] [--data DIR]\n"
        "       ids_update install [--from FOLDER|FILE] [--platform P] [--allow-unverified] [--yes]\n"
        "       ids_update status\n"
        "  check     ask the offline update folder (data/update.json \"offline_folder\" or --from) and the\n"
        "            GitHub release page for a newer version. No internet: says \"offline\" and exits 0.\n"
        "  download  save the newest installer for this computer and a .sha256 file next to it, e.g. on\n"
        "            a USB stick or the instructor PC's shared folder for stations without internet.\n"
        "  install   check the installer's SHA-256 and start it (Windows: silent install of the same\n"
        "            type; Ubuntu: apt-get install of the .deb, as root).\n"
        "  --platform windows | macos | ubuntu22.04 | ubuntu24.04 | deb-station | deb-instructor\n"
        "This station: version %s, platform %s\n", currentVersion().c_str(), thisPlatform().c_str());
}

static void saveStatus(const UpdateStatus& st) {
    std::error_code ec;
    std::string p = updateStatusPath();
    fs::create_directories(fs::path(p).parent_path(), ec);
    try { st.toJson().saveFile(p); } catch (...) {}
}

// The release to use: the offline folder/file when given, else the normal check.
static bool findRelease(const UpdateConfig& cfg, const std::string& from, const std::string& platform, ReleaseInfo& rel, UpdateStatus& st) {
    std::error_code ec;
    if (!from.empty() && fs::is_regular_file(from, ec)) {
        // one installer file named on the command line
        rel = ReleaseInfo{};
        ReleaseAsset a;
        a.name = fs::path(from).filename().string(); a.url = from;
        std::ifstream side(from + ".sha256");
        std::string hex;
        if (side >> hex && hex.size() == 64) a.sha256 = hex;
        rel.assets = {a}; rel.version = Version::parse(a.name); rel.source = fs::path(from).parent_path().string();
        st.state = "available"; st.latest = rel.version.str(); st.current = currentVersion();
        return true;
    }
    UpdateConfig c = cfg;
    if (!from.empty()) c.offlineFolder = from;
    st = checkForUpdate(c, &rel);
    (void)platform;
    return st.state == "available" || st.state == "up_to_date";
}

static bool isLocal(const ReleaseAsset& a) { return a.url.rfind("https://", 0) != 0; }

// Gets the asset into `dir` (download or copy) and checks its SHA-256. Returns the file path.
static std::string fetchVerified(const ReleaseAsset& a, const std::string& dir, bool allowUnverified, double timeout) {
    std::error_code ec;
    fs::create_directories(dir, ec);
    std::string dest = (fs::path(dir) / a.name).string();
    std::string err;
    if (isLocal(a)) {
        if (fs::absolute(a.url, ec) != fs::absolute(dest, ec)) fs::copy_file(a.url, dest, fs::copy_options::overwrite_existing, ec);
        if (ec) { std::fprintf(stderr, "cannot copy %s: %s\n", a.url.c_str(), ec.message().c_str()); return ""; }
    } else {
        std::printf("downloading %s (%.1f MB) ...\n", a.name.c_str(), a.size / 1e6);
        std::fflush(stdout);
        if (!httpDownload(a.url, dest, timeout, &err)) { std::fprintf(stderr, "download failed: %s\n", err.c_str()); return ""; }
    }
    std::string got = sha256File(dest);
    if (a.sha256.empty()) {
        if (!allowUnverified) {
            std::fprintf(stderr, "no SHA-256 published for %s, so it cannot be checked. Put a %s.sha256 file next to it,\n"
                                 "or run again with --allow-unverified if you trust where it came from.\n", a.name.c_str(), a.name.c_str());
            return "";
        }
        std::printf("warning: %s has no published SHA-256; not verified (sha256 %s)\n", a.name.c_str(), got.c_str());
    } else if (got != a.sha256) {
        std::fprintf(stderr, "SHA-256 MISMATCH for %s: expected %s, got %s. File deleted; do not install it.\n", a.name.c_str(), a.sha256.c_str(), got.c_str());
        fs::remove(dest, ec);
        return "";
    } else std::printf("SHA-256 verified: %s\n", got.c_str());
    std::ofstream(dest + ".sha256") << got << "  " << a.name << "\n";
    return dest;
}

#ifdef _WIN32
static std::string exeDir() {
    char b[MAX_PATH] = {0};
    GetModuleFileNameA(nullptr, b, MAX_PATH);
    return fs::path(b).parent_path().string();
}
#endif

int main(int argc, char** argv) {
    std::string cmd = "check", dataDir = "data", from, to, platform;
    bool json = false, quiet = false, allowUnverified = false, yes = false;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "check" || a == "download" || a == "install" || a == "status") cmd = a;
        else if (a == "--data") dataDir = next();
        else if (a == "--from") from = next();
        else if (a == "--to") to = next();
        else if (a == "--platform") platform = next();
        else if (a == "--json") json = true;
        else if (a == "--quiet") quiet = true;
        else if (a == "--allow-unverified") allowUnverified = true;
        else if (a == "--yes" || a == "-y") yes = true;
        else { usage(); return a == "--help" || a == "-h" ? 0 : 2; }
    }
    if (platform.empty()) platform = thisPlatform();
    UpdateConfig cfg = UpdateConfig::load(dataDir);

    if (cmd == "status") {
        try {
            UpdateStatus st = UpdateStatus::fromJson(Json::loadFile(updateStatusPath()));
            if (json) std::puts(st.toJson().dump(2).c_str());
            else std::printf("%s (checked %s)\n", st.message.c_str(), st.checkedAt.c_str());
        } catch (...) { std::printf("no update check has run on this computer yet\n"); }
        return 0;
    }

    ReleaseInfo rel;
    UpdateStatus st;
    bool ok = findRelease(cfg, from, platform, rel, st);
    if (cmd == "check") {
        if (from.empty()) saveStatus(st);
        if (json) std::puts(st.toJson().dump(2).c_str());
        else if (!quiet || st.state == "available") {
            std::printf("%s\n", st.message.c_str());
            if (st.state == "available") {
                const ReleaseAsset* a = pickAsset(rel, platform);
                if (!rel.pageUrl.empty()) std::printf("release: %s\n", rel.pageUrl.c_str());
                if (a) std::printf("file for this computer: %s%s\n", a->name.c_str(), a->sha256.empty() ? " (no SHA-256 published)" : "");
                std::printf("to install: ids_update install   (or ids_update download --to FOLDER for stations without internet)\n");
            }
        }
        return 0;
    }
    if (!ok) { std::fprintf(stderr, "%s\n", st.message.c_str()); return 1; }
    const ReleaseAsset* asset = pickAsset(rel, platform);
    if (!asset) { std::fprintf(stderr, "release %s has no file for platform %s\n", rel.version.str().c_str(), platform.c_str()); return 1; }

    if (cmd == "download") {
        if (to.empty()) to = ".";
        std::string f = fetchVerified(*asset, to, allowUnverified, cfg.timeoutSeconds);
        if (f.empty()) return 1;
        std::printf("saved %s\nOn each station: ids_update install --from \"%s\"\n", f.c_str(), to.c_str());
        return 0;
    }

    // install
    if (compareVersions(rel.version, Version::parse(currentVersion())) <= 0 && !yes) {
        std::printf("this station already has %s (offered: %s). Use --yes to install anyway.\n", currentVersion().c_str(), rel.version.str().c_str());
        return 0;
    }
    std::string tmp = (fs::temp_directory_path() / "ids-update").string();
    std::string file = fetchVerified(*asset, tmp, allowUnverified, cfg.timeoutSeconds);
    if (file.empty()) return 1;
#ifdef _WIN32
    // same install type as now, into the folder this program runs from; the installer asks for
    // administrator rights and replaces these files once this program has exited
    std::string dir = exeDir();
    bool station = fs::exists(dir + "\\ids_viewer.exe"), instructor = fs::exists(dir + "\\ids_instructor.exe");
    std::string type = station && instructor ? "full" : (instructor ? "instructor" : "station");
    std::string params = "/S /TYPE=" + type + " /D=" + dir;   // NSIS: /D last, unquoted
    std::printf("starting %s %s\nClose the simulator programs on this PC; the installer finishes in the background.\n", file.c_str(), params.c_str());
    HINSTANCE h = ShellExecuteA(nullptr, "open", file.c_str(), params.c_str(), nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(h) <= 32) { std::fprintf(stderr, "could not start the installer\n"); return 1; }
    return 0;
#else
    if (file.size() > 4 && file.compare(file.size() - 4, 4, ".dmg") == 0) {
        std::printf("downloaded and verified %s\nOpen it, quit the simulator programs and drag IDS Simulator onto Applications to replace this version (docs/MACOS_INSTALL.md).\n", file.c_str());
        return 0;
    }
    if (file.size() > 4 && file.compare(file.size() - 4, 4, ".deb") == 0) {
        std::string c = "apt-get install -y '" + file + "'";
        if (file.find('\'') != std::string::npos) return 1;
        if (geteuid() != 0) { std::printf("run as root to install:\n  sudo %s\n", c.c_str()); return 0; }
        return std::system(c.c_str()) == 0 ? 0 : 1;
    }
    std::printf("downloaded and verified %s\nUnpack it and run its install.sh as root (docs/UBUNTU_INSTALL.md).\n", file.c_str());
    return 0;
#endif
}
