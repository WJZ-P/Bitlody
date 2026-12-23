#pragma once
// The simple Markdown in which models answer, as a picture: paragraphs, headings, lists, quotes, code, tables, bold words
// and links. layOut() breaks the text for a width and keeps the result, so that drawing is cheap. An answer that is still
// coming in is laid out again and again; marks that are not closed yet already count.
#include "gfx/Canvas.h"
#include "ui/Theme.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace bitlody::ui::ai {

class MarkdownText {
public:
    // Does nothing when text and width are the same as before.
    void layOut(gfx::TextEngine& engine, const std::string& text, float width);
    float width() const noexcept { return used_; }              // of the longest line
    float height() const noexcept { return height_; }
    gfx::Point end() const noexcept { return end_; }            // behind the last character, on the baseline

    // (x, y) is the top left corner. `link` is the number of the link under the pointer, see linkAt().
    void draw(gfx::Canvas& c, const Theme& theme, float x, float y, Color ink, int link = -1) const;
    int linkAt(float x, float y) const noexcept;                // -1: none; local to the text
    const std::string& address(int link) const { return links_[static_cast<std::size_t>(link)]; }
    std::vector<std::string> lines() const;                     // what can be read, line by line

private:
    enum class Style : std::uint8_t { plain, bold, code, link };
    struct Letter { std::uint32_t code; Style style; std::int16_t link; };
    struct Run { float x = 0.0f, width = 0.0f; gfx::Font font; Style style = Style::plain; int link = -1; std::string text; };
    struct Line { float y = 0.0f, height = 0.0f, baseline = 0.0f; std::size_t from = 0, to = 0; };       // runs [from, to)
    struct Shape { enum class Kind : std::uint8_t { dot, box, bar, rule } kind; gfx::RectF area; };      // what is behind or beside the text

    std::vector<Letter> read(const std::string& line, bool bold);
    void put(gfx::TextEngine& engine, const std::vector<Letter>& letters, gfx::Font font, float left, float width);
    void putGrid(gfx::TextEngine& engine, const std::vector<Letter>& letters, gfx::Font font, float left, float cell);
    void addLine(gfx::TextEngine& engine, const std::vector<Letter>& letters, std::size_t from, std::size_t to, gfx::Font font, float left);

    std::string text_;
    float wanted_ = -1.0f, used_ = 0.0f, height_ = 0.0f;
    gfx::Point end_;
    std::vector<Run> runs_;
    std::vector<Line> lines_;
    std::vector<Shape> shapes_;
    std::vector<std::string> links_;
};

}  // namespace bitlody::ui::ai
