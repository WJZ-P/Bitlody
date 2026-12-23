#include "engine/graph/Sinc.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <mutex>
#include <numbers>

namespace bitlody::engine {

namespace {

double besselI0(double x) noexcept {
    double sum = 1.0, term = 1.0;
    for (int k = 1; k < 60 && term > sum * 1.0e-16; ++k) {
        term *= (x * x) / (4.0 * k * k);
        sum += term;
    }
    return sum;
}

constexpr int kBaseTaps = 48;
constexpr double kKaiserBeta = 9.6;

}  // namespace

SincKernel::SincKernel(int taps, double cutoff) : taps_(taps), table_(static_cast<std::size_t>(taps) * (kPhases + 1)) {
    const double half = taps / 2.0, scale = 1.0 / besselI0(kKaiserBeta);
    std::vector<double> row(static_cast<std::size_t>(taps));
    for (int p = 0; p <= kPhases; ++p) {
        double sum = 0.0;
        for (int k = 0; k < taps; ++k) {
            const double x = (k - taps / 2 + 1) - static_cast<double>(p) / kPhases;
            const double t = x / half;
            const double window = std::abs(t) < 1.0 ? besselI0(kKaiserBeta * std::sqrt(1.0 - t * t)) * scale : 0.0;
            const double a = std::numbers::pi * cutoff * x;
            row[static_cast<std::size_t>(k)] = (std::abs(a) < 1.0e-9 ? 1.0 : std::sin(a) / a) * window;
            sum += row[static_cast<std::size_t>(k)];
        }
        // Every row adds up to one, so that a constant stays constant wherever it is read.
        for (int k = 0; k < taps; ++k) table_[static_cast<std::size_t>(p * taps + k)] = static_cast<float>(row[static_cast<std::size_t>(k)] / sum);
    }
}

const SincKernel& SincKernel::forSpeed(double speed) {
    // Faster than 1 needs a lower cutoff against aliasing, and a longer kernel to keep it steep.
    static constexpr std::array<double, 8> kSpeeds = {1.0, 1.125, 1.25, 1.5, 2.0, 3.0, 4.0, 8.0};
    static std::array<std::once_flag, kSpeeds.size()> built;
    static std::array<std::unique_ptr<const SincKernel>, kSpeeds.size()> kernels;
    std::size_t i = 0;
    while (i + 1 < kSpeeds.size() && speed > kSpeeds[i] * 1.0001) ++i;
    std::call_once(built[i], [i] {
        const int taps = static_cast<int>(std::lround(kBaseTaps * kSpeeds[i] / 4.0)) * 4;
        kernels[i].reset(new SincKernel(taps, 0.97 / kSpeeds[i]));
    });
    return *kernels[i];
}

void SincKernel::weights(double fraction, float* out) const noexcept {
    const double at = std::clamp(fraction, 0.0, 1.0) * kPhases;
    const int phase = std::min(static_cast<int>(at), kPhases - 1);
    const float mix = static_cast<float>(at - phase);
    const float* a = table_.data() + phase * taps_;
    const float* b = a + taps_;
    for (int k = 0; k < taps_; ++k) out[k] = a[k] + (b[k] - a[k]) * mix;
}

float SincKernel::apply(const float* weights, const float* source, std::int64_t size, std::int64_t index) const noexcept {
    const std::int64_t first = index - taps_ / 2 + 1;
    const int from = static_cast<int>(std::clamp<std::int64_t>(-first, 0, taps_));
    const int to = static_cast<int>(std::clamp<std::int64_t>(size - first, 0, taps_));
    const int count = to - from;
    if (count <= 0) return 0.0f;
    const float* w = weights + from;
    const float* x = source + (first + from);
    float s0 = 0, s1 = 0, s2 = 0, s3 = 0;
    int k = 0;
    for (; k + 4 <= count; k += 4) {
        s0 += w[k] * x[k];
        s1 += w[k + 1] * x[k + 1];
        s2 += w[k + 2] * x[k + 2];
        s3 += w[k + 3] * x[k + 3];
    }
    for (; k < count; ++k) s0 += w[k] * x[k];
    return s0 + s1 + s2 + s3;
}

}  // namespace bitlody::engine
