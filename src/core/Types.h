#pragma once
// Basic vocabulary of Bitlody: musical time, strongly typed ids and small helpers.
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace bitlody {

// ---------------------------------------------------------------------------------------------
// Musical time. Positions and lengths in the song are integer ticks; the public API speaks beats
// (quarter notes, may be fractional). 960 ticks per beat divides evenly by 2,3,4,5,6,8,12,16,24,32,64.
// ---------------------------------------------------------------------------------------------
using Tick = std::int64_t;
inline constexpr Tick kTicksPerBeat = 960;
inline constexpr Tick kTicks16th = kTicksPerBeat / 4;

inline Tick beatsToTicks(double beats) noexcept { return static_cast<Tick>(std::llround(beats * static_cast<double>(kTicksPerBeat))); }
constexpr double ticksToBeats(Tick ticks) noexcept { return static_cast<double>(ticks) / static_cast<double>(kTicksPerBeat); }

// Floor division / modulo that also behave for negative numbers.
constexpr Tick floorDiv(Tick a, Tick b) noexcept { return a >= 0 ? a / b : -((-a + b - 1) / b); }
constexpr Tick floorMod(Tick a, Tick b) noexcept { return a - floorDiv(a, b) * b; }

inline Tick snapTick(Tick t, Tick grid) noexcept { return grid <= 1 ? t : floorDiv(t + grid / 2, grid) * grid; }
inline Tick snapTickDown(Tick t, Tick grid) noexcept { return grid <= 1 ? t : floorDiv(t, grid) * grid; }
inline Tick snapTickUp(Tick t, Tick grid) noexcept { return grid <= 1 ? t : -floorDiv(-t, grid) * grid; }

// ---------------------------------------------------------------------------------------------
// Ids. Every object in a project has an id that never changes and is never reused. In JSON and in
// the API an id is written with a one-letter prefix ("t3" track, "c12" clip, "n841" note...), so
// a mix-up is reported instead of silently editing the wrong object. Value 0 means "none".
// ---------------------------------------------------------------------------------------------
template <char Prefix>
struct Id {
    std::uint32_t value = 0;

    constexpr Id() = default;
    constexpr explicit Id(std::uint32_t v) noexcept : value(v) {}
    constexpr explicit operator bool() const noexcept { return value != 0; }
    friend constexpr bool operator==(Id a, Id b) noexcept { return a.value == b.value; }
    friend constexpr bool operator!=(Id a, Id b) noexcept { return a.value != b.value; }
    friend constexpr bool operator<(Id a, Id b) noexcept { return a.value < b.value; }

    static constexpr char prefix = Prefix;
    std::string str() const { return value == 0 ? std::string() : std::string(1, Prefix) + std::to_string(value); }

    static std::optional<Id> parse(std::string_view s) noexcept {
        if (s.size() < 2 || s[0] != Prefix) return std::nullopt;
        std::uint32_t v = 0;
        const auto r = std::from_chars(s.data() + 1, s.data() + s.size(), v);
        if (r.ec != std::errc() || r.ptr != s.data() + s.size() || v == 0) return std::nullopt;
        return Id(v);
    }
};

using TrackId = Id<'t'>;
using ClipId = Id<'c'>;
using NoteId = Id<'n'>;
using DeviceId = Id<'d'>;
using LaneId = Id<'a'>;     // automation lane
using MarkerId = Id<'m'>;
using MediaId = Id<'f'>;    // audio file used by the project

// ---------------------------------------------------------------------------------------------
// Levels
// ---------------------------------------------------------------------------------------------
inline constexpr double kSilenceDb = -96.0;   // at or below: treated as silence ("-inf")

inline double dbToGain(double db) noexcept { return db <= kSilenceDb ? 0.0 : std::pow(10.0, db / 20.0); }
inline double gainToDb(double g) noexcept { return g <= 0.0 ? kSilenceDb : std::max(kSilenceDb, 20.0 * std::log10(g)); }

}  // namespace bitlody

template <char P>
struct std::hash<bitlody::Id<P>> {
    std::size_t operator()(bitlody::Id<P> id) const noexcept { return std::hash<std::uint32_t>{}(id.value); }
};
