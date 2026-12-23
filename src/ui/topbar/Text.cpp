#include "ui/topbar/Text.h"

#include "core/Music.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <system_error>
#include <vector>

namespace bitlody::ui::topbar {

namespace {

constexpr double kSlowest = 10.0, kFastest = 999.0;

bool isSpace(char c) noexcept { return c == ' ' || c == '\t'; }

std::string_view trimmed(std::string_view text) noexcept {
    while (!text.empty() && isSpace(text.front())) text.remove_prefix(1);
    while (!text.empty() && isSpace(text.back())) text.remove_suffix(1);
    return text;
}

std::string lowerCase(std::string_view text) {
    std::string out(text);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return out;
}

bool dropEnd(std::string_view& text, std::string_view end) noexcept {
    if (text.size() < end.size() || text.substr(text.size() - end.size()) != end) return false;
    text.remove_suffix(end.size());
    text = trimmed(text);
    return true;
}

// The whole text as a number, with a comma or a dot. No signs, no exponents.
std::optional<double> plainNumber(std::string_view text) noexcept {
    text = trimmed(text);
    double value = 0.0, unit = 1.0;
    int digits = 0;
    bool behindDot = false;
    for (const char c : text) {
        if (c >= '0' && c <= '9') {
            if (++digits > 12) return {};
            value = value * 10.0 + (c - '0');
            if (behindDot) unit *= 10.0;
        } else if ((c == '.' || c == ',') && !behindDot) {
            behindDot = true;
        } else {
            return {};
        }
    }
    if (digits == 0) return {};
    return value / unit;
}

// "+=3" and "-=3", also without the equals sign: neither positions nor tempos can be negative.
std::optional<double> takeSign(std::string_view& text) noexcept {
    if (text.empty() || (text.front() != '+' && text.front() != '-')) return {};
    const double sign = text.front() == '-' ? -1.0 : 1.0;
    text.remove_prefix(1);
    if (!text.empty() && text.front() == '=') text.remove_prefix(1);
    text = trimmed(text);
    return sign;
}

// "1:23.5", "1:02:03" or "83.5" in seconds.
std::optional<double> plainClock(std::string_view text) noexcept {
    double seconds = 0.0;
    for (int part = 0; part < 3; ++part) {
        const auto colon = text.find(':');
        const auto value = plainNumber(text.substr(0, colon));
        if (!value) return {};
        seconds = seconds * 60.0 + *value;
        if (colon == std::string_view::npos) return seconds;
        text.remove_prefix(colon + 1);
    }
    return {};
}

Tick tickAt(const TempoMap& map, double seconds) { return std::max<Tick>(0, static_cast<Tick>(std::llround(map.secondsToTicks(std::max(0.0, seconds))))); }

// Which semitone above the root is the tonic of the major key with the same notes; -1 when the scale is no
// church mode.
int relativeMajor(const std::vector<int>& steps) noexcept {
    static constexpr std::array<int, 7> major{0, 2, 4, 5, 7, 9, 11};
    if (steps.size() != major.size()) return -1;
    for (int shift = 0; shift < 12; ++shift)
        if (std::all_of(steps.begin(), steps.end(), [&](int s) { return std::find(major.begin(), major.end(), (s - shift + 12) % 12) != major.end(); })) return shift;
    return -1;
}

}  // namespace

// ------------------------------------------------------------------------------------------- output
ShortText& ShortText::add(std::string_view text) noexcept {
    const std::size_t n = std::min(text.size(), chars_.size() - length_);
    std::copy_n(text.begin(), n, chars_.begin() + static_cast<std::ptrdiff_t>(length_));
    length_ += n;
    return *this;
}

ShortText& ShortText::number(std::int64_t value, int digits) noexcept {
    if (value < 0) {
        add("-");
        value = -value;
    }
    std::array<char, 24> buffer{};
    const auto end = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value).ptr;
    const auto n = static_cast<int>(end - buffer.data());
    for (int i = n; i < digits; ++i) add("0");
    return add({buffer.data(), static_cast<std::size_t>(n)});
}

ShortText& ShortText::decimal(double value, int decimals) noexcept {
    if (!std::isfinite(value) || std::abs(value) > 1.0e12) return add("?");
    std::int64_t unit = 1;
    for (int i = 0; i < decimals; ++i) unit *= 10;
    const std::int64_t all = std::llround(std::abs(value) * static_cast<double>(unit));
    if (value < 0.0 && all != 0) add("-");
    number(all / unit);
    return decimals > 0 ? add(".").number(all % unit, decimals) : *this;
}

ShortText clockText(double seconds, int decimals) noexcept {
    std::int64_t unit = 1;
    for (int i = 0; i < decimals; ++i) unit *= 10;
    // A little more than nothing: positions come from ticks, and 15.7 may arrive as 15.69999.
    const auto all = static_cast<std::int64_t>(std::floor(std::clamp(seconds, 0.0, 1.0e9) * static_cast<double>(unit) + 1.0e-3));
    ShortText text;
    text.number(all / unit / 60).add(":").number(all / unit % 60, 2);
    if (decimals > 0) text.add(".").number(all % unit, decimals);
    return text;
}

ShortText levelText(double db) noexcept {
    ShortText text;
    return db < -90.0 ? text.add("-inf") : text.decimal(db, 1);
}

// ------------------------------------------------------------------------------------------- typing
std::optional<double> readTempo(std::string_view typed, double now) {
    const std::string lower = lowerCase(trimmed(typed));
    std::string_view text = lower;
    dropEnd(text, "bpm");
    if (text.empty()) return {};
    std::optional<double> bpm;
    if (text.front() == 'x' || text.front() == '*') {
        if (const auto factor = plainNumber(text.substr(1))) bpm = now * *factor;
    } else if (text.front() == '/') {
        if (const auto divisor = plainNumber(text.substr(1)); divisor && *divisor > 0.0) bpm = now / *divisor;
    } else if (const auto sign = takeSign(text)) {
        if (const auto by = plainNumber(text)) bpm = now + *sign * *by;
    } else {
        bpm = plainNumber(text);
    }
    if (!bpm || *bpm <= 0.0) return {};
    return std::clamp(*bpm, kSlowest, kFastest);
}

std::optional<Tick> readBars(const TempoMap& map, std::string_view typed, Tick now) {
    std::string_view text = trimmed(typed);
    if (text.find(':') != std::string_view::npos) return readClock(map, text, now);
    if (const auto sign = takeSign(text)) {
        const auto bars = plainNumber(text);
        if (!bars) return {};
        const double at = static_cast<double>(now) + *sign * *bars * static_cast<double>(map.barLengthAt(now));
        return std::max<Tick>(0, static_cast<Tick>(std::llround(at)));
    }
    // Spaces and commas are easier to reach than dots on some keyboards.
    std::string dotted(text);
    std::replace_if(dotted.begin(), dotted.end(), [](char c) { return c == ',' || c == ' '; }, '.');
    return map.parse(dotted);
}

std::optional<Tick> readClock(const TempoMap& map, std::string_view typed, Tick now) {
    std::string_view text = trimmed(typed);
    const auto sign = takeSign(text);
    const auto seconds = plainClock(text);
    if (!seconds) return {};
    return tickAt(map, sign ? map.ticksToSeconds(static_cast<double>(now)) + *sign * *seconds : *seconds);
}

std::optional<Meter> readMeter(std::string_view typed, const Meter& now) {
    const std::string_view text = trimmed(typed);
    const auto split = text.find_first_of("/ :");
    const auto num = plainNumber(text.substr(0, split));
    const auto den = split == std::string_view::npos ? std::optional<double>(now.den) : plainNumber(text.substr(split + 1));
    if (!num || !den || *num != std::floor(*num) || *num < 1.0 || *num > 32.0) return {};
    for (const int possible : {1, 2, 4, 8, 16, 32})
        if (*den == possible) return Meter{now.pos, static_cast<int>(*num), possible};
    return {};
}

std::optional<Key> readKey(std::string_view typed) {
    const std::string_view text = trimmed(typed);
    // "Bb" before "B": two characters first.
    for (const std::size_t n : {std::size_t{2}, std::size_t{1}}) {
        if (text.size() < n) continue;
        const auto root = parsePitchClass(text.substr(0, n));
        if (!root) continue;
        const std::string_view rest = trimmed(text.substr(n));
        if (rest.empty()) return Key{*root, "major"};
        if (rest == "m" || rest == "小调") return Key{*root, "minor"};
        if (const auto* scale = findScale(rest)) return Key{*root, scale->id};
        const std::string lower = lowerCase(rest);
        for (const auto& s : allScales())
            if (lower == lowerCase(s.name) || rest == s.nameZh) return Key{*root, s.id};
    }
    return {};
}

// ------------------------------------------------------------------------------------------- keys
bool usesFlats(const Key& key) noexcept {
    const auto* scale = findScale(key.scale);
    int shift = 0;
    if (scale != nullptr) {
        shift = relativeMajor(scale->steps);
        const bool minorThird = std::find(scale->steps.begin(), scale->steps.end(), 3) != scale->steps.end() && std::find(scale->steps.begin(), scale->steps.end(), 4) == scale->steps.end();
        if (shift < 0) shift = minorThird ? 3 : 0;
    }
    const int tonic = ((key.root + shift) % 12 + 12) % 12;
    return tonic == 5 || tonic == 10 || tonic == 3 || tonic == 8 || tonic == 1;
}

std::string rootName(const Key& key) { return pitchClassName(key.root, usesFlats(key)); }
std::string keyName(const Key& key) { return rootName(key) + (key.scale == "minor" ? "m" : ""); }

}  // namespace bitlody::ui::topbar
