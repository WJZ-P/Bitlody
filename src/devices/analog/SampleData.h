#pragma once
// A recording prepared for playback at any speed, and the interpolation that reads it between its frames.
//
// Playing a recording faster moves its highest frequencies beyond what the output can carry; they would come
// back as harsh tones that have nothing to do with the music. So the data is kept at several sample rates,
// each half of the one before, and is read with a windowed sinc kernel (32 points) that removes the rest.
// Played at its own speed, every frame comes out exactly as it is in the file.
//
//     const auto data = SampleData::build(audio, false);       // normal thread
//     const auto view = data->viewFor(speed);                  // audio thread, whenever the speed changes
//     const StereoSum s = data->read(view, position);          // position in frames of the recording
#include "devices/analog/Simd.h"
#include "dsp/AudioData.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace bitlody::analog {

class SincTable {
public:
    static constexpr int kTaps = 32;
    static constexpr int kBefore = kTaps / 2 - 1;       // frames in front of the position
    static constexpr int kPhases = 128;
    // Kernel i removes what would be too high for the output at speeds up to kMaxSpeed[i]. The faster ones cost
    // treble, so whoever has copies at lower sample rates should change to one beyond kGoodSpeed.
    static constexpr int kKernels = 10;
    static constexpr std::array<double, kKernels> kMaxSpeed = {1.05, 1.13, 1.22, 1.31, 1.41, 1.5, 1.8, 2.2, 2.8, 4.0};
    static constexpr double kGoodSpeed = 1.5;
    static int kernelFor(double speed) noexcept {
        int k = 0;
        while (k + 1 < kKernels && speed > kMaxSpeed[static_cast<std::size_t>(k)]) ++k;
        return k;
    }

    static const SincTable& get();                      // built on first use, so call it once on a normal thread
    const float* row(int kernel, int phase) const noexcept { return rows_.data() + (kernel * (kPhases + 1) + phase) * kTaps; }

private:
    SincTable();
    std::vector<float> rows_;
};

class SampleData {
public:
    // Null when there is nothing to play. `reversed` stores the frames back to front. Each copy at a lower sample
    // rate allows one octave more and all of them together need as much memory as the recording.
    static constexpr int kCopies = 8;                   // enough for every keyboard and tuning range
    static std::shared_ptr<const SampleData> build(AudioDataPtr audio, bool reversed, int copies = kCopies);
    // Frames that were put together from `parent` and still count as the same recording.
    static std::shared_ptr<const SampleData> derive(AudioData frames, const SampleData& parent);

    double frames() const noexcept { return static_cast<double>(levels_[0].frames); }
    double sampleRate() const noexcept { return source_->sampleRate; }
    bool stereo() const noexcept { return stereo_; }
    bool reversed() const noexcept { return reversed_; }
    const AudioData* recording() const noexcept { return recording_.get(); }
    bool sameRecording(const SampleData& other) const noexcept { return recording_ == other.recording_ && reversed_ == other.reversed_; }

    // Which copy and kernel suit a speed, in frames of the recording per frame of output.
    struct View { int level = 0, kernel = 0; double scale = 1.0; };
    View viewFor(double speed) const noexcept;
    // In front of and behind the recording there is silence or, for `loop` > 0, the recording again: frames
    // that far away belong together.
    StereoSum read(const View& view, double position, double loop = 0.0) const noexcept;

private:
    struct Level {
        std::array<const float*, 2> channel{};
        std::int64_t frames = 0;
    };
    void addLevels(bool reversed, int copies);

    const SincTable* table_ = nullptr;
    AudioDataPtr source_, recording_;                   // the frames in use, and the file they come from
    std::vector<std::vector<float>> storage_;           // everything that is not simply the source
    std::vector<Level> levels_;
    bool stereo_ = false, reversed_ = false;
};

}  // namespace bitlody::analog
