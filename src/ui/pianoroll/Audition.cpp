#include "ui/pianoroll/Audition.h"

#include "ui/UiContext.h"

#include <algorithm>

namespace bitlody::ui::roll {

void Audition::play(TrackId track, const Notes& notes, double seconds) {
    std::bitset<128> wanted;
    for (const auto& [pitch, velocity] : notes)
        if (pitch >= 0 && pitch < 128) wanted.set(static_cast<std::size_t>(pitch));
    const bool same = track == track_;
    auto& engine = ui_.engine();
    for (std::size_t p = 0; p < 128; ++p)
        if (pitches_[p] && (!same || !wanted[p])) engine.auditionNote(track_, static_cast<int>(p), 0, false);
    for (const auto& [pitch, velocity] : notes)
        if (pitch >= 0 && pitch < 128 && !(same && pitches_[static_cast<std::size_t>(pitch)])) engine.auditionNote(track, pitch, std::clamp(velocity, 1, 127), true);
    track_ = track;
    pitches_ = wanted;
    left_ = seconds;
    ui_.requestFrame();
}

void Audition::stop() {
    if (pitches_.none()) return;
    for (std::size_t p = 0; p < 128; ++p)
        if (pitches_[p]) ui_.engine().auditionNote(track_, static_cast<int>(p), 0, false);
    pitches_.reset();
    left_ = 0.0;
    ui_.requestFrame();
}

void Audition::tick(double dt) {
    if (left_ <= 0.0 || pitches_.none()) return;
    left_ -= dt;
    if (left_ <= 0.0) stop();
    else ui_.requestFrame();
}

}  // namespace bitlody::ui::roll
