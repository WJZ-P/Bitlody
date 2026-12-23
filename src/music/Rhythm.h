#pragma once
// Bars, pulses and accents of a meter, Euclidean rhythms, and beats written as text. Everything that places notes
// asks here, so 3/4, 6/8 and 7/8 work wherever 4/4 does.
#include "core/Model.h"

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace bitlody::music {

Tick barTicks(const Meter& meter) noexcept;                         // 4/4 -> 3840, 6/8 -> 2880

// Where the foot taps, as ticks from the bar line: every quarter note in 4/4; every three eighths in 6/8, 9/8 and
// 12/8; twos and a closing three in 5/8 and 7/8.
std::vector<Tick> barPulses(const Meter& meter);

// How heavy a position in the bar is: 1 on the bar line, 0.9 in the middle of the bar, 0.85 on the other pulses,
// 0.7 on the eighths between them, 0.55 on sixteenths and 0.5 on anything finer.
double metricWeight(Tick inBar, const Meter& meter);

// Divides a bar among its parts and returns where each of them begins. Parts of length 0 share what the others leave:
// equally if that falls on sixteenths, otherwise in whole beats if there are enough (three in 4/4 get 2 + 1 + 1).
// Empty when the parts do not fill the bar exactly or leave no room for one of them.
std::vector<Tick> shareBar(Tick bar, const std::vector<Tick>& lengths);

// Spreads hits over a number of steps as evenly as possible: 3 over 8 is x--x--x-. The rotation starts the pattern
// that many steps further on.
std::vector<bool> euclid(int hits, int steps, int rotation = 0);

// Takes a decimal number such as "1.5" from the front of the text, in millionths: 1500000. Leaves the text alone when
// there is no number, or one beyond a million.
inline constexpr std::int64_t kMillion = 1'000'000;
std::optional<std::int64_t> takeDecimal(std::string_view& text) noexcept;

// The same for a number of beats, exact to the tick for everything edit::beatsText() writes.
std::optional<Tick> takeBeats(std::string_view& text) noexcept;

}  // namespace bitlody::music
