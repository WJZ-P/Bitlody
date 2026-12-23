#pragma once
// Builds the waveform overview of audio that arrives piece by piece: while a file is read, or while it is
// being recorded.
#include "dsp/AudioData.h"
#include "engine/MediaPool.h"

#include <array>
#include <cstdint>
#include <vector>

namespace bitlody::engine {

class PeakBuilder {
public:
    PeakBuilder(int channels, double sampleRate) : channels_(channels > 1 ? 2 : 1), sampleRate_(sampleRate) {}

    void add(const float* left, const float* right, int frames);    // `right` is not used for mono
    std::int64_t frames() const noexcept { return frames_; }
    WaveformPeaksPtr finish() const;                                // of everything added so far

private:
    struct Range { float low = 0.0f, high = 0.0f; };
    static WaveformPeaks::Peak peak(const Range& r) noexcept;

    int channels_;
    double sampleRate_;
    std::int64_t frames_ = 0;
    int inOpen_ = 0;                                                // frames in the last, incomplete range
    std::array<Range, 2> open_;
    std::vector<WaveformPeaks::Peak> base_;                         // level 0
};

WaveformPeaksPtr peaksOf(const AudioData& audio);

}  // namespace bitlody::engine
