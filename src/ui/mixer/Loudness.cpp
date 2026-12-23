#include "ui/mixer/Loudness.h"

#include "core/Types.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace bitlody::ui::mixer {

namespace {

constexpr double kGate = -70.0;                  // LUFS: quieter blocks are pauses

double lufs(double energy) noexcept { return energy <= 0.0 ? kSilenceDb : std::max(kSilenceDb, -0.691 + 10.0 * std::log10(energy)); }

}  // namespace

void LiveLoudness::setSampleRate(double sampleRate) {
    if (sampleRate == sampleRate_ || !(sampleRate > 0.0)) return;
    sampleRate_ = sampleRate;
    // The standard lists coefficients for 48 kHz only; these formulas give the same ones there and fitting ones elsewhere.
    constexpr double pi = std::numbers::pi;
    const double shelfQ = 0.7071752369554196, k = std::tan(pi * std::min(1681.974450955533, 0.45 * sampleRate) / sampleRate);
    const double high = std::pow(10.0, 3.999843853973347 / 20.0), band = std::pow(high, 0.4996667741545416), a0 = 1.0 + k / shelfQ + k * k;
    b0_ = (high + band * k / shelfQ + k * k) / a0;
    b1_ = 2.0 * (k * k - high) / a0;
    b2_ = (high - band * k / shelfQ + k * k) / a0;
    a1_ = 2.0 * (k * k - 1.0) / a0;
    a2_ = (1.0 - k / shelfQ + k * k) / a0;
    const double q = 0.5003270373238773, h = std::tan(pi * 38.13547087602444 / sampleRate), c0 = 1.0 + h / q + h * h;
    c1_ = 2.0 * (h * h - 1.0) / c0;
    c2_ = (1.0 - h / q + h * h) / c0;
    tenth_ = std::max(1, static_cast<int>(std::lround(sampleRate / 10.0)));
    s1_ = s2_ = h1_ = h2_ = 0.0;
    reset();
}

void LiveLoudness::reset() noexcept {
    tenths_.fill(0.0);
    energy_.fill(0.0);
    blocks_.fill(0);
    count_ = 0;
    sum_ = 0.0;
    frames_ = 0;
}

double LiveLoudness::weighted(double x) noexcept {
    const double y = b0_ * x + s1_;
    s1_ = b1_ * x - a1_ * y + s2_;
    s2_ = b2_ * x - a2_ * y;
    const double z = y + h1_;
    h1_ = -2.0 * y - c1_ * z + h2_;
    h2_ = y - c2_ * z;
    return z;
}

void LiveLoudness::add(const float* mono, int frames, double width) noexcept {
    for (int i = 0; i < frames; ++i) {
        const double y = weighted(std::isfinite(mono[i]) ? static_cast<double>(mono[i]) : 0.0);
        sum_ += 2.0 * width * y * y;
        if (++frames_ >= tenth_) finishTenth();
    }
}

void LiveLoudness::finishTenth() noexcept {
    // A filter that decays for long becomes very slow once its state is denormal.
    for (double* s : {&s1_, &s2_, &h1_, &h2_})
        if (std::abs(*s) < 1.0e-30) *s = 0.0;
    tenths_[static_cast<std::size_t>(count_ % kTenths)] = sum_ / frames_;
    ++count_;
    sum_ = 0.0;
    frames_ = 0;
    if (count_ < 4) return;
    double block = 0.0;
    for (std::uint64_t i = count_ - 4; i < count_; ++i) block += tenths_[static_cast<std::size_t>(i % kTenths)] / 4.0;
    const double loudness = lufs(block);
    if (loudness <= kGate) return;
    const auto bin = static_cast<std::size_t>(std::clamp(static_cast<int>((loudness - kGate) * 10.0), 0, kBins - 1));
    energy_[bin] += block;
    ++blocks_[bin];
}

double LiveLoudness::shortTerm() const noexcept {
    const auto n = std::min<std::uint64_t>(count_, kTenths);
    if (n == 0) return kSilenceDb;
    double sum = 0.0;
    for (std::uint64_t i = count_ - n; i < count_; ++i) sum += tenths_[static_cast<std::size_t>(i % kTenths)];
    return lufs(sum / static_cast<double>(n));
}

double LiveLoudness::integrated() const noexcept {
    const auto meanFrom = [&](int first) {
        double sum = 0.0;
        std::uint64_t n = 0;
        for (int i = std::max(0, first); i < kBins; ++i) {
            sum += energy_[static_cast<std::size_t>(i)];
            n += blocks_[static_cast<std::size_t>(i)];
        }
        return n > 0 ? sum / static_cast<double>(n) : 0.0;
    };
    const double all = meanFrom(0);
    if (all <= 0.0) return kSilenceDb;
    // The second gate: 10 LU below the mean of what is no pause.
    return lufs(meanFrom(static_cast<int>(std::ceil((lufs(all) - 10.0 - kGate) * 10.0))));
}

}  // namespace bitlody::ui::mixer
