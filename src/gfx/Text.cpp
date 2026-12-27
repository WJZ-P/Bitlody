#include "gfx/Text.h"

#include "gfx/Raster.h"
#include "gfx/Words.h"

#include <algorithm>
#include <cstdint>
#include <string>

namespace bitlody::gfx {

std::uint32_t nextCodepoint(std::string_view t, std::size_t& i) noexcept {
    const auto byte = [&](std::size_t k) { return static_cast<std::uint8_t>(t[k]); };
    const std::uint8_t c = byte(i++);
    if (c < 0x80) return c;
    const int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    if (extra == 0 || i + static_cast<std::size_t>(extra) > t.size()) return 0xFFFD;
    std::uint32_t cp = c & (0x3Fu >> extra);
    for (int k = 0; k < extra; ++k) {
        if ((byte(i) & 0xC0) != 0x80) return 0xFFFD;
        cp = (cp << 6) | (byte(i++) & 0x3Fu);
    }
    return cp;
}

namespace {

constexpr float kEm = 100.0f;           // outlines are cached at this size and scaled

struct Outline {
    juce::Path path;                    // baseline at y = 0, pen at x = 0, em = kEm
    float advance = 0.0f;               // for em = kEm
};

struct GlyphKey {
    std::uint32_t cp;
    std::uint32_t size;                 // physical size in 1/16 pixel
    std::uint8_t face, phase;
    friend bool operator==(const GlyphKey& a, const GlyphKey& b) noexcept { return a.cp == b.cp && a.size == b.size && a.face == b.face && a.phase == b.phase; }
};
struct GlyphKeyHash {
    std::size_t operator()(const GlyphKey& k) const noexcept {
        std::uint64_t h = (static_cast<std::uint64_t>(k.cp) << 32) ^ (static_cast<std::uint64_t>(k.size) << 8) ^ (static_cast<std::uint64_t>(k.face) << 4) ^ k.phase;
        h *= 0x9E3779B97F4A7C15ull;
        return static_cast<std::size_t>(h ^ (h >> 29));
    }
};

bool isCjk(std::uint32_t cp) noexcept { return cp >= 0x2E80 && cp < 0xFB00; }

// Punctuation that must not start a line.
bool isClosing(std::uint32_t cp) noexcept {
    switch (cp) {
        case 0x3001: case 0x3002: case 0xFF0C: case 0xFF01: case 0xFF1F: case 0xFF1A: case 0xFF1B: case 0xFF09: case 0x300D: case 0x300F: case 0x300B: case 0x201D: case 0x2026: return true;
        default: return false;
    }
}

}  // namespace

struct TextEngine::Impl {
    Atlas& atlas;
    juce::Font faces[2];
    std::unordered_map<std::uint32_t, Outline> outlines[2];
    std::unordered_map<GlyphKey, Glyph, GlyphKeyHash> glyphs;
    const WordTable* words = nullptr;
    std::unordered_map<std::string, std::string> converted;     // the same few hundred texts are drawn in every frame
    std::string wanted;

    static juce::Font make(std::string_view packed, bool bold) {
        juce::FontOptions options = bold ? juce::FontOptions(kEm, juce::Font::bold) : juce::FontOptions(kEm);
        if (packed.size() > 8 && packed.substr(0, 4) == "TTZ1") {
            std::vector<char> data(juce::ByteOrder::littleEndianInt(packed.data() + 4));
            juce::MemoryInputStream source(packed.data() + 8, packed.size() - 8, false);
            juce::GZIPDecompressorInputStream inflate(&source, false, juce::GZIPDecompressorInputStream::zlibFormat);
            if (inflate.read(data.data(), static_cast<int>(data.size())) == static_cast<int>(data.size()))
                if (const auto face = juce::Typeface::createSystemTypefaceFor(data.data(), data.size())) options = juce::FontOptions(face);   // copies the data
        }
        return juce::Font(options.withPointHeight(kEm).withFallbackEnabled(true));
    }

    const Outline& outline(Face face, std::uint32_t cp) {
        auto& map = outlines[static_cast<int>(face)];
        if (const auto it = map.find(cp); it != map.end()) return it->second;
        Outline o;
        const auto text = juce::String::charToString(static_cast<juce::juce_wchar>(cp));
        juce::GlyphArrangement arrangement;
        arrangement.addLineOfText(faces[static_cast<int>(face)], text, 0.0f, 0.0f);
        arrangement.createPath(o.path);
        o.advance = juce::GlyphArrangement::getStringWidth(faces[static_cast<int>(face)], text);
        return map.emplace(cp, std::move(o)).first->second;
    }
};

TextEngine::TextEngine(Atlas& atlas, std::string_view regular, std::string_view bold)
    : impl_(new Impl{atlas, {Impl::make(regular, false), Impl::make(bold.empty() ? regular : bold, true)}, {}, {}}) {}

TextEngine::~TextEngine() = default;

float TextEngine::advance(Font font, std::uint32_t cp) { return impl_->outline(font.face, cp).advance * font.size / kEm; }

const Glyph& TextEngine::glyph(Font font, float scale, std::uint32_t cp, int phase) {
    const float physical = font.size * scale;
    const GlyphKey key{cp, static_cast<std::uint32_t>(std::lround(physical * 16.0f)), static_cast<std::uint8_t>(font.face), static_cast<std::uint8_t>(phase)};
    if (const auto it = impl_->glyphs.find(key); it != impl_->glyphs.end()) return it->second;
    Glyph g;
    const auto& o = impl_->outline(font.face, cp);
    if (!o.path.isEmpty()) {
        const float k = physical / kEm;
        // Light text on dark surfaces looks thin when blended in sRGB; the exponent restores its weight.
        const Mask mask = rasterise(o.path, juce::AffineTransform::scale(k).translated(static_cast<float>(phase) * 0.25f, 0.0f), 0.82f);
        if (mask.width > 0)
            if (const auto region = impl_->atlas.allocate(mask.width, mask.height)) {
                impl_->atlas.write(*region, mask.pixels.data());
                g.region = *region;
                g.x = static_cast<std::int16_t>(mask.x);
                g.y = static_cast<std::int16_t>(mask.y);
            }
    }
    return impl_->glyphs.emplace(key, g).first->second;
}

void TextEngine::setWords(const WordTable* words) {
    if (impl_->words == words) return;
    impl_->words = words;
    impl_->converted.clear();
}

std::string_view TextEngine::shown(std::string_view text) {
    if (impl_->words == nullptr || std::none_of(text.begin(), text.end(), [](char c) { return static_cast<std::uint8_t>(c) >= 0xE0; })) return text;
    impl_->wanted.assign(text);
    if (const auto known = impl_->converted.find(impl_->wanted); known != impl_->converted.end()) return known->second;
    if (impl_->converted.size() > 4000) impl_->converted.clear();       // counters, positions and other texts that do not come back
    return impl_->converted.emplace(impl_->wanted, impl_->words->convert(impl_->wanted)).first->second;
}

float TextEngine::measure(Font font, std::string_view text) { return measureAsIs(font, shown(text)); }

float TextEngine::measureAsIs(Font font, std::string_view text) {
    float w = 0.0f;
    for (std::size_t i = 0; i < text.size();) w += advance(font, nextCodepoint(text, i));
    return w;
}

std::string TextEngine::elide(Font font, std::string_view given, float maxWidth, bool verbatim) {
    const std::string_view text = verbatim ? given : shown(given);
    if (measureAsIs(font, text) <= maxWidth) return std::string(text);
    const float dots = advance(font, 0x2026);
    if (dots > maxWidth) return {};
    float w = 0.0f;
    for (std::size_t i = 0; i < text.size();) {
        const std::size_t before = i;
        w += advance(font, nextCodepoint(text, i));
        if (w + dots > maxWidth) {
            auto cut = std::string(text.substr(0, before));
            while (!cut.empty() && cut.back() == ' ') cut.pop_back();
            return cut + "\xE2\x80\xA6";
        }
    }
    return std::string(text);
}

std::vector<std::string> TextEngine::wrap(Font font, std::string_view given, float maxWidth) {
    const std::string_view text = shown(given);
    std::vector<std::string> lines;
    constexpr std::size_t none = std::string_view::npos;
    std::size_t lineStart = 0, breakAt = none;
    float width = 0.0f, widthAtBreak = 0.0f;
    const auto emit = [&](std::size_t end) {
        std::string_view l = text.substr(lineStart, end - lineStart);
        while (!l.empty() && l.back() == ' ') l.remove_suffix(1);
        lines.emplace_back(l);
    };
    for (std::size_t i = 0; i < text.size();) {
        const std::size_t before = i;
        const std::uint32_t cp = nextCodepoint(text, i);
        if (cp == '\n') {
            emit(before);
            lineStart = i;
            width = widthAtBreak = 0.0f;
            breakAt = none;
            continue;
        }
        const float adv = advance(font, cp);
        if (isCjk(cp) && !isClosing(cp) && before > lineStart) {
            breakAt = before;
            widthAtBreak = width;
        }
        if (width + adv > maxWidth && before > lineStart && cp != ' ') {
            const bool soft = breakAt != none && breakAt > lineStart;
            emit(soft ? breakAt : before);
            lineStart = soft ? breakAt : before;
            width = soft ? width - widthAtBreak : 0.0f;
            breakAt = none;
            widthAtBreak = 0.0f;
        }
        width += adv;
        if (cp == ' ' || cp == '-' || cp == '/') {
            breakAt = i;
            widthAtBreak = width;
        }
    }
    if (lineStart < text.size() || lines.empty() || text.back() == '\n') emit(text.size());
    return lines;
}

}  // namespace bitlody::gfx
