#include "ui/overlay/Search.h"

#include "gfx/Text.h"
#include "gfx/Words.h"
#include "ui/overlay/Pinyin.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <cstddef>
#include <limits>
#include <utility>

namespace bitlody::ui {

namespace {

constexpr std::size_t kLongestText = 96, kLongestTerm = 40;     // more than that is not a name
constexpr float kFarFetched = 4.5f;                             // less than this for each character does not count as found
constexpr float kWordStart = 10.0f, kNextCharacter = 9.0f, kSameWord = 3.0f, kAnywhere = 1.0f;

char32_t lower(char32_t c) {
    if (c < 128) return c >= 'A' && c <= 'Z' ? c + 32 : c;
    return static_cast<char32_t>(juce::CharacterFunctions::toLowerCase(static_cast<juce::juce_wchar>(c)));
}

bool isSpace(char32_t c) { return c <= ' ' || c == 0x3000; }
bool isDigit(char32_t c) { return c >= '0' && c <= '9'; }
bool isUpper(char32_t c) { return c >= 'A' && c <= 'Z'; }
bool isChinese(char32_t c) { return c >= 0x3400 && c <= 0x9fff; }
bool isPartOfWord(char32_t c) { return isDigit(c) || (c < 128 ? (c >= 'a' && c <= 'z') || isUpper(c) : juce::CharacterFunctions::isLetter(static_cast<juce::juce_wchar>(c))); }

std::u32string decode(std::string_view utf8) {
    std::u32string out;
    for (std::size_t i = 0; i < utf8.size();) out.push_back(static_cast<char32_t>(gfx::nextCodepoint(utf8, i)));
    return out;
}

}  // namespace

std::vector<std::u32string> searchTerms(std::string_view typed) {
    std::vector<std::u32string> out;
    std::u32string term;
    const auto finish = [&] {
        if (!term.empty()) out.push_back(term.substr(0, kLongestTerm));
        term.clear();
    };
    for (const char32_t c : decode(typed)) {
        if (isSpace(c)) finish();
        else term.push_back(lower(c));
    }
    finish();
    return out;
}

std::string textAfterTerms(std::string_view typed, std::size_t count) {
    bool inside = false;
    for (std::size_t i = 0; i < typed.size();) {
        const std::size_t start = i;
        const bool space = isSpace(static_cast<char32_t>(gfx::nextCodepoint(typed, i)));
        if (!space && !inside && count-- == 0) {
            std::string rest(typed.substr(start));
            while (!rest.empty() && static_cast<unsigned char>(rest.back()) <= ' ') rest.pop_back();
            return rest;
        }
        inside = !space;
    }
    return {};
}

SearchText::SearchText(std::string_view utf8) {
    char32_t before = ' ';
    int word = 0;
    for (const char32_t c : decode(utf8)) {
        if (units_.size() == kLongestText) break;
        const bool in = isPartOfWord(c);
        const bool start = isChinese(c) || (in && (!isPartOfWord(before) || isChinese(before) || (isUpper(c) && !isUpper(before)) || isDigit(c) != isDigit(before)));
        if (start || !in) ++word;
        units_.push_back({lower(c), start, word});
        before = c;
        if (isChinese(c) && chinese_.empty()) chinese_ = utf8;
    }
}

float SearchText::match(std::u32string_view term, std::vector<bool>* used) const {
    const float found = matchUnits(term, used);
    if (found > 0.0f || chinese_.empty() || std::none_of(term.begin(), term.end(), isChinese)) return found;
    std::vector<bool> marks;
    const float other = SearchText(gfx::WordTable::traditional().convert(chinese_)).matchUnits(term, used ? &marks : nullptr);
    if (used && other > 0.0f) *used = std::move(marks);
    return other;
}

bool SearchText::beginsWith(std::u32string_view typed) const {
    if (unitsBeginWith(typed)) return true;
    return !chinese_.empty() && std::any_of(typed.begin(), typed.end(), isChinese) && SearchText(gfx::WordTable::traditional().convert(chinese_)).unitsBeginWith(typed);
}

// Calls visit(n, penalty) for every way in which this character can stand for the next n characters of a term.
template <class Visit>
void SearchText::forEachReading(const Unit& unit, std::u32string_view rest, Visit&& visit) const {
    if (rest.empty()) return;
    if (unit.ch == rest[0]) visit(std::size_t{1}, 0.0f);
    if (!isChinese(unit.ch)) return;
    const PinyinReadings& readings = pinyinOf(unit.ch);
    for (int i = 0; i < readings.count; ++i) {
        const std::string_view syllable = readings.syllables[static_cast<std::size_t>(i)];
        for (std::size_t n = 0; n < syllable.size() && n < rest.size() && static_cast<char32_t>(syllable[n]) == rest[n]; ++n) visit(n + 1, 0.5f);
    }
}

float SearchText::matchUnits(std::u32string_view term, std::vector<bool>* used) const {
    const std::size_t n = term.size(), m = units_.size();
    if (used) used->assign(m, false);
    if (n == 0 || m == 0 || n > kLongestTerm) return 0.0f;

    // best[i * m + j]: highest score when the first i + 1 characters of the term are found and the last of them in unit j.
    struct Cell { float score = -1.0f; std::int32_t from = -1; };
    std::vector<Cell> best(n * m);
    const auto reach = [&](std::size_t i, std::size_t j, float score, std::int32_t from) {
        if (Cell& c = best[i * m + j]; score > c.score) c = {score, from};
    };
    for (std::size_t j = 0; j < m; ++j)
        forEachReading(units_[j], term, [&](std::size_t length, float penalty) {
            const float first = (units_[j].start ? kWordStart : kAnywhere) + (j == 0 ? 2.0f : 0.0f);
            reach(length - 1, j, first + static_cast<float>(length - 1) * kNextCharacter - penalty, -1);
        });
    for (std::size_t i = 0; i + 1 < n; ++i)
        for (std::size_t j = 0; j < m; ++j) {
            const Cell here = best[i * m + j];
            if (here.score < 0) continue;
            for (std::size_t k = j + 1; k < m; ++k)
                forEachReading(units_[k], term.substr(i + 1), [&](std::size_t length, float penalty) {
                    const float first = units_[k].start ? kWordStart : k == j + 1 ? kNextCharacter : units_[k].word == units_[j].word ? kSameWord : kAnywhere;
                    reach(i + length, k, here.score + first + static_cast<float>(length - 1) * kNextCharacter - penalty, static_cast<std::int32_t>(i * m + j));
                });
        }

    std::int32_t at = -1;
    float score = 0.0f;
    for (std::size_t j = 0; j < m; ++j)
        if (const float s = best[(n - 1) * m + j].score; s > score) {
            score = s;
            at = static_cast<std::int32_t>((n - 1) * m + j);
        }
    const float each = score / static_cast<float>(n);
    if (at < 0 || each < kFarFetched) return 0.0f;
    std::size_t covered = 0;
    for (; at >= 0; at = best[static_cast<std::size_t>(at)].from) {
        ++covered;
        if (used) (*used)[static_cast<std::size_t>(at) % m] = true;
    }
    return each * (0.8f + 0.2f * static_cast<float>(covered) / static_cast<float>(m));     // of two equal matches the shorter text is meant
}

bool SearchText::unitsBeginWith(std::u32string_view typed) const {
    if (typed.empty() || typed.size() > kLongestTerm) return false;
    // reached[i]: the first i characters stand for everything from the word's start up to the unit being looked at.
    for (std::size_t from = 0; from < units_.size(); ++from) {
        if (from > 0 && !units_[from].start) continue;
        std::vector<bool> reached(typed.size() + 1, false);
        reached[0] = true;
        for (std::size_t j = from; j < units_.size(); ++j) {
            std::vector<bool> next(typed.size() + 1, false);
            bool any = false;
            for (std::size_t i = 0; i < typed.size(); ++i)
                if (reached[i])
                    forEachReading(units_[j], typed.substr(i), [&](std::size_t length, float) { next[i + length] = any = true; });
            if (next.back()) return true;
            if (!any) break;
            reached.swap(next);
        }
    }
    return false;
}

bool beginsWithTyped(std::string_view text, std::string_view typed) {
    std::u32string wanted;
    for (const char32_t c : decode(typed)) wanted.push_back(lower(c));
    return SearchText(text).beginsWith(wanted);
}

}  // namespace bitlody::ui
