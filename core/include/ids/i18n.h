// IDS Engine - on-screen language support for the driver station (docs/LANGUAGES.md).
// Language files live in data/lang/<code>.json (en, ha, yo, ig ship). Each holds "strings" (fixed
// screen text by key, with {0} {1} ... placeholders) and "phrases" (English fragments of lesson
// messages and their translation, used to translate scored-event lines on the trainee display).
// A missing key falls back to English, then to the key itself, so a partial file never blanks the
// screen. Nothing in the simulation or the assessment depends on the language.
#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace ids {

struct LanguageInfo {
    std::string code, name, nativeName;
    std::string reviewStatus;    // "reviewed" or "machine_translation_needs_native_review"
    std::string file;
};

class Lang {
public:
    // Loads English plus the requested language from <dataDir>/lang. Unknown code: English only, false.
    bool load(const std::string& dataDir, const std::string& code, std::string* err = nullptr);
    // Loads from JSON text (tests); `english` may be empty.
    bool loadText(const std::string& englishJson, const std::string& langJson, std::string* err = nullptr);

    const std::string& code() const { return code_; }
    const LanguageInfo& info() const { return info_; }
    bool isEnglish() const { return code_.empty() || code_ == "en"; }
    bool needsReview() const { return info_.reviewStatus != "reviewed" && !isEnglish(); }

    // Fixed text by key ("hud.ignition"). Falls back to English, then the key.
    std::string tr(const std::string& key) const;
    // tr() then {0} {1} ... replaced by args.
    std::string trf(const std::string& key, const std::vector<std::string>& args) const;
    bool has(const std::string& key) const;

    // Translates a lesson log line on the trainee display: known English phrases are replaced,
    // longest first, and anything not in the table stays as it was.
    std::string translateLog(const std::string& line) const;

    // Every Unicode code point used by the loaded strings (for loading font glyphs).
    std::vector<int> codepoints() const;

    // Languages found in <dataDir>/lang, English first.
    static std::vector<LanguageInfo> available(const std::string& dataDir);
    // The station's language: --lang argument, else IDS_LANG, else <dataDir>/lang/station.txt, else "en".
    static std::string chooseCode(const std::string& dataDir, const std::string& argCode);

private:
    std::string code_ = "en";
    LanguageInfo info_;
    std::vector<std::pair<std::string, std::string>> en_, tr_;          // sorted by key
    std::vector<std::pair<std::string, std::string>> phrases_;          // longest English first
};

// UTF-8 helpers (screen text is UTF-8 everywhere).
std::vector<int> utf8Decode(const std::string& s);
std::string utf8Encode(int cp);
// Cuts to at most maxChars code points without splitting a character (combining marks do not count).
std::string utf8Truncate(const std::string& s, std::size_t maxChars);
bool isCombiningMark(int cp);

}  // namespace ids
