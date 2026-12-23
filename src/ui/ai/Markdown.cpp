#include "ui/ai/Markdown.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <string_view>
#include <utility>

namespace bitlody::ui::ai {

namespace fonts = gfx::fonts;

namespace {

constexpr float kIndent = 14.0f, kParagraphGap = 5.0f, kCodePad = 7.0f;

bool isSpace(std::uint32_t c) noexcept { return c == ' ' || c == '\t'; }
bool isDigit(char c) noexcept { return c >= '0' && c <= '9'; }
bool isWord(std::uint32_t c) noexcept { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || (c >= 0xC0 && c < 0x2000); }
// Characters between which a line may end.
bool isWide(std::uint32_t c) noexcept { return (c >= 0x2E80 && c <= 0x9FFF) || (c >= 0xAC00 && c <= 0xD7AF) || (c >= 0xF900 && c <= 0xFAFF) || (c >= 0xFF00 && c <= 0xFFEF) || (c >= 0x20000 && c <= 0x3FFFF); }
// These never begin a line,
bool isClosing(std::uint32_t c) noexcept {
    static constexpr std::uint32_t list[] = {0x3001, 0x3002, 0xFF0C, 0xFF01, 0xFF1F, 0xFF1A, 0xFF1B, 0xFF09, 0x300D, 0x300F, 0x300B, 0x3011, 0x2019, 0x201D, 0x2026, 0xFF5E};
    return std::find(std::begin(list), std::end(list), c) != std::end(list);
}
// and these never end one.
bool isOpening(std::uint32_t c) noexcept {
    static constexpr std::uint32_t list[] = {0xFF08, 0x300C, 0x300E, 0x300A, 0x3010, 0x2018, 0x201C};
    return std::find(std::begin(list), std::end(list), c) != std::end(list);
}

// As UTF-8
void append(std::string& out, std::uint32_t c) {
    const int more = c < 0x80 ? 0 : c < 0x800 ? 1 : c < 0x10000 ? 2 : 3;        // bytes after the first
    static constexpr std::uint32_t kFirst[] = {0x00, 0xC0, 0xE0, 0xF0};
    out.push_back(static_cast<char>(kFirst[more] | (c >> (6 * more))));
    for (int i = more - 1; i >= 0; --i) out.push_back(static_cast<char>(0x80 | ((c >> (6 * i)) & 0x3F)));
}

std::string_view trimmedView(std::string_view s) {
    while (!s.empty() && isSpace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && (isSpace(static_cast<unsigned char>(s.back())) || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

// "- item", "3. item": how long the mark is, 0 when there is none.
std::size_t listMark(std::string_view line) {
    if (line.size() >= 2 && (line[0] == '-' || line[0] == '*' || line[0] == '+') && line[1] == ' ') return 2;
    std::size_t i = 0;
    while (i < line.size() && i < 3 && isDigit(line[i])) ++i;
    return i > 0 && i + 1 < line.size() && (line[i] == '.' || line[i] == ')') && line[i + 1] == ' ' ? i + 2 : 0;
}

bool isRule(std::string_view line) { return line.size() >= 3 && (line[0] == '-' || line[0] == '*' || line[0] == '_') && line.find_first_not_of(line[0]) == std::string_view::npos; }

// Table rows become one line with a wide gap between the cells; the row of dashes has nothing to say.
bool readTableRow(std::string_view line, std::string& out) {
    if (line.size() < 3 || line.front() != '|' || line.back() != '|') return false;
    out.clear();
    if (line.find_first_not_of("|-: ") == std::string_view::npos) return true;
    line = line.substr(1, line.size() - 2);
    while (true) {
        const auto end = line.find('|');
        if (!out.empty()) out += "  \xC2\xB7  ";
        out += trimmedView(line.substr(0, end));
        if (end == std::string_view::npos) return true;
        line.remove_prefix(end + 1);
    }
}

}  // namespace

// Characters with their looks, without the marks.
std::vector<MarkdownText::Letter> MarkdownText::read(const std::string& line, bool bold) {
    std::vector<std::uint32_t> in;
    for (std::size_t i = 0; i < line.size();) in.push_back(gfx::nextCodepoint(line, i));
    const auto at = [&](std::size_t i) { return i < in.size() ? in[i] : 0u; };
    const auto find = [&](std::size_t from, std::uint32_t c) {
        while (from < in.size() && in[from] != c) ++from;
        return from;
    };
    std::vector<Letter> out;
    out.reserve(in.size());
    const auto add = [&](std::uint32_t c, Style s, int link = -1) { out.push_back({c == '\t' ? ' ' : c, s, static_cast<std::int16_t>(link)}); };
    bool strong = bold;
    for (std::size_t i = 0; i < in.size(); ++i) {
        const std::uint32_t c = in[i];
        const Style now = strong ? Style::bold : Style::plain;
        if (c == '\\' && at(i + 1) != 0 && at(i + 1) < 0x80 && !isWord(at(i + 1)) && at(i + 1) != ' ') {
            add(in[++i], now);
        } else if ((c == '*' || c == '_') && at(i + 1) == c && (c == '*' || strong != bold || i == 0 || !isWord(at(i - 1)))) {
            if (strong == bold && isSpace(at(i + 2))) {     // "2 ** 3"
                add(c, now);
                add(c, now);
            } else {
                strong = !strong;
            }
            ++i;
        } else if (c == '*' || c == '_') {
            // There is no slanted face, so single marks just disappear when they are a pair around words.
            const bool opens = (i == 0 || !isWord(in[i - 1])) && at(i + 1) != 0 && !isSpace(at(i + 1));
            const bool closes = i > 0 && !isSpace(in[i - 1]) && !isWord(at(i + 1));
            const std::size_t other = find(i + 1, c);
            if (opens && other < in.size() && other > i + 1 && !isSpace(in[other - 1])) continue;
            if (closes && std::find(in.begin(), in.begin() + static_cast<std::ptrdiff_t>(i), c) != in.begin() + static_cast<std::ptrdiff_t>(i)) continue;
            add(c, now);
        } else if (c == '`') {
            const std::size_t end = find(i + 1, '`');
            for (std::size_t k = i + 1; k < end; ++k) add(in[k], Style::code);
            i = end;
        } else if (c == '[') {
            const std::size_t end = find(i + 1, ']'), stop = at(end + 1) == '(' ? find(end + 2, ')') : in.size();
            if (stop >= in.size()) {
                add(c, now);
                continue;
            }
            std::string address;
            for (std::size_t k = end + 2; k < stop; ++k) append(address, in[k]);
            const bool web = address.rfind("https://", 0) == 0 || address.rfind("http://", 0) == 0;
            if (web) links_.push_back(address);
            for (std::size_t k = i + 1; k < end; ++k) add(in[k], web ? Style::link : now, web ? static_cast<int>(links_.size()) - 1 : -1);
            i = stop;
        } else if (c == 'h' && (i == 0 || !isWord(in[i - 1]))) {
            std::size_t end = i;
            std::string address;
            while (end < in.size() && !isSpace(in[end]) && in[end] < 0x80 && in[end] != '<' && in[end] != '>' && in[end] != '"' && in[end] != '`') append(address, in[end++]);
            while (!address.empty() && std::string_view(".,;:!?)*_").find(address.back()) != std::string_view::npos) {
                address.pop_back();             // the end of the sentence
                --end;
            }
            if ((address.rfind("https://", 0) != 0 || address.size() < 10) && (address.rfind("http://", 0) != 0 || address.size() < 9)) {
                add(c, now);
                continue;
            }
            links_.push_back(address);
            for (std::size_t k = i; k < end; ++k) add(in[k], Style::link, static_cast<int>(links_.size()) - 1);
            i = end - 1;
        } else {
            add(c, now);
        }
    }
    return out;
}

void MarkdownText::addLine(gfx::TextEngine& engine, const std::vector<Letter>& letters, std::size_t from, std::size_t to, gfx::Font font, float left) {
    while (to > from && isSpace(letters[to - 1].code)) --to;
    Line line;
    line.y = height_;
    line.height = gfx::TextEngine::lineHeight(font) + (font.size > 12.0f ? 1.0f : 0.0f);
    line.baseline = line.y + (line.height + gfx::TextEngine::capHeight(font)) / 2.0f;
    line.from = runs_.size();
    float x = left;
    for (std::size_t i = from; i < to;) {
        Run run;
        run.style = letters[i].style;
        run.link = letters[i].link;
        run.font = run.style == Style::bold ? gfx::Font{gfx::Face::bold, font.size} : run.style == Style::code ? gfx::Font{font.face, font.size - 0.5f} : font;
        for (; i < to && letters[i].style == run.style && letters[i].link == run.link; ++i) append(run.text, letters[i].code);
        run.x = x + (run.style == Style::code ? 3.0f : 0.0f);
        run.width = engine.measure(run.font, run.text);
        x = run.x + run.width + (run.style == Style::code ? 3.0f : 0.0f);
        runs_.push_back(std::move(run));
    }
    line.to = runs_.size();
    lines_.push_back(line);
    used_ = std::max(used_, x);
    end_ = {x, line.baseline};
    height_ += line.height;
}

// Breaks one paragraph into lines.
void MarkdownText::put(gfx::TextEngine& engine, const std::vector<Letter>& letters, gfx::Font font, float left, float width) {
    const float room = std::max(20.0f, width - left);
    const gfx::Font bold{gfx::Face::bold, font.size};
    std::size_t start = 0, breakAt = 0;
    float x = 0.0f, xAtBreak = 0.0f;
    for (std::size_t i = 0; i < letters.size(); ++i) {
        const Letter& l = letters[i];
        const float edge = l.style == Style::code && (i == start || letters[i - 1].style != Style::code) ? 6.0f : 0.0f;      // the frame around code
        const float step = engine.advance(l.style == Style::bold ? bold : font, l.code) + edge;
        const bool before = i > start && (isOpening(l.code) || (isWide(l.code) && !isClosing(l.code) && !isOpening(letters[i - 1].code)));
        if (before) {
            breakAt = i;
            xAtBreak = x;
        }
        if (x + step > room && i > start && !isSpace(l.code)) {
            const bool soft = breakAt > start;
            const std::size_t end = soft ? breakAt : i;
            addLine(engine, letters, start, end, font, left);
            x = soft ? x - xAtBreak : 0.0f;
            start = end;
        }
        x += step;
        if (isSpace(l.code) || l.code == '-' || l.code == '/') {
            breakAt = i + 1;
            xAtBreak = x;
        }
    }
    if (start < letters.size() || letters.empty()) addLine(engine, letters, start, letters.size(), font, left);
}

// One line of a drum pattern or a table in code: every character has its column, wide ones have two.
void MarkdownText::putGrid(gfx::TextEngine& engine, const std::vector<Letter>& letters, gfx::Font font, float left, float cell) {
    addLine(engine, letters, 0, 0, font, left);
    Line& line = lines_.back();
    float x = left;
    for (const Letter& l : letters) {
        const float room = isWide(l.code) ? 2.0f * cell : cell;
        Run run;
        run.font = font;
        append(run.text, l.code);
        run.width = engine.advance(font, l.code);
        run.x = x + (room - run.width) / 2.0f;
        runs_.push_back(std::move(run));
        x += room;
    }
    line.to = runs_.size();
    end_.x = x;
}

namespace {

int columnsOf(std::string_view line) {
    int n = 0;
    for (std::size_t i = 0; i < line.size();) n += isWide(gfx::nextCodepoint(line, i)) ? 2 : 1;
    return n;
}

// Do the columns of this code mean something, and is there room for them?
bool isGrid(std::string_view code, float room, float cell) {
    bool grid = false;
    for (std::size_t from = 0; from < code.size();) {
        const std::size_t end = std::min(code.find('\n', from), code.size());
        const std::string_view line = code.substr(from, end - from);
        from = end + 1;
        if (static_cast<float>(columnsOf(line)) * cell > room) return false;
        const std::size_t text = line.find_first_not_of(' ');
        if (text == std::string_view::npos) continue;
        for (const char* gap : {"  ", "..", "--"}) grid = grid || line.find(gap, text) != std::string_view::npos;
    }
    return grid;
}

}  // namespace

void MarkdownText::layOut(gfx::TextEngine& engine, const std::string& text, float width) {
    if (text == text_ && width == wanted_) return;
    text_ = text;
    wanted_ = width;
    used_ = height_ = 0.0f;
    end_ = {};
    runs_.clear();
    lines_.clear();
    shapes_.clear();
    links_.clear();

    const float line = gfx::TextEngine::lineHeight(fonts::body) + 1.0f;
    bool inCode = false, inGrid = false, gap = false, tableHead = true;
    const float cell = engine.advance(fonts::small, '0');
    float codeTop = 0.0f;
    const auto closeCode = [&] {
        height_ += kCodePad - 2.0f;
        shapes_.push_back({Shape::Kind::box, {0.0f, codeTop, width, height_ - codeTop}});
        used_ = width;
        inCode = false;
        gap = true;
    };
    const auto space = [&](float amount) { if (!lines_.empty()) height_ += amount; };

    std::string cells;
    for (std::size_t from = 0; from <= text.size();) {
        const std::size_t end = std::min(text.find('\n', from), text.size());
        const std::string_view whole(text.data() + from, end - from);
        const std::string_view bare = trimmedView(whole);
        const bool last = end >= text.size();
        from = end + 1;

        if (bare.rfind("```", 0) == 0) {
            if (inCode) closeCode();
            else {
                space(kParagraphGap);
                inCode = true;
                inGrid = isGrid(std::string_view(text).substr(std::min(from, text.size()), text.find("```", from) - std::min(from, text.size())), width - 2.0f * kCodePad, cell);
                codeTop = height_;
                height_ += kCodePad - 1.0f;
            }
            continue;
        }
        if (inCode) {
            if (last && bare.empty()) break;
            std::vector<Letter> letters;
            for (std::size_t i = 0; i < whole.size();)
                if (const auto c = gfx::nextCodepoint(whole, i); c != '\r') letters.push_back({c == '\t' ? ' ' : c, Style::plain, -1});
            if (inGrid) putGrid(engine, letters, fonts::small, kCodePad + 1.0f, cell);
            else put(engine, letters, fonts::small, kCodePad + 1.0f, width - kCodePad);
            continue;
        }
        if (bare.empty()) {
            gap = true;
            tableHead = true;
            continue;
        }
        if (isRule(bare)) {
            space(kParagraphGap + 1.0f);
            shapes_.push_back({Shape::Kind::rule, {0.0f, height_, width, 1.0f}});
            height_ += 1.0f;
            gap = true;
            continue;
        }

        const std::size_t indent = static_cast<std::size_t>(bare.data() - whole.data());
        if (const std::size_t hashes = bare.find_first_not_of('#'); hashes != std::string_view::npos && hashes > 0 && hashes <= 6 && bare[hashes] == ' ') {
            space(kParagraphGap + 2.0f);
            put(engine, read(std::string(trimmedView(bare.substr(hashes))), true), hashes <= 2 ? gfx::Font{gfx::Face::regular, 13.5f} : fonts::body, 0.0f, width);
            gap = false;
            height_ += 1.0f;
            continue;
        }
        if (readTableRow(bare, cells)) {
            if (cells.empty()) continue;
            space(gap ? kParagraphGap : 2.0f);
            gap = false;
            put(engine, read(cells, std::exchange(tableHead, false)), fonts::body, 0.0f, width);
            continue;
        }
        space(gap ? kParagraphGap : 0.0f);
        const bool first = lines_.empty();
        if (const std::size_t mark = listMark(bare); mark > 0) {
            if (!gap && !first) height_ += 2.0f;
            const float left = kIndent * static_cast<float>(1 + std::min<std::size_t>(indent / 2, 3));
            const float top = height_;
            if (mark == 2 && !isDigit(bare[0])) {
                shapes_.push_back({Shape::Kind::dot, {left - 9.0f, top + line / 2.0f - 1.5f, 3.0f, 3.0f}});
                put(engine, read(std::string(trimmedView(bare.substr(mark))), false), fonts::body, left, width);
            } else {
                const std::string number(bare.substr(0, mark - 1));
                const float room = std::max(left, engine.measure(fonts::body, number) + 6.0f);
                const std::size_t before = lines_.size();
                put(engine, read(std::string(trimmedView(bare.substr(mark))), false), fonts::body, room, width);
                Run run;
                run.text = number;
                run.font = fonts::body;
                run.width = engine.measure(fonts::body, number);
                run.x = room - 6.0f - run.width;
                // In front of the runs of its line, so that every line keeps one range of runs.
                Line& l = lines_[before];
                runs_.insert(runs_.begin() + static_cast<std::ptrdiff_t>(l.from), std::move(run));
                ++l.to;
                for (std::size_t i = before + 1; i < lines_.size(); ++i) {
                    ++lines_[i].from;
                    ++lines_[i].to;
                }
            }
        } else if (bare[0] == '>') {
            const float top = height_;
            put(engine, read(std::string(trimmedView(bare.substr(1))), false), fonts::body, 10.0f, width);
            if (!gap && !shapes_.empty() && shapes_.back().kind == Shape::Kind::bar && std::abs(shapes_.back().area.bottom() - top) < 0.5f) shapes_.back().area.h = height_ - shapes_.back().area.y;
            else shapes_.push_back({Shape::Kind::bar, {1.0f, top, 2.0f, height_ - top}});
        } else {
            put(engine, read(std::string(bare), false), fonts::body, 0.0f, width);
        }
        gap = false;
    }
    if (inCode) closeCode();
}

std::vector<std::string> MarkdownText::lines() const {
    std::vector<std::string> out;
    for (const auto& l : lines_) {
        std::string text;
        for (std::size_t i = l.from; i < l.to; ++i) text += runs_[i].text;
        out.push_back(std::move(text));
    }
    return out;
}

int MarkdownText::linkAt(float x, float y) const noexcept {
    for (const auto& l : lines_) {
        if (y < l.y || y >= l.y + l.height) continue;
        for (std::size_t i = l.from; i < l.to; ++i)
            if (runs_[i].link >= 0 && x >= runs_[i].x && x < runs_[i].x + runs_[i].width) return runs_[i].link;
    }
    return -1;
}

void MarkdownText::draw(gfx::Canvas& c, const Theme& theme, float x, float y, Color ink, int link) const {
    const gfx::RectF seen = c.clip();
    for (const auto& s : shapes_) {
        const gfx::RectF r = s.area.moved(x, y);
        if (r.bottom() < seen.y || r.y > seen.bottom()) continue;
        switch (s.kind) {
            case Shape::Kind::dot: c.box(r, ink.fade(0.7f), 1.5f); break;
            case Shape::Kind::box: c.box(r, theme.inset, 5.0f); break;
            case Shape::Kind::bar: c.box(r, theme.ai.fade(0.6f), 1.0f); break;
            case Shape::Kind::rule: c.rect(r, ink.fade(0.18f)); break;
        }
    }
    for (const auto& l : lines_) {
        if (y + l.y + l.height < seen.y) continue;
        if (y + l.y > seen.bottom()) break;
        for (std::size_t i = l.from; i < l.to; ++i) {
            const Run& r = runs_[i];
            if (r.style == Style::code) {
                const float cap = gfx::TextEngine::capHeight(r.font);
                c.box({x + r.x - 3.0f, y + l.baseline - cap - 3.5f, r.width + 6.0f, cap + 7.0f}, theme.inset.withAlpha(0.75f), 3.5f);
            }
            const Color color = r.style == Style::link ? theme.accent : ink;
            c.text(r.font, x + r.x, y + l.baseline, r.text, color);
            if (r.style == Style::link) c.rect({x + r.x, y + l.baseline + 2.0f, r.width, 1.0f}, color.fade(r.link == link ? 0.9f : 0.35f));
        }
    }
}

}  // namespace bitlody::ui::ai
