#pragma once
// How Chinese characters are read, without tones: for finding things by typing letters. Knows the 3,800
// characters of everyday writing. "ü" is written "v", as on a keyboard.
#include <array>
#include <cstdint>
#include <string_view>

namespace bitlody::ui {

struct PinyinReadings {
    std::array<std::string_view, 3> syllables{};     // some characters have several: 乐 is "le" and "yue"
    int count = 0;
};
const PinyinReadings& pinyinOf(std::uint32_t codepoint);     // count 0 when unknown

}  // namespace bitlody::ui
