#include "ui/audioclip/ClipTime.h"
#include "core/AudioTime.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace bitlody::ui::audioclip {

ClipTime::ClipTime(std::shared_ptr<const TempoMap> tempo, const Clip& clip, double seconds)
    : tempo_(std::move(tempo)), total_(seconds), period_(clip.loop ? clip.loopLength : 0), warp_(clip.audio.warp),
      start_(static_cast<double>(clip.start - clip.offset)), reversed_(clip.audio.reversed) {
    const AudioContent& a = clip.audio;
    if (a.stretch != StretchMode::off && a.bpm > 0.0) perTick_ = 60.0 / a.bpm / static_cast<double>(kTicksPerBeat);
    startSeconds_ = tempo_->ticksToSeconds(start_);
    origin_ = filePlace(a.offsetSeconds);
    if (period_ > 0) {
        const double dt = warpTick(warp_, static_cast<double>(period_));
        passSeconds_ = perTick_ > 0.0 ? dt * perTick_ : tempo_->ticksToSeconds(start_ + dt) - startSeconds_;
    }
    begin_ = placeAt(static_cast<double>(clip.start));
    end_ = placeAt(static_cast<double>(clip.end()));
}

double ClipTime::placeAt(double tick) const noexcept {
    if (!tempo_) return 0.0;
    const double local = tick - start_;
    const double pass = period_ > 0 ? std::floor(local / static_cast<double>(period_)) : 0.0;
    const double dt = warpTick(warp_, local - pass * static_cast<double>(period_));
    return origin_ + pass * passSeconds_ + (perTick_ > 0.0 ? dt * perTick_ : tempo_->ticksToSeconds(start_ + dt) - startSeconds_);
}

double ClipTime::tickAt(double place) const noexcept {
    if (!tempo_) return 0.0;
    const double pass = passSeconds_ > 0.0 ? std::floor((place - origin_) / passSeconds_) : 0.0;
    const double dt = place - origin_ - pass * passSeconds_;
    const double tick = perTick_ > 0.0 ? dt / perTick_ : tempo_->secondsToTicks(startSeconds_ + dt) - start_;
    return start_ + pass * static_cast<double>(period_) + warpTick(warp_, tick, true);
}

double ClipTime::offsetFor(double begin) const noexcept { return std::clamp(filePlace(begin - (begin_ - origin_)), 0.0, total_); }

float fadeGain(double way) noexcept { return static_cast<float>(std::sin(std::clamp(way, 0.0, 1.0) * 0.5 * std::numbers::pi)); }

}  // namespace bitlody::ui::audioclip
