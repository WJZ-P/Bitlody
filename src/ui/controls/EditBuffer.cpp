#include "ui/controls/EditBuffer.h"

#include "gfx/Text.h"

#include <cstddef>

namespace bitlody::ui {

namespace {

constexpr std::size_t kMaxSteps = 300;

enum class CharClass { space, word, cjk, punctuation };

CharClass classOf(char32_t c) noexcept {
    if (c == U' ' || c == U'\t' || c == U'\n' || c == 0xA0 || c == 0x3000) return CharClass::space;
    if (c < 0x80) return (c >= U'0' && c <= U'9') || (c >= U'A' && c <= U'Z') || (c >= U'a' && c <= U'z') || c == U'_' ? CharClass::word : CharClass::punctuation;
    const bool mark = (c > 0xA0 && c < 0xC0 && c != 0xAA && c != 0xB5 && c != 0xBA) || (c >= 0x2010 && c < 0x2070) || (c >= 0x3001 && c < 0x3040) ||
                      (c >= 0xFF00 && c < 0xFF10) || (c >= 0xFF1A && c < 0xFF21) || (c >= 0xFF3B && c < 0xFF41) || (c >= 0xFF5B && c < 0xFF66);
    return mark ? CharClass::punctuation : isCjk(c) ? CharClass::cjk : CharClass::word;
}

// Drawn together with the character before it.
bool extendsPrevious(char32_t c) noexcept {
    return (c >= 0x300 && c < 0x370) || (c >= 0x1AB0 && c < 0x1B00) || (c >= 0x1DC0 && c < 0x1E00) || (c >= 0x20D0 && c < 0x2100) || (c >= 0xFE20 && c < 0xFE30) ||
           (c >= 0xFE00 && c < 0xFE10) || (c >= 0xE0100 && c < 0xE01F0) || (c >= 0x1F3FB && c <= 0x1F3FF) || c == 0x200D;
}

bool isRegionalIndicator(char32_t c) noexcept { return c >= 0x1F1E6 && c <= 0x1F1FF; }

}  // namespace

bool isCjk(char32_t c) noexcept { return (c >= 0x2E80 && c < 0xFB00) || (c >= 0xFE30 && c < 0xFE50) || (c >= 0xFF00 && c < 0xFFF0) || (c >= 0x20000 && c < 0x40000); }

std::u32string toUtf32(std::string_view utf8) {
    std::u32string out;
    out.reserve(utf8.size());
    for (std::size_t i = 0; i < utf8.size();) out.push_back(static_cast<char32_t>(gfx::nextCodepoint(utf8, i)));
    return out;
}

std::string toUtf8(std::u32string_view text) {
    std::string out;
    out.reserve(text.size());
    const auto put = [&out](unsigned v) { out.push_back(static_cast<char>(static_cast<unsigned char>(v))); };
    for (const char32_t ch : text) {
        const auto c = static_cast<unsigned>(ch);
        if (c < 0x80) {
            put(c);
        } else if (c < 0x800) {
            put(0xC0 | (c >> 6));
            put(0x80 | (c & 0x3F));
        } else if (c < 0x10000) {
            put(0xE0 | (c >> 12));
            put(0x80 | ((c >> 6) & 0x3F));
            put(0x80 | (c & 0x3F));
        } else {
            put(0xF0 | (c >> 18));
            put(0x80 | ((c >> 12) & 0x3F));
            put(0x80 | ((c >> 6) & 0x3F));
            put(0x80 | (c & 0x3F));
        }
    }
    return out;
}

std::u32string_view EditBuffer::slice(int from, int to) const noexcept {
    from = std::clamp(from, 0, size());
    to = std::clamp(to, from, size());
    return std::u32string_view(text_).substr(static_cast<std::size_t>(from), static_cast<std::size_t>(to - from));
}

void EditBuffer::reset(std::u32string text) {
    text_ = std::move(text);
    caret_ = anchor_ = size();
    steps_.clear();
    done_ = 0;
    composing_ = false;
    sealed_ = true;
}

void EditBuffer::select(int anchor, int caret) noexcept {
    anchor_ = std::clamp(anchor, 0, size());
    caret_ = std::clamp(caret, 0, size());
    sealed_ = true;
}

// ------------------------------------------------------------------------------------- movement
int EditBuffer::next(int i) const noexcept {
    const int n = size();
    if (i >= n) return n;
    const auto at = [this](int k) { return text_[static_cast<std::size_t>(k)]; };
    if (isRegionalIndicator(at(i)) && i + 1 < n && isRegionalIndicator(at(i + 1))) return i + 2;       // a flag
    for (++i; i < n && (extendsPrevious(at(i)) || at(i - 1) == 0x200D);) ++i;
    return i;
}

int EditBuffer::previous(int i) const noexcept {
    i = std::min(i, size());
    if (i <= 0) return 0;
    const auto at = [this](int k) { return text_[static_cast<std::size_t>(k)]; };
    for (--i; i > 0 && (extendsPrevious(at(i)) || at(i - 1) == 0x200D);) --i;
    if (isRegionalIndicator(at(i))) {
        int first = i;
        while (first > 0 && isRegionalIndicator(at(first - 1))) --first;
        if ((i - first) % 2 == 1) --i;                                                               // flags are pairs, counted from the left
    }
    return i;
}

int EditBuffer::nextWordStart(int i) const noexcept {
    const int n = size();
    if (i >= n) return n;
    const auto cls = [this](int k) { return classOf(text_[static_cast<std::size_t>(k)]); };
    if (const auto c = cls(i); c != CharClass::space)
        while (i < n && cls(i) == c) ++i;
    while (i < n && cls(i) == CharClass::space) ++i;
    return i;
}

int EditBuffer::nextWordEnd(int i) const noexcept {
    const int n = size();
    const auto cls = [this](int k) { return classOf(text_[static_cast<std::size_t>(k)]); };
    while (i < n && cls(i) == CharClass::space) ++i;
    if (i >= n) return n;
    const auto c = cls(i);
    while (i < n && cls(i) == c) ++i;
    return i;
}

int EditBuffer::previousWord(int i) const noexcept {
    i = std::min(i, size());
    const auto before = [this](int k) { return classOf(text_[static_cast<std::size_t>(k - 1)]); };
    while (i > 0 && before(i) == CharClass::space) --i;
    if (i <= 0) return 0;
    const auto c = before(i);
    while (i > 0 && before(i) == c) --i;
    return i;
}

std::pair<int, int> EditBuffer::wordAt(int i) const noexcept {
    if (text_.empty()) return {0, 0};
    i = std::clamp(i, 0, size() - 1);
    const auto cls = [this](int k) { return classOf(text_[static_cast<std::size_t>(k)]); };
    const auto c = cls(i);
    const auto same = [&](int k) { return cls(k) == c && (text_[static_cast<std::size_t>(k)] == U'\n') == (text_[static_cast<std::size_t>(i)] == U'\n'); };
    int from = i, to = i + 1;
    while (from > 0 && same(from - 1)) --from;
    while (to < size() && same(to)) ++to;
    return {from, to};
}

int EditBuffer::lineStart(int i) const noexcept {
    i = std::clamp(i, 0, size());
    while (i > 0 && text_[static_cast<std::size_t>(i - 1)] != U'\n') --i;
    return i;
}

int EditBuffer::lineEnd(int i) const noexcept {
    i = std::clamp(i, 0, size());
    while (i < size() && text_[static_cast<std::size_t>(i)] != U'\n') ++i;
    return i;
}

// -------------------------------------------------------------------------------------- changes
bool EditBuffer::joins(int from, int to, std::u32string_view with, Kind kind) const noexcept {
    if (done_ == 0) return false;
    const Step& last = steps_[static_cast<std::size_t>(done_ - 1)];
    const int end = last.at + static_cast<int>(last.inserted.size());
    if (composing_) return from >= last.at && to <= end;
    if (sealed_ || kind != last.kind) return false;
    if (kind == Kind::erasing) return with.empty() && last.inserted.empty() && (to == last.at || from == last.at);
    if (kind != Kind::typing || from != end || to != end || with.empty() || last.inserted.empty()) return false;
    // A new word is a new step.
    const auto ends = [](char32_t c) { const auto k = classOf(c); return k == CharClass::space || k == CharClass::punctuation; };
    return !ends(last.inserted.back()) || ends(with.front());
}

void EditBuffer::replace(int from, int to, std::u32string_view with, Kind kind) {
    from = std::clamp(from, 0, size());
    to = std::clamp(to, from, size());
    if (from == to && with.empty()) return;
    const std::u32string gone(slice(from, to)), added(with);       // copies: `with` may point into the text
    const bool join = joins(from, to, added, kind);
    steps_.resize(static_cast<std::size_t>(done_));                // whatever was undone is gone for good now
    if (join) {
        Step& last = steps_.back();
        if (!composing_ && kind == Kind::erasing) {
            last.removed = to == last.at ? gone + last.removed : last.removed + gone;
            last.at = from;
        } else {
            last.inserted.replace(static_cast<std::size_t>(from - last.at), gone.size(), added);
        }
    } else {
        steps_.push_back({from, gone, added, anchor_, caret_, kind});
        if (steps_.size() > kMaxSteps) steps_.erase(steps_.begin());
        done_ = static_cast<int>(steps_.size());
    }
    text_.replace(static_cast<std::size_t>(from), gone.size(), added);
    caret_ = anchor_ = from + static_cast<int>(added.size());
    sealed_ = false;
}

void EditBuffer::closeComposition() {
    if (!composing_) return;
    composing_ = false;
    // Cancelled: nothing changed in the end.
    if (done_ > 0 && steps_[static_cast<std::size_t>(done_ - 1)].removed == steps_[static_cast<std::size_t>(done_ - 1)].inserted) {
        steps_.pop_back();
        --done_;
        sealed_ = true;
    }
}

bool EditBuffer::undo() {
    if (!canUndo()) return false;
    const Step& s = steps_[static_cast<std::size_t>(--done_)];
    text_.replace(static_cast<std::size_t>(s.at), s.inserted.size(), s.removed);
    select(s.anchor, s.caret);
    return true;
}

bool EditBuffer::redo() {
    if (!canRedo()) return false;
    const Step& s = steps_[static_cast<std::size_t>(done_++)];
    text_.replace(static_cast<std::size_t>(s.at), s.removed.size(), s.inserted);
    const int end = s.at + static_cast<int>(s.inserted.size());
    select(end, end);
    return true;
}

}  // namespace bitlody::ui
