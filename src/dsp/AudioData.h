#pragma once
// Decoded audio in memory: immutable once shared.
#include <cstdint>
#include <memory>
#include <vector>

namespace bitlody {

struct AudioData {
    double sampleRate = 48000.0;
    std::vector<std::vector<float>> channels;   // equal lengths, 1 or 2 channels

    int numChannels() const noexcept { return static_cast<int>(channels.size()); }
    std::int64_t frames() const noexcept { return channels.empty() ? 0 : static_cast<std::int64_t>(channels[0].size()); }
    double seconds() const noexcept { return static_cast<double>(frames()) / sampleRate; }
    const float* channel(int c) const noexcept { return channels[static_cast<std::size_t>(c < numChannels() ? c : numChannels() - 1)].data(); }

    static AudioData silence(int numChannels, std::int64_t frames, double sampleRate) {
        AudioData d;
        d.sampleRate = sampleRate;
        d.channels.assign(static_cast<std::size_t>(numChannels), std::vector<float>(static_cast<std::size_t>(frames), 0.0f));
        return d;
    }
};

using AudioDataPtr = std::shared_ptr<const AudioData>;

}  // namespace bitlody
