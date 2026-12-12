// ids_viewer - screen text in the station's language (docs/LANGUAGES.md).
// English draws with raylib's built-in font, exactly as before. Hausa, Yoruba and Igbo need letters
// the built-in font lacks (ɓ ɗ ƙ ƴ, ẹ ọ ṣ, ị ụ ṅ and tone marks), so those draw with the bundled
// DejaVu Sans (data/fonts), loaded with every glyph the language file uses. Combining tone marks
// are placed over the letter before them, since raylib itself has no text shaping.
#pragma once
#include <string>
#include "ids/i18n.h"
#include "raylib.h"

namespace ids_ui {

// (Re)loads the font for this language. Returns false (and keeps the built-in font) when the
// language needs the Unicode font but data/fonts/DejaVuSans.ttf is missing.
bool init(const ids::Lang& lang, const std::string& dataDir);
void shutdown();
bool unicodeFont();

void drawText(const std::string& s, int x, int y, int size, Color c);
int measureText(const std::string& s, int size);
// Cuts the text (whole characters, with "..." when cut) so it is at most maxWidth pixels wide.
std::string fit(const std::string& s, int size, int maxWidth);

}  // namespace ids_ui
