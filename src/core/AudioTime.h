#pragma once
// Piecewise-linear tape timing shared by the waveform, the audio editor and playback. In a loop
// every pass uses the source window of the first one. Timing is specified in content ticks.
#include "core/TempoMap.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace bitlody {

inline constexpr std::size_t kMaxAudioAnchors = 1024;

inline bool validAudioWarp(const std::vector<AudioAnchor>& points) noexcept {
    if (points.empty()) return true;
    if (points.size() > kMaxAudioAnchors + 1 || points.back().at != points.back().source) return false;
    AudioAnchor last;
    for (const auto& point : points) {
        if (point.at <= last.at || point.source <= last.source || point.at > 1'000'000 * kTicksPerBeat) return false;
        const double speed = static_cast<double>(point.source - last.source) / static_cast<double>(point.at - last.at);
        if (speed < 0.125 || speed > 8.0) return false;
        last = point;
    }
    return true;
}

inline double warpTick(const std::vector<AudioAnchor>& warp, double tick, bool inverse = false, std::size_t* interval = nullptr) noexcept {
    if (interval) *interval = warp.size();
    if (warp.empty() || tick < 0 || tick >= static_cast<double>(warp.back().at)) return tick;
    const auto x = [inverse](const AudioAnchor& p) { return static_cast<double>(inverse ? p.source : p.at); };
    const auto y = [inverse](const AudioAnchor& p) { return static_cast<double>(inverse ? p.at : p.source); };
    const auto next = std::upper_bound(warp.begin(), warp.end(), tick, [&](double t, const AudioAnchor& p) { return t < x(p); });
    if (next == warp.end()) return tick;
    if (interval) *interval = static_cast<std::size_t>(next - warp.begin());
    const auto last = next == warp.begin() ? AudioAnchor{} : *(next - 1);
    return std::lerp(y(last), y(*next), (tick - x(last)) / (x(*next) - x(last)));
}

inline double loopPhase(double tick, Tick period) noexcept {
    if (period <= 0) return tick;
    const double length = static_cast<double>(period);
    return tick - length * std::floor(tick / length);
}

inline bool mappedAudio(const Clip& c) noexcept {
    return c.type == ClipType::audio && ((c.loop && c.loopLength > 0) || !c.audio.warp.empty() || c.offset != 0);
}

// Signed distance into the file from the content origin, before reverse is applied.
inline double audioElapsed(const TempoMap& map, const Clip& c, double songTick) noexcept {
    const double origin = static_cast<double>(c.start - c.offset);
    const double tick = warpTick(c.audio.warp, loopPhase(songTick - origin, c.loop ? c.loopLength : 0));
    if (c.audio.stretch != StretchMode::off && c.audio.bpm > 0.0) return tick * 60.0 / c.audio.bpm / static_cast<double>(kTicksPerBeat);
    return map.ticksToSeconds(origin + tick) - map.ticksToSeconds(origin);
}

}  // namespace bitlody
