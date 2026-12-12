// ids_viewer - screen text in the station's language (see ui_text.h).
#include "ui_text.h"

#include <filesystem>
#include <vector>

namespace ids_ui {

namespace {
Font gFont{};
bool gLoaded = false;
constexpr int kBaseSize = 48;   // glyph atlas size; the biggest HUD text is 64 px

float spacingFor(int size) { return size / 20.0f; }

// Uppercase letters in the ranges the four languages use (tone marks sit higher over them).
bool isUpper(int cp) {
    if (cp >= 'A' && cp <= 'Z') return true;
    if (cp >= 0xC0 && cp <= 0xDE && cp != 0xD7) return true;
    if (cp >= 0x100 && cp <= 0x17F) return (cp % 2) == 0;
    if (cp == 0x181 || cp == 0x18A || cp == 0x198 || cp == 0x1B3) return true;   // Ɓ Ɗ Ƙ Ƴ
    if (cp >= 0x1E00 && cp <= 0x1EFF) return (cp % 2) == 0;
    return false;
}

const GlyphInfo& glyph(int cp, int* index) {
    *index = GetGlyphIndex(gFont, cp);
    return gFont.glyphs[*index];
}
}  // namespace

bool init(const ids::Lang& lang, const std::string& dataDir) {
    shutdown();
    if (lang.isEnglish()) return true;
    const std::string path = dataDir + "/fonts/DejaVuSans.ttf";
    if (!std::filesystem::exists(path)) {
        TraceLog(LOG_WARNING, "language %s needs %s, which is missing: screen text stays in the built-in font", lang.code().c_str(), path.c_str());
        return false;
    }
    std::vector<int> cps = lang.codepoints();
    gFont = LoadFontEx(path.c_str(), kBaseSize, cps.data(), static_cast<int>(cps.size()));
    if (gFont.glyphCount <= 0 || gFont.texture.id == 0) { gFont = Font{}; return false; }
    SetTextureFilter(gFont.texture, TEXTURE_FILTER_BILINEAR);
    gLoaded = true;
    return true;
}

void shutdown() {
    if (gLoaded) UnloadFont(gFont);
    gFont = Font{};
    gLoaded = false;
}

bool unicodeFont() { return gLoaded; }

void drawText(const std::string& s, int x, int y, int size, Color c) {
    if (!gLoaded) { DrawText(s.c_str(), x, y, size, c); return; }
    const float scale = static_cast<float>(size) / gFont.baseSize, sp = spacingFor(size);
    float pen = static_cast<float>(x);
    int prev = 0;
    for (int cp : ids::utf8Decode(s)) {
        if (ids::isCombiningMark(cp)) {
            // zero-width mark: drawn from the pen position, its negative bearing puts it over the
            // letter before; raised a little over capitals
            float lift = isUpper(prev) ? size * 0.16f : 0.f;
            DrawTextCodepoint(gFont, cp, {pen - sp, y - lift}, static_cast<float>(size), c);
            continue;
        }
        int idx = 0;
        const GlyphInfo& g = glyph(cp, &idx);
        if (cp != ' ' && cp != '\t') DrawTextCodepoint(gFont, cp, {pen, static_cast<float>(y)}, static_cast<float>(size), c);
        pen += (g.advanceX ? g.advanceX : gFont.recs[idx].width) * scale + sp;
        prev = cp;
    }
}

int measureText(const std::string& s, int size) {
    if (!gLoaded) return MeasureText(s.c_str(), size);
    const float scale = static_cast<float>(size) / gFont.baseSize, sp = spacingFor(size);
    float w = 0;
    for (int cp : ids::utf8Decode(s)) {
        if (ids::isCombiningMark(cp)) continue;
        int idx = 0;
        const GlyphInfo& g = glyph(cp, &idx);
        w += (g.advanceX ? g.advanceX : gFont.recs[idx].width) * scale + sp;
    }
    return static_cast<int>(w);
}

std::string fit(const std::string& s, int size, int maxWidth) {
    if (measureText(s, size) <= maxWidth) return s;
    std::size_t n = ids::utf8Decode(s).size();
    while (n > 0) {
        std::string t = ids::utf8Truncate(s, --n) + "...";
        if (measureText(t, size) <= maxWidth) return t;
    }
    return "";
}

}  // namespace ids_ui
