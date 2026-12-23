#include "engine/live/LiveInput.h"

#include <algorithm>
#include <cmath>

namespace bitlody::engine {

void LiveInput::push(const LiveEvent& event, double time) noexcept {
    // A lost note-off would leave a note hanging, so all keys are released when that may have happened.
    if (!queue_.push({event, time})) overflow_.store(true, std::memory_order_release);
}

void LiveInput::restart(double sampleRate, int blockFrames) noexcept {
    rate_ = sampleRate;
    block_ = blockFrames;
    running_ = hasNext_ = false;
    while (queue_.pop(next_)) {}
    overflow_.store(true, std::memory_order_release);
}

// Callbacks start up to a few milliseconds late, whenever the system gets round to it. Their average rate
// is that of the audio device, so the measured times are pulled gently towards an even series.
void LiveInput::follow(double now, int frames) noexcept {
    const double expected = start_ + lastFrames_ / rate_, error = now - expected;
    start_ = running_ && std::abs(error) < 4.0 * block_ / rate_ ? expected + 0.1 * error : now;
    running_ = true;
    lastFrames_ = frames;
}

int LiveInput::take(double now, int frames, Events& out) noexcept {
    if (now > 0.0) follow(now, frames);
    int count = 0;
    if (overflow_.exchange(false, std::memory_order_acquire)) {
        for (const auto release : {LiveEvent::kReleaseLive, LiveEvent::kReleaseAuditioned}) {
            LiveEvent& e = out[static_cast<std::size_t>(count++)];
            e = {};
            e.track = release;
        }
    }
    while (count < kMostEvents && (hasNext_ || queue_.pop(next_))) {
        double frame = 0.0;
        if (now > 0.0 && next_.time > 0.0) frame = std::round((next_.time - start_) * rate_) + block_;
        // Callbacks can be shorter than the block they were announced with. An event from far in the future
        // has a wrong time and must not hold up the others.
        hasNext_ = frame >= frames && frame < 4.0 * block_;
        if (hasNext_) break;
        LiveEvent& e = out[static_cast<std::size_t>(count++)];
        e = next_.event;
        e.event.frame = static_cast<std::int32_t>(std::clamp(frame, 0.0, static_cast<double>(frames - 1)));
    }
    return count;
}

}  // namespace bitlody::engine
