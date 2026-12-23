#pragma once
// Halves the sample rate: from 96 to 48 kHz it is flat to 20 kHz and more than 80 dB down from
// 28 kHz on. The output is kDelay frames late.
#include "devices/chip/Kaiser.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>

namespace bitlody::chip {

class HalfBand {
    static constexpr int kSide = 16;            // taps on each side of the centre

public:
    static constexpr int kMaxFrames = 64;       // output samples per call
    static constexpr int kDelay = kSide - 1;    // output samples

    HalfBand() noexcept {
        // Every second tap of a half-band filter is zero except the one in the middle, so only the odd
        // distances from the centre need a table. Kaiser window.
        double sum = 0.0;
        for (int i = 0; i < kSide; ++i) {
            const double distance = 2.0 * i + 1.0;
            const double tap = std::sin(0.5 * std::numbers::pi * distance) / (std::numbers::pi * distance) * kaiser(distance / (2.0 * kSide), kBeta);
            taps_[static_cast<std::size_t>(kSide - 1 - i)] = taps_[static_cast<std::size_t>(kSide + i)] = static_cast<float>(tap);
            sum += 2.0 * tap;
        }
        for (auto& t : taps_) t = static_cast<float>(t * 0.5 / sum);
    }

    void reset() noexcept {
        odd_.fill(0.0f);
        even_.fill(0.0f);
    }

    // 2 * n samples in, n samples out.
    void process(const float* in, float* out, int n) noexcept {
        for (int i = 0; i < n; ++i) {
            even_[static_cast<std::size_t>(kSide - 1 + i)] = in[2 * i];
            odd_[static_cast<std::size_t>(2 * kSide - 1 + i)] = in[2 * i + 1];
        }
        for (int i = 0; i < n; ++i) {
            const float* x = odd_.data() + i;
            float sum = 0.0f;
            for (int k = 0; k < 2 * kSide; ++k) sum += taps_[static_cast<std::size_t>(k)] * x[k];
            out[i] = sum + 0.5f * even_[static_cast<std::size_t>(i)];
        }
        std::copy_n(odd_.data() + n, 2 * kSide - 1, odd_.data());
        std::copy_n(even_.data() + n, kSide - 1, even_.data());
    }

private:
    static constexpr double kBeta = 8.0;

    std::array<float, static_cast<std::size_t>(2 * kSide)> taps_{};
    std::array<float, static_cast<std::size_t>(2 * kSide - 1 + kMaxFrames)> odd_{};     // history, then the new samples
    std::array<float, static_cast<std::size_t>(kSide - 1 + kMaxFrames)> even_{};
};

}  // namespace bitlody::chip
