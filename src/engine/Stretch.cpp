#include "engine/Stretch.h"

#include <signalsmith-stretch.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace bitlody::engine {

AudioDataPtr stretchAudio(const StretchRequest& request, const std::atomic<bool>& cancelled) {
    constexpr int kChunk = 512;
    constexpr double kTonalityLimit = 8000.0;           // Hz; above, noise is moved less than tones, which sounds more natural
    const AudioData& source = *request.source;
    const int channels = source.numChannels();
    auto out = std::make_shared<AudioData>(AudioData::silence(channels, request.frames, source.sampleRate));
    if (request.frames <= 0 || source.frames() <= 0) return out;

    signalsmith::stretch::SignalsmithStretch<float> stretch(20240229);      // fixed seed for its random phases
    stretch.presetDefault(channels, static_cast<float>(source.sampleRate));
    stretch.setTransposeSemitones(static_cast<float>(request.semitones), static_cast<float>(kTonalityLimit / source.sampleRate));

    // The stretcher works on windows and looks ahead: when it produces frame n it must have been given the
    // source up to sourceAt(n + its output latency) + its input latency.
    const auto begin = static_cast<std::int64_t>(std::floor(request.sourceAt(0)));
    const auto wantedInput = [&](std::int64_t frame) { return static_cast<std::int64_t>(std::llround(request.sourceAt(frame + stretch.outputLatency()))) + stretch.inputLatency(); };
    std::vector<std::vector<float>> input(static_cast<std::size_t>(channels));
    std::vector<const float*> inputs(static_cast<std::size_t>(channels));
    std::vector<float*> outputs(static_cast<std::size_t>(channels));
    std::int64_t given = begin;
    const auto take = [&](std::int64_t end) {
        const auto count = static_cast<std::size_t>(std::max<std::int64_t>(0, end - given));
        for (std::size_t c = 0; c < input.size(); ++c) {
            input[c].assign(std::max<std::size_t>(1, count), 0.0f);
            const auto& from = source.channels[c];
            const std::int64_t first = std::max<std::int64_t>(0, given), last = std::min<std::int64_t>(source.frames(), given + static_cast<std::int64_t>(count));
            if (first < last) std::copy(from.begin() + first, from.begin() + last, input[c].begin() + (first - given));
            inputs[c] = input[c].data();
        }
        given += static_cast<std::int64_t>(count);
        return static_cast<int>(count);
    };

    stretch.outputSeek(inputs, take(std::max(begin + 1, wantedInput(0))));
    for (std::int64_t frame = 0; frame < request.frames; frame += kChunk) {
        if (cancelled.load(std::memory_order_relaxed)) return nullptr;
        const int count = static_cast<int>(std::min<std::int64_t>(kChunk, request.frames - frame));
        for (std::size_t c = 0; c < outputs.size(); ++c) outputs[c] = out->channels[c].data() + frame;
        const int needed = take(wantedInput(frame + count));
        stretch.process(inputs, needed, outputs, count);
    }
    return out;
}

}  // namespace bitlody::engine
