#pragma once
// Song time in sample frames. Frame 0 is the start of the song. All events are placed on whole frames,
// so a loop always has the same length and every pass sounds the same.
#include "core/TempoMap.h"

#include <cmath>
#include <cstdint>

namespace bitlody::engine {

struct SongTime {
    SongTime(const Project& p, double rate) : map(p), sampleRate(rate) {}

    std::int64_t frameAt(double tick) const noexcept { return std::llround(map.ticksToSeconds(tick) * sampleRate); }
    double tickAt(std::int64_t frame) const noexcept { return map.secondsToTicks(static_cast<double>(frame) / sampleRate); }

    TempoMap map;
    double sampleRate;
};

// Project::swing makes every second 16th note late: 0 = straight, 2/3 = triplet feel, 1 = dotted (the
// late 16th sits at three quarters of the eighth). The time inside each eighth is bent rather than
// single notes being moved, so notes between the 16ths and note ends follow and nothing overlaps.
inline double swungTick(Tick tick, double swing) noexcept {
    if (swing <= 0.0) return static_cast<double>(tick);
    constexpr double half = static_cast<double>(kTicks16th);
    const Tick cell = floorDiv(tick, 2 * kTicks16th) * 2 * kTicks16th;
    const double x = static_cast<double>(tick - cell), late = half * (1.0 + 0.5 * swing);
    return static_cast<double>(cell) + (x < half ? x * late / half : late + (x - half) * (2.0 * half - late) / half);
}

// The other way round: where a note has to be written so that it is heard at `tick`. For recording.
inline double unswungTick(double tick, double swing) noexcept {
    if (swing <= 0.0) return tick;
    constexpr double half = static_cast<double>(kTicks16th);
    const double cell = std::floor(tick / (2.0 * half)) * 2.0 * half;
    const double x = tick - cell, late = half * (1.0 + 0.5 * swing);
    return cell + (x < late ? x * half / late : half + (x - late) * half / (2.0 * half - late));
}

}  // namespace bitlody::engine
