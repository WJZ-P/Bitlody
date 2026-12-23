#pragma once
// Four times oversampling for one channel, with linear phase half-band filters. Non-linear effects use
// it so that the harmonics they create do not fold back as inharmonic noise.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>

namespace bitlody::fx {

// Every second tap of a half-band low-pass (Kaiser window) of 2 * M + 1 taps, M odd; the skipped ones
// are zero except the centre, which is 0.5. Symmetric, so only the first half is stored. About 80 dB of rejection.
template <int M>
const std::array<float, (M + 1) / 2>& halfbandTaps() {
    static const std::array<float, (M + 1) / 2> taps = [] {
        const auto bessel = [](double x) {
            double sum = 1.0, term = 1.0;
            for (int k = 1; k < 40; ++k) { term *= (0.5 * x / k) * (0.5 * x / k); sum += term; }
            return sum;
        };
        constexpr double beta = 8.0;
        std::array<double, (M + 1) / 2> h{};
        double total = 0.0;
        for (int k = 0; k < (M + 1) / 2; ++k) {
            const double n = 2.0 * k - M, r = n / (M + 1.0);
            h[static_cast<std::size_t>(k)] = std::sin(0.5 * std::numbers::pi * n) / (std::numbers::pi * n) * bessel(beta * std::sqrt(1.0 - r * r)) / bessel(beta);
            total += 2.0 * h[static_cast<std::size_t>(k)];
        }
        std::array<float, (M + 1) / 2> out{};
        for (std::size_t k = 0; k < out.size(); ++k) out[k] = static_cast<float>(h[k] * 0.5 / total);   // exactly 1 at 0 Hz
        return out;
    }();
    return taps;
}

// The loops below run over the block for one tap at a time, which every compiler turns into SIMD code.
template <int M, int MaxFrames>
class HalfbandUp {
public:
    HalfbandUp() : taps_(halfbandTaps<M>()) {}
    void reset() noexcept { line_.fill(0.0f); }
    void process(const float* in, int frames, float* out) noexcept {   // writes 2 * frames
        std::copy(in, in + frames, line_.data() + M);
        std::array<float, MaxFrames> sum{};
        for (int k = 0; k < (M + 1) / 2; ++k) {
            const float c = 2.0f * taps_[static_cast<std::size_t>(k)];
            const float* a = line_.data() + M - k;
            const float* b = line_.data() + k;
            for (int i = 0; i < frames; ++i) sum[static_cast<std::size_t>(i)] += c * (a[i] + b[i]);
        }
        const float* centre = line_.data() + (M + 1) / 2;
        for (int i = 0; i < frames; ++i) {
            out[2 * i] = sum[static_cast<std::size_t>(i)];
            out[2 * i + 1] = centre[i];
        }
        std::copy(line_.data() + frames, line_.data() + frames + M, line_.data());
    }

private:
    const std::array<float, (M + 1) / 2>& taps_;
    std::array<float, M + MaxFrames> line_{};
};

template <int M, int MaxFrames>
class HalfbandDown {
public:
    HalfbandDown() : taps_(halfbandTaps<M>()) {}
    void reset() noexcept { even_.fill(0.0f); odd_.fill(0.0f); }
    void process(const float* in, int frames, float* out) noexcept {   // reads 2 * frames
        for (int i = 0; i < frames; ++i) {
            even_[static_cast<std::size_t>(M + i)] = in[2 * i];
            odd_[static_cast<std::size_t>(kHalf + i)] = in[2 * i + 1];
        }
        for (int i = 0; i < frames; ++i) out[i] = 0.5f * odd_[static_cast<std::size_t>(i)];
        for (int k = 0; k < kHalf; ++k) {
            const float c = taps_[static_cast<std::size_t>(k)];
            const float* a = even_.data() + M - k;
            const float* b = even_.data() + k;
            for (int i = 0; i < frames; ++i) out[i] += c * (a[i] + b[i]);
        }
        std::copy(even_.data() + frames, even_.data() + frames + M, even_.data());
        std::copy(odd_.data() + frames, odd_.data() + frames + kHalf, odd_.data());
    }

private:
    static constexpr int kHalf = (M + 1) / 2;
    const std::array<float, (M + 1) / 2>& taps_;
    std::array<float, M + MaxFrames> even_{};
    std::array<float, kHalf + MaxFrames> odd_{};
};

// Four times upsampling. The first filter has 2 * M + 1 taps; more of them reach closer to half the sample rate.
template <int M>
class Upsampler {
public:
    static constexpr int kFactor = 4;
    static constexpr int kMaxFrames = 32;           // per call
    static constexpr double kLatency = 0.5 * M + 2.25;   // frames

    void reset() noexcept { first_.reset(); second_.reset(); }
    void process(const float* in, int frames, float* out) noexcept {   // writes 4 * frames
        std::array<float, 2 * kMaxFrames> twice;
        first_.process(in, frames, twice.data());
        second_.process(twice.data(), 2 * frames, out);
    }

private:
    HalfbandUp<M, kMaxFrames> first_;
    HalfbandUp<9, 2 * kMaxFrames> second_;
};

class Oversampler {
public:
    static constexpr int kFactor = 4;
    static constexpr int kMaxFrames = 32;           // per call
    static constexpr int kLatency = 36;             // frames that up() and down() together delay the signal

    void reset() noexcept { up_.reset(); second_.reset(); first_.reset(); carry_ = 0.0f; }
    void up(const float* in, int frames, float* out) noexcept { up_.process(in, frames, out); }     // writes 4 * frames
    void down(const float* in, int frames, float* out) noexcept {                                   // reads 4 * frames
        std::array<float, 2 * kMaxFrames + 1> twice;
        twice[0] = carry_;                          // one more frame at twice the rate makes the latency a whole number
        second_.process(in, 2 * frames, twice.data() + 1);
        carry_ = twice[static_cast<std::size_t>(2 * frames)];
        first_.process(twice.data(), frames, out);
    }

private:
    Upsampler<31> up_;
    HalfbandDown<9, 2 * kMaxFrames> second_;
    HalfbandDown<31, kMaxFrames> first_;
    float carry_ = 0.0f;
};

// A non-linear curve at four times the sample rate, for one channel. Only what the curve changes passes
// the resampling filters; the signal itself is meant to be delayed by FixedDelay<CleanCurve::kLatency>
// and added. So a curve that changes nothing leaves the signal untouched, and highs are not lost.
class CleanCurve {
public:
    static constexpr int kLatency = Oversampler::kLatency;

    void reset() noexcept { sampler_.reset(); }
    // For up to Oversampler::kMaxFrames frames. curve(value, k) is called for k = 0 .. 4 * frames - 1.
    template <class Curve>
    void process(const float* in, int frames, float* change, Curve&& curve) noexcept {
        std::array<float, Oversampler::kFactor * Oversampler::kMaxFrames> over;
        sampler_.up(in, frames, over.data());
        for (int k = 0; k < Oversampler::kFactor * frames; ++k) {
            const float x = over[static_cast<std::size_t>(k)];
            over[static_cast<std::size_t>(k)] = curve(x, k) - x;
        }
        sampler_.down(over.data(), frames, change);
    }

private:
    Oversampler sampler_;
};

template <int Frames>
class FixedDelay {
public:
    void reset() noexcept { line_.fill(0.0f); }
    void process(const float* in, int frames, float* out) noexcept {    // up to Oversampler::kMaxFrames frames
        std::copy(in, in + frames, line_.data() + Frames);
        std::copy(line_.data(), line_.data() + frames, out);
        std::copy(line_.data() + frames, line_.data() + frames + Frames, line_.data());
    }

private:
    std::array<float, Frames + Oversampler::kMaxFrames> line_{};
};

}  // namespace bitlody::fx
