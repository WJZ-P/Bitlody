#include "gfx/Sprites.h"

#include <algorithm>
#include <array>
#include <charconv>

namespace bitlody::gfx {

namespace {

std::vector<std::string_view> splitWords(std::string_view s) {
    std::vector<std::string_view> out;
    std::size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
        const std::size_t start = i;
        while (i < s.size() && s[i] != ' ' && s[i] != '\t') ++i;
        if (i > start) out.push_back(s.substr(start, i - start));
    }
    return out;
}

template <class T>
bool parseNumber(std::string_view s, T& v) {
    int whole = 0;
    const auto r = std::from_chars(s.data(), s.data() + s.size(), whole);
    v = static_cast<T>(whole);
    return r.ec == std::errc() && r.ptr == s.data() + s.size();
}

}  // namespace

std::string SpriteSheet::addText(std::string_view fileName, std::string_view text) {
    std::array<std::uint32_t, 128> palette{};
    const auto resetPalette = [&] {
        palette.fill(0);
        palette['#'] = Color(255, 255, 255).packed();
        palette['+'] = Color(199, 199, 199).packed();
        palette['-'] = Color(140, 140, 140).packed();
        palette['='] = Color(89, 89, 89).packed();
    };
    resetPalette();

    enum class Mode { none, palette, rows } mode = Mode::none;
    Sprite sprite;
    int framesWanted = 1, row = 0;
    std::vector<std::uint32_t> px;
    int lineNo = 0;
    const auto fail = [&](const std::string& what) { return std::string(fileName) + ":" + std::to_string(lineNo) + ": " + what; };

    std::size_t pos = 0;
    while (pos <= text.size()) {
        const std::size_t eol = std::min(text.find('\n', pos), text.size());
        std::string_view line = text.substr(pos, eol - pos);
        pos = eol + 1;
        ++lineNo;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);

        if (mode != Mode::rows && (line.empty() || line[0] == ';')) continue;
        if (mode == Mode::rows && line.empty()) {
            if (row != 0) return fail("blank line inside a frame of \"" + sprite.name + "\"");
            continue;
        }
        if (line[0] == '@') {
            if (mode == Mode::rows) return fail("sprite \"" + sprite.name + "\" has too few rows");
            const auto words = splitWords(line);
            if (words[0] == "@palette") {
                resetPalette();
                mode = Mode::palette;
            } else if (words[0] == "@sprite" && words.size() >= 3) {
                sprite = Sprite{};
                sprite.name = std::string(words[1]);
                const auto x = words[2].find('x');
                if (x == std::string_view::npos || !parseNumber(words[2].substr(0, x), sprite.w) || !parseNumber(words[2].substr(x + 1), sprite.h) || sprite.w < 1 || sprite.h < 1 || sprite.w > 512 || sprite.h > 512)
                    return fail("bad size in: " + std::string(line));
                framesWanted = 1;
                for (std::size_t i = 3; i < words.size(); ++i) {
                    bool good = false;
                    if (words[i].rfind("frames=", 0) == 0) good = parseNumber(words[i].substr(7), framesWanted) && framesWanted > 0;
                    else if (words[i].rfind("fps=", 0) == 0) good = parseNumber(words[i].substr(4), sprite.fps);
                    if (!good) return fail("bad option " + std::string(words[i]));
                }
                if (sprites_.count(sprite.name)) return fail("duplicate sprite \"" + sprite.name + "\"");
                px.assign(static_cast<std::size_t>(sprite.w * sprite.h), 0);
                row = 0;
                mode = Mode::rows;
            } else {
                return fail("unknown directive: " + std::string(line));
            }
            continue;
        }
        if (mode == Mode::palette) {
            const auto words = splitWords(line);
            if (words.size() < 2 || words[0].size() != 1 || static_cast<unsigned char>(words[0][0]) >= 128) return fail("expected a letter and a colour, got: " + std::string(line));
            palette[static_cast<std::size_t>(words[0][0])] = Color::parse(words[1]).packed();
            continue;
        }
        if (mode == Mode::none) return fail("unexpected text: " + std::string(line));

        while (!line.empty() && line.size() > static_cast<std::size_t>(sprite.w) && line.back() == ' ') line.remove_suffix(1);
        if (line.size() != static_cast<std::size_t>(sprite.w))
            return fail("row of \"" + sprite.name + "\" has " + std::to_string(line.size()) + " characters, expected " + std::to_string(sprite.w));
        for (int x = 0; x < sprite.w; ++x) {
            const char ch = line[static_cast<std::size_t>(x)];
            if (ch == '.' || ch == ' ') continue;
            const auto c = static_cast<unsigned char>(ch) < 128 ? palette[static_cast<std::size_t>(ch)] : 0;
            if (c == 0) return fail(std::string("character '") + ch + "' is not in the palette (sprite \"" + sprite.name + "\")");
            px[static_cast<std::size_t>(row * sprite.w + x)] = c;
        }
        if (++row == sprite.h) {
            const auto region = atlas_.allocate(sprite.w, sprite.h);
            if (!region) return fail("the atlas is full");
            atlas_.write(*region, px.data());
            sprite.frames.push_back(*region);
            px.assign(px.size(), 0);
            row = 0;
            if (static_cast<int>(sprite.frames.size()) == framesWanted) {
                sprites_.emplace(sprite.name, sprite);
                mode = Mode::none;
            }
        }
    }
    if (mode == Mode::rows) return fail("the file ends inside sprite \"" + sprite.name + "\"");
    return {};
}

const Sprite& SpriteSheet::get(std::string_view name) const {
    if (const auto it = sprites_.find(std::string(name)); it != sprites_.end()) return it->second;
    if (std::find(missing_.begin(), missing_.end(), name) == missing_.end()) missing_.emplace_back(name);
    if (placeholder_.frames.empty()) {
        placeholder_.w = placeholder_.h = 8;
        std::vector<std::uint32_t> px(64, 0);
        for (int i = 0; i < 8; ++i)
            px[static_cast<std::size_t>(i)] = px[static_cast<std::size_t>(56 + i)] = px[static_cast<std::size_t>(i * 8)] = px[static_cast<std::size_t>(i * 8 + 7)] =
                px[static_cast<std::size_t>(i * 9)] = px[static_cast<std::size_t>(i * 7 + 7)] = Color(255, 0, 255).packed();
        if (const auto r = atlas_.allocate(8, 8)) {
            atlas_.write(*r, px.data());
            placeholder_.frames.push_back(*r);
        }
    }
    return placeholder_;
}

std::vector<std::string> SpriteSheet::names() const {
    std::vector<std::string> out;
    for (const auto& [n, s] : sprites_) out.push_back(n);
    std::sort(out.begin(), out.end());
    return out;
}

}  // namespace bitlody::gfx
