#pragma once
// Shared by the generators: repeatable random numbers and the final tidying of a note list.
#include "music/Generate.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <string_view>
#include <vector>

namespace bitlody::music::detail {

// The same numbers on every platform (splitmix64). Separate decisions use separate streams, so that changing one
// option does not reshuffle everything else.
class Dice {
public:
    explicit Dice(std::uint32_t seed, std::uint32_t stream = 0) noexcept : state_((std::uint64_t{seed} << 32) | stream) {}

    int below(int n) noexcept { return n <= 1 ? 0 : static_cast<int>(next() % static_cast<std::uint64_t>(n)); }
    double unit() noexcept { return static_cast<double>(next() >> 11) / 9007199254740992.0; }      // 0 <= x < 1
    bool chance(double probability) noexcept { return unit() < probability; }

private:
    std::uint64_t next() noexcept {
        std::uint64_t z = state_ += 0x9E3779B97F4A7C15u;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9u;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBu;
        return z ^ (z >> 31);
    }
    std::uint64_t state_;
};

// One of n ready-made figures: the first for seed 1, and always another one for the next seed.
inline std::size_t figure(std::uint32_t seed, std::size_t n) noexcept { return (static_cast<std::size_t>(seed) + n - 1) % n; }

inline Note makeNote(int pitch, double velocity, Tick start, Tick length) noexcept {
    Note n;
    n.pitch = static_cast<std::uint8_t>(std::clamp(pitch, 0, 127));
    n.velocity = static_cast<std::uint8_t>(std::clamp(std::lround(velocity), 1L, 127L));
    n.start = start;
    n.length = length;
    return n;
}

// The part of a step that sounds. `gate` 0 means the usual value of the style.
inline Tick gated(Tick step, double gate, double usual) noexcept {
    const double part = gate > 0.0 ? std::clamp(gate, 0.05, 1.0) : usual;
    return std::max<Tick>(1, std::llround(static_cast<double>(step) * part));
}

inline Tick stepTicks(double rate, double usual) noexcept {
    return beatsToTicks(rate > 0.0 ? std::clamp(rate, 1.0 / 32.0, 64.0) : usual);
}

// Sorts, cuts everything to [0, length), drops doubles and ends a note where the next one on its pitch begins.
void tidy(std::vector<Note>& notes, Tick length);

template <class Info>
std::optional<std::size_t> indexOf(const std::vector<Info>& styles, std::string_view id) noexcept {
    const auto it = std::find_if(styles.begin(), styles.end(), [&](const Info& s) { return id == s.id; });
    return it == styles.end() ? std::nullopt : std::optional<std::size_t>(static_cast<std::size_t>(it - styles.begin()));
}

// The part of a chord that lies in one bar. Figures start afresh with every slice.
struct Slice {
    std::size_t chord = 0;              // index in Progression::chords
    Tick start = 0, end = 0, bar = 0;   // bar: where the bar starts
};
std::vector<Slice> slices(const Progression& progression);          // without the silent chords

}  // namespace bitlody::music::detail
