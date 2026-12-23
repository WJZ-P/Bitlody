#pragma once
// A quick test before the exact search: which letters and digits a text has. A name without all the letters of what was
// typed cannot fit, and most names can be passed over that way.
#include <cstdint>
#include <string_view>

namespace bitlody::ui::browser {

inline constexpr std::uint64_t kAllLetters = ~std::uint64_t{0};

// Texts with characters beyond ASCII pass every test: they can also be found by pinyin.
inline std::uint64_t lettersOf(std::string_view text) noexcept {
    std::uint64_t bits = 0;
    for (const char ch : text) {
        const auto c = static_cast<unsigned char>(ch);
        if (c >= 128) return kAllLetters;
        if (c >= 'a' && c <= 'z') bits |= std::uint64_t{1} << (c - 'a');
        else if (c >= 'A' && c <= 'Z') bits |= std::uint64_t{1} << (c - 'A');
        else if (c >= '0' && c <= '9') bits |= std::uint64_t{1} << (26 + c - '0');
    }
    return bits;
}

// The same for something that was typed: characters beyond ASCII say nothing here.
inline std::uint64_t lettersNeeded(std::string_view typed) noexcept {
    const auto bits = lettersOf(typed);
    return bits == kAllLetters ? 0 : bits;
}

}  // namespace bitlody::ui::browser
