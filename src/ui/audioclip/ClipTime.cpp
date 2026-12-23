#include "ui/audioclip/ClipTime.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace bitlody::ui::audioclip {

ClipTime::ClipTime(std::shared_ptr<const TempoMap> tempo, const Clip& clip, double seconds)
    : tempo_(std::move(tempo)), total_(seconds), start_(static_cast<double>(clip.start)), reversed_(clip.audio.reversed) {
    const AudioContent& a = clip.audio;
    if (a.stretch != StretchMode::off && a.bpm > 0.0) perTick_ = 60.0 / a.bpm / static_cast<double>(kTicksPerBeat);
    startSeconds_ = tempo_->ticksToSeconds(start_);
    begin_ = filePlace(a.offsetSeconds);
    end_ = placeAt(static_cast<double>(clip.end()));
}

double ClipTime::placeAt(double tick) const noexcept {
    if (perTick_ > 0.0) return begin_ + (tick - start_) * perTick_;
    return begin_ + (tempo_ ? tempo_->ticksToSeconds(tick) - startSeconds_ : 0.0);
}

double ClipTime::tickAt(double place) const noexcept {
    if (perTick_ > 0.0) return start_ + (place - begin_) / perTick_;
    return tempo_ ? tempo_->secondsToTicks(startSeconds_ + place - begin_) : start_;
}

double ClipTime::offsetFor(double begin) const noexcept { return std::clamp(filePlace(begin), 0.0, total_); }

float fadeGain(double way) noexcept { return static_cast<float>(std::sin(std::clamp(way, 0.0, 1.0) * 0.5 * std::numbers::pi)); }

}  // namespace bitlody::ui::audioclip
