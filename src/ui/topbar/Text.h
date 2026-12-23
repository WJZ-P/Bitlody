#pragma once
// The numbers of the top bar as text, and back from what people type. Pure functions without views.
//
// What changes with every frame is written into a ShortText, which allocates nothing. Nothing here depends
// on the locale, because plug-ins may change it.
#include "core/Model.h"
#include "core/TempoMap.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace bitlody::ui::topbar {

class ShortText {
public:
    ShortText() = default;
    ShortText(std::string_view text) { add(text); }
    ShortText(const char* text) { add(std::string_view(text)); }

    ShortText& add(std::string_view text) noexcept;                      // what does not fit any more is left out
    ShortText& number(std::int64_t value, int digits = 1) noexcept;      // with zeros in front up to so many digits
    ShortText& decimal(double value, int decimals) noexcept;             // 3.14159, 2 -> "3.14"
    std::string_view view() const noexcept { return {chars_.data(), length_}; }
    bool empty() const noexcept { return length_ == 0; }
    friend bool operator==(const ShortText& a, const ShortText& b) noexcept { return a.view() == b.view(); }

private:
    std::array<char, 48> chars_{};
    std::size_t length_ = 0;
};

// "0:15.7". Cuts off instead of rounding, like a clock.
ShortText clockText(double seconds, int decimals = 1) noexcept;
// "-2.8", "-inf" below -90 dB
ShortText levelText(double db) noexcept;

// ---- Typed values. Nothing when the text makes no sense. "+=3" and "-=3" change what is there now.
std::optional<double> readTempo(std::string_view text, double now);                        // "128", "128,5", "x2", "/2"; limited to 10..999
std::optional<Tick> readBars(const TempoMap& map, std::string_view text, Tick now);        // "17", "17.3", "17.3.2", "+=4"; "1:23.5" is a time
std::optional<Tick> readClock(const TempoMap& map, std::string_view text, Tick now);       // "83.5", "1:23.5", "+=10"
std::optional<Meter> readMeter(std::string_view text, const Meter& now);                   // "7/8", "7 8", "3"; the position is that of `now`
std::optional<Key> readKey(std::string_view text);                                         // "Am", "F# dorian", "Bb", "A 小调"

// ---- Keys
bool usesFlats(const Key& key) noexcept;         // F major has a Bb and no A#
std::string rootName(const Key& key);            // "F#", "Bb"
std::string keyName(const Key& key);             // the same with an "m" for minor: "Am"

}  // namespace bitlody::ui::topbar
