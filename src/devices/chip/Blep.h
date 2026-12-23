#pragma once
// Band-limited jumps. Old sound chips only know waveforms made of jumps between a few levels, and a
// jump that is simply sampled at 48 kHz aliases. Here every jump is drawn as the step response of a
// steep low-pass filter, placed at its exact time between two samples - the method chip emulators
// use. It works for any waveform made of jumps, whatever its width, pitch or order of steps.
//
//     StepBuffer out;                                  // one per oscillator
//     for (i...) {
//         if (jumped) out.jump(table, i, delta, ago);  // `ago` samples (0..1) before sample i
//         out.level(i, v);                             // the plain signal at sample i, after the jump
//     }
//     out.take(destination, n);                        // finished samples, kDelay samples late
//
// Without jump() the output is the plain, aliasing signal.
#include <algorithm>
#include <array>
#include <cstddef>

namespace bitlody::chip {

class BlepTable {
public:
    static constexpr int kTaps = 16;            // samples a jump is spread over
    static constexpr int kDelay = kTaps / 2;
    static constexpr int kPhases = 64;          // positions between two samples; the rest is interpolated

    // Computed on the first call, so make that call outside the audio thread.
    static const BlepTable& instance();

    // Adds the difference between a band-limited and a plain jump to out[0 .. kTaps - 1].
    void add(float* out, float ago, float delta) const noexcept {
        const float position = std::clamp(ago, 0.0f, 1.0f) * static_cast<float>(kPhases);
        const int row = std::min(static_cast<int>(position), kPhases - 1);
        const float upper = (position - static_cast<float>(row)) * delta, lower = delta - upper;
        const float* a = rows_.data() + row * kTaps;
        const float* b = a + kTaps;
        for (int k = 0; k < kTaps; ++k) out[k] += lower * a[k] + upper * b[k];
    }

private:
    BlepTable();
    std::array<float, static_cast<std::size_t>((kPhases + 1) * kTaps)> rows_{};
};

class StepBuffer {
public:
    static constexpr int kMaxRun = 16;          // most samples between two calls of take()

    void clear() noexcept { data_.fill(0.0f); }
    void level(int i, float value) noexcept { data_[static_cast<std::size_t>(i + BlepTable::kDelay)] += value; }
    void jump(const BlepTable& table, int i, float delta, float ago) noexcept { table.add(data_.data() + i, ago, delta); }

    void take(float* out, int n) noexcept {
        std::copy_n(data_.data(), n, out);
        std::copy_n(data_.data() + n, BlepTable::kTaps, data_.data());     // moves towards the front, so overlap is fine
        std::fill_n(data_.data() + BlepTable::kTaps, n, 0.0f);
    }

private:
    std::array<float, static_cast<std::size_t>(kMaxRun + BlepTable::kTaps)> data_{};
};

}  // namespace bitlody::chip
