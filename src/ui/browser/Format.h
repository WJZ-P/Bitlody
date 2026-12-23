#pragma once
// How the browser writes lengths and numbers.
#include "ui/UiContext.h"

#include <cmath>
#include <cstddef>
#include <cstdio>
#include <string>

namespace bitlody::ui::browser {

inline std::string fixed(double value, int decimals) {
    char text[48];
    std::snprintf(text, sizeof(text), "%.*f", decimals, value);
    return text;
}

// "0.42 s", "12.5 s", "3:07"
inline std::string durationText(const UiContext& ui, double seconds) {
    if (seconds >= 59.95) {
        const auto whole = static_cast<long long>(std::llround(seconds));
        const auto rest = std::to_string(whole % 60);
        return std::to_string(whole / 60) + (rest.size() < 2 ? ":0" : ":") + rest;
    }
    return fixed(seconds, seconds < 9.995 ? 2 : 1) + ui.tr(" s", " 秒");
}

// 1234567 -> "1,234,567"
inline std::string grouped(std::size_t number) {
    std::string digits = std::to_string(number);
    for (std::size_t at = digits.size(); at > 3;) digits.insert(at -= 3, ",");
    return digits;
}

inline std::string counted(const UiContext& ui, std::size_t n, const char* one, const char* many, const char* zh) { return grouped(n) + " " + (ui.chinese ? zh : n == 1 ? one : many); }

// "174 BPM", with one decimal when it has one
inline std::string tempoText(double bpm) { return fixed(bpm, std::abs(bpm - std::round(bpm)) < 0.05 ? 0 : 1) + " BPM"; }

}  // namespace bitlody::ui::browser
