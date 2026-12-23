#pragma once
// Finding things by typing a part of their name, forgiving about what is left out: "qntz" finds
// "Quantize", "wav exp" finds "Export WAV". Chinese texts are also found by their pinyin, in full or just
// the initials: "tianjia" and "tjgd" both find 添加轨道. Texts in Simplified characters are found by what they are in
// Traditional ones as well: "新增音軌".
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace bitlody::ui {

// What somebody typed, in lower case and split at the spaces. Every term has to be found.
std::vector<std::u32string> searchTerms(std::string_view typed);
// What follows the first `count` of these terms, as it was typed: ("Key A minor", 1) -> "A minor".
std::string textAfterTerms(std::string_view typed, std::size_t count);

// A text prepared for searching.
class SearchText {
public:
    SearchText() = default;
    explicit SearchText(std::string_view utf8);

    // How well a term fits, about 5 (far-fetched) to 12 (this is it); 0: not at all. `used` gets one entry for each
    // character of the text and is set to true for those that the term stands for. When only the Traditional form of
    // the text fits, they are the characters of that form, which is the one on the screen.
    float match(std::u32string_view term, std::vector<bool>* used = nullptr) const;

    // True when the text or one of its words begins with what was typed (spaces included).
    bool beginsWith(std::u32string_view typed) const;

private:
    struct Unit {
        char32_t ch = 0;            // lower case
        bool start = false;         // begins a word; every Chinese character does
        int word = 0;
    };
    float matchUnits(std::u32string_view term, std::vector<bool>* used) const;
    bool unitsBeginWith(std::u32string_view typed) const;
    template <class Visit>
    void forEachReading(const Unit& unit, std::u32string_view rest, Visit&& visit) const;
    std::vector<Unit> units_;
    std::string chinese_;           // the text itself when it may have a Traditional form
};

// For choosing an item of a menu by typing.
bool beginsWithTyped(std::string_view text, std::string_view typed);

}  // namespace bitlody::ui
