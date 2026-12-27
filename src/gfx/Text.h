#pragma once
// Smooth text. Glyph shapes come from the embedded rounded font, or from a system font for characters
// it does not contain; they are rasterised once per size and kept in the atlas. Message thread only.
#include "gfx/Atlas.h"

#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace bitlody::gfx {

enum class Face : std::uint8_t { regular, bold };

// A font is just a face and a size (em height in units). The interface uses few sizes; prefer these.
struct Font {
    Face face = Face::regular;
    float size = 12.0f;
    friend bool operator==(Font a, Font b) noexcept { return a.face == b.face && a.size == b.size; }
};
namespace fonts {
inline constexpr Font tiny{Face::regular, 9.5f};      // scales, units under knobs
inline constexpr Font small{Face::regular, 11.0f};    // dense lists, secondary labels
inline constexpr Font body{Face::regular, 12.5f};     // default
inline constexpr Font strong{Face::bold, 12.5f};      // names, active items
inline constexpr Font title{Face::bold, 14.0f};       // panel titles
inline constexpr Font display{Face::bold, 21.0f};     // tempo and position
}  // namespace fonts

struct Glyph {
    AtlasRegion region;                 // empty for spaces
    std::int16_t x = 0, y = 0;          // top-left of the mask relative to the pen on the baseline, physical pixels
};

class TextEngine {
public:
    // regular/bold: contents of a .ttz file (see tools/fonts/make_ui_fonts.py); empty falls back to system fonts.
    TextEngine(Atlas& atlas, std::string_view regular, std::string_view bold);
    ~TextEngine();

    // Everything that is shown passes through this table, null for none; see Words.h. Changing it takes effect with the
    // next frame. What the user is typing is not changed: TextBox draws it with Canvas::setVerbatim().
    void setWords(const class WordTable* words);
    std::string_view shown(std::string_view utf8);          // valid until the next call

    // Units
    float measure(Font font, std::string_view utf8);
    std::string elide(Font font, std::string_view utf8, float maxWidth, bool verbatim = false);          // shortens with "…"
    std::vector<std::string> wrap(Font font, std::string_view utf8, float maxWidth);   // at spaces, anywhere between CJK characters, at '\n'
    static float capHeight(Font font) noexcept { return font.size * 0.70f; }       // for vertical centring
    static float lineHeight(Font font) noexcept { return std::round(font.size * 1.45f); }

    // For Canvas: advance in units, and the mask for a physical size and a horizontal sub-pixel phase (0..3 quarters).
    float measureAsIs(Font font, std::string_view utf8);
    float advance(Font font, std::uint32_t codepoint);
    const Glyph& glyph(Font font, float scale, std::uint32_t codepoint, int phase);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Decodes one UTF-8 code point and advances i. Invalid bytes give U+FFFD.
std::uint32_t nextCodepoint(std::string_view text, std::size_t& i) noexcept;

}  // namespace bitlody::gfx
