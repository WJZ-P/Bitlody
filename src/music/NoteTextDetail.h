#pragma once
// Shared by reading, writing and applying note texts: grids, loudness levels and the rounding of played notes.
#include "music/NoteText.h"

#include <algorithm>
#include <vector>

namespace bitlody::music::detail {

struct Grid {
    const char* name;
    Tick step;
};
inline constexpr Grid kGrids[] = {{"1", 3840}, {"2", 1920}, {"4", 960}, {"8", 480}, {"16", 240}, {"32", 120}, {"64", 60},
                                  {"2t", 1280}, {"4t", 640}, {"8t", 320}, {"16t", 160}, {"32t", 80}};

// A level of the notation, and the velocities that are written as it when a text is rounded.
struct Level {
    int velocity, low, high;
};
inline constexpr Level kAccentLevel{118, 110, 127}, kHitLevel{100, 92, 109}, kSoftLevel{64, 57, 71}, kGhostLevel{48, 42, 54};

constexpr Level digitLevel(int digit) noexcept { return {14 * digit, 14 * digit - 7, 14 * digit + 7}; }

// Rounded texts write velocities in fives.
constexpr int inFives(int velocity) noexcept { return velocity < 3 ? velocity : (velocity + 2) / 5 * 5; }
constexpr Level numberLevel(int velocity) noexcept { return velocity % 5 == 0 ? Level{velocity, velocity - 2, velocity + 2} : Level{velocity, velocity, velocity}; }

// A note without a level has roughly the usual velocity of its line, and the notes of a chord with a single level are
// not all equally loud.
constexpr Level usualLevel(int velocity) noexcept { return {velocity, velocity - 12, velocity + 12}; }
constexpr Level sharedLevel(const Level& level) noexcept { return {level.velocity, std::min(level.low, level.velocity - 12), std::max(level.high, level.velocity + 12)}; }

constexpr bool covers(const Level& level, int velocity) noexcept { return velocity >= level.low && velocity <= level.high; }

inline constexpr int kUsualVelocity = 100;
inline constexpr Tick kDrumLength = kTicks16th;                     // of a hit, unless the grid is finer or the text says otherwise

// The notes as a musician would write them down, in the same order. Notes struck together begin together; starts move to
// the nearest sixteenth, triplet or 32nd of their bar, or to a twentieth of a beat if none is near; ends go to the next
// note if it is near.
std::vector<Note> rounded(const std::vector<Note>& notes, const NotePlace& place);

}  // namespace bitlody::music::detail
