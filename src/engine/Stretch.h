#pragma once
// Changes the length and the pitch of a whole recording independently of each other. Takes time: runs in
// the background or while rendering, never on the audio thread.
#include "dsp/AudioData.h"

#include <atomic>
#include <cstdint>
#include <functional>

namespace bitlody::engine {

struct StretchRequest {
    AudioDataPtr source;
    double semitones = 0.0;
    std::int64_t frames = 0;                            // length of the result, at the sample rate of the source
    std::function<double(std::int64_t)> sourceAt;       // which frame of the source is heard at a frame of the result; must not decrease
};

// The same request always gives the same result. Null when cancelled.
AudioDataPtr stretchAudio(const StretchRequest& request, const std::atomic<bool>& cancelled);

}  // namespace bitlody::engine
