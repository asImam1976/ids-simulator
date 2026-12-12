// IDS Engine - on-screen language support (see ids/i18n.h, docs/LANGUAGES.md).
#include "ids/i18n.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

#include "ids/json.h"

namespace ids {

namespace {

using Table = std::vector<std::pair<std::string, std::string>>;

Table tableOf(const Json& obj) {
    Table t;
    if (!obj.isObject()) return t;
    for (const auto& [k, v] : obj.members())
        if (v.isString()) t.emplace_back(k, v.str());
    std::sort(t.begin(), t.end());
    return t;
}

const std::string* find(const Table& t, const std::string& key) {
    auto it = std::lower_bound(t.begin(), t.end(), key, [](const auto& p, const std::string& k) { return p.first < k; });
    return it != t.end() && it->first == key ? &it->second : nullptr;
}

std::string readFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return {};
    std::ostringstream ss; ss << f.rdbuf();
    return ss.str();
}

std::string trim(std::string s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ' || s.back() == '\t')) s.pop_back();
    std::size_t b = 0;
    while (b < s.size() && (s[b] == ' ' || s[b] == '\t' || static_cast<unsigned char>(s[b]) == 0xEF)) {
        if (static_cast<unsigned char>(s[b]) == 0xEF && s.size() >= b + 3) { b += 3; continue; }   // UTF-8 BOM (Notepad)
        ++b;
    }
    return s.substr(b);
}

LanguageInfo infoOf(const Json& j, const std::string& file) {
    LanguageInfo i;
    i.code = j.get("code", "");
    i.name = j.get("name", i.code.c_str());
    i.nativeName = j.get("native_name", i.name.c_str());
    i.reviewStatus = j.get("review_status", "machine_translation_needs_native_review");
    i.file = file;
    return i;
}

}  // namespace

bool Lang::loadText(const std::string& englishJson, const std::string& langJson, std::string* err) {
    en_.clear(); tr_.clear(); phrases_.clear();
    code_ = "en"; info_ = LanguageInfo{"en", "English", "English", "reviewed", ""};
    try {
        if (!englishJson.empty()) en_ = tableOf(Json::parse(englishJson)["strings"]);
        if (langJson.empty()) return true;
        Json j = Json::parse(langJson);
        info_ = infoOf(j, "");
        code_ = info_.code.empty() ? "en" : info_.code;
        tr_ = tableOf(j["strings"]);
        Table ph = tableOf(j["phrases"]);
        phrases_.assign(ph.begin(), ph.end());
        std::stable_sort(phrases_.begin(), phrases_.end(), [](const auto& a, const auto& b) { return a.first.size() > b.first.size(); });
        return true;
    } catch (const std::exception& e) {
        if (err) *err = e.what();
        tr_.clear(); phrases_.clear(); code_ = "en";
        return false;
    }
}

bool Lang::load(const std::string& dataDir, const std::string& code, std::string* err) {
    const std::string dir = dataDir + "/lang/";
    std::string en = readFile(dir + "en.json");
    if (code.empty() || code == "en") return loadText(en, "", err);
    std::string other = readFile(dir + code + ".json");
    if (other.empty()) {
        loadText(en, "", nullptr);
        if (err) *err = "no language file " + dir + code + ".json";
        return false;
    }
    bool ok = loadText(en, other, err);
    info_.file = dir + code + ".json";
    return ok;
}

bool Lang::has(const std::string& key) const { return find(tr_, key) || find(en_, key); }

std::string Lang::tr(const std::string& key) const {
    if (const std::string* s = find(tr_, key)) return *s;
    if (const std::string* s = find(en_, key)) return *s;
    return key;
}

std::string Lang::trf(const std::string& key, const std::vector<std::string>& args) const {
    std::string s = tr(key), out;
    out.reserve(s.size() + 16);
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '{' && i + 2 < s.size() && s[i + 1] >= '0' && s[i + 1] <= '9' && s[i + 2] == '}') {
            std::size_t n = static_cast<std::size_t>(s[i + 1] - '0');
            if (n < args.size()) out += args[n];
            i += 2;
        } else out += s[i];
    }
    return out;
}

std::string Lang::translateLog(const std::string& line) const {
    if (phrases_.empty()) return line;
    // Replace left to right, at each position trying the longest phrase first; replaced text is
    // never searched again, so a translation can't be re-translated.
    std::string out;
    out.reserve(line.size() + 32);
    std::size_t i = 0;
    while (i < line.size()) {
        bool hit = false;
        for (const auto& [en, loc] : phrases_) {
            if (en.empty() || line.compare(i, en.size(), en) != 0) continue;
            // whole words only: "red_light" must not match inside "no_red_light_x"
            auto word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
            if (i > 0 && word(line[i - 1]) && word(en.front())) continue;
            std::size_t e = i + en.size();
            if (e < line.size() && word(line[e]) && word(en.back())) continue;
            out += loc; i = e; hit = true;
            break;
        }
        if (!hit) out += line[i++];
    }
    return out;
}

std::vector<int> Lang::codepoints() const {
    std::set<int> cps;
    for (int c = 32; c < 127; ++c) cps.insert(c);
    for (int c = 0xA0; c <= 0xFF; ++c) cps.insert(c);      // Latin-1 (°, é ...)
    for (int c : {0x2013, 0x2014, 0x2018, 0x2019, 0x201C, 0x201D, 0x2026, 0x2022}) cps.insert(c);
    auto add = [&](const Table& t) { for (const auto& p : t) for (int c : utf8Decode(p.second)) cps.insert(c); };
    add(en_); add(tr_);
    for (const auto& p : phrases_) for (int c : utf8Decode(p.second)) cps.insert(c);
    return {cps.begin(), cps.end()};
}

std::vector<LanguageInfo> Lang::available(const std::string& dataDir) {
    std::vector<LanguageInfo> out;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(dataDir + "/lang", ec)) {
        if (e.path().extension() != ".json") continue;
        try {
            Json j = Json::parse(readFile(e.path().string()));
            LanguageInfo i = infoOf(j, e.path().string());
            if (i.code.empty()) continue;
            if (i.code == "en") i.reviewStatus = "reviewed";
            out.push_back(i);
        } catch (...) {}
    }
    std::sort(out.begin(), out.end(), [](const LanguageInfo& a, const LanguageInfo& b) {
        if ((a.code == "en") != (b.code == "en")) return a.code == "en";
        return a.code < b.code;
    });
    return out;
}

std::string Lang::chooseCode(const std::string& dataDir, const std::string& argCode) {
    if (!argCode.empty()) return argCode;
    if (const char* e = std::getenv("IDS_LANG")) { std::string s = trim(e); if (!s.empty()) return s; }
    std::string s = trim(readFile(dataDir + "/lang/station.txt"));
    // the file may hold comments; the first line that isn't one is the code
    std::istringstream is(s);
    for (std::string l; std::getline(is, l);) {
        l = trim(l);
        if (!l.empty() && l[0] != '#') return l;
    }
    return "en";
}

// ---- UTF-8

std::vector<int> utf8Decode(const std::string& s) {
    std::vector<int> out;
    for (std::size_t i = 0; i < s.size();) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        int cp = '?', n = 1;
        if (c < 0x80) cp = c;
        else if ((c >> 5) == 6 && i + 1 < s.size()) { cp = ((c & 0x1F) << 6) | (s[i + 1] & 0x3F); n = 2; }
        else if ((c >> 4) == 14 && i + 2 < s.size()) { cp = ((c & 0x0F) << 12) | ((s[i + 1] & 0x3F) << 6) | (s[i + 2] & 0x3F); n = 3; }
        else if ((c >> 3) == 30 && i + 3 < s.size()) { cp = ((c & 0x07) << 18) | ((s[i + 1] & 0x3F) << 12) | ((s[i + 2] & 0x3F) << 6) | (s[i + 3] & 0x3F); n = 4; }
        out.push_back(cp);
        i += static_cast<std::size_t>(n);
    }
    return out;
}

std::string utf8Encode(int cp) {
    std::string o;
    if (cp < 0x80) o += static_cast<char>(cp);
    else if (cp < 0x800) { o += static_cast<char>(0xC0 | (cp >> 6)); o += static_cast<char>(0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000) { o += static_cast<char>(0xE0 | (cp >> 12)); o += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); o += static_cast<char>(0x80 | (cp & 0x3F)); }
    else { o += static_cast<char>(0xF0 | (cp >> 18)); o += static_cast<char>(0x80 | ((cp >> 12) & 0x3F)); o += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); o += static_cast<char>(0x80 | (cp & 0x3F)); }
    return o;
}

bool isCombiningMark(int cp) { return (cp >= 0x0300 && cp <= 0x036F) || (cp >= 0x1DC0 && cp <= 0x1DFF); }

std::string utf8Truncate(const std::string& s, std::size_t maxChars) {
    std::size_t chars = 0, i = 0;
    while (i < s.size()) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        std::size_t n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
        int cp = utf8Decode(s.substr(i, n)).front();
        if (!isCombiningMark(cp)) {
            if (chars == maxChars) break;
            ++chars;
        }
        i += n;
    }
    return s.substr(0, std::min(i, s.size()));
}

}  // namespace ids
