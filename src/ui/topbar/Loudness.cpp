#include "ui/topbar/Loudness.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace bitlody::ui::topbar {

ShortTermLoudness::ShortTermLoudness() : samples_(ScopeBuffer::kSize) { prepare(48000.0); }

void ShortTermLoudness::prepare(double sampleRate) {
    if (sampleRate == sampleRate_ || sampleRate < 8000.0) return;
    sampleRate_ = sampleRate;
    // The two filters of the K weighting: a high shelf for the head and a high-pass for the ear.
    const double k = std::tan(std::numbers::pi * std::min(1681.974450955533, 0.45 * sampleRate) / sampleRate), q = 0.7071752369554196;
    const double high = std::pow(10.0, 3.999843853973347 / 20.0), band = std::pow(high, 0.4996667741545416), a0 = 1.0 + k / q + k * k;
    shelf_ = {(high + band * k / q + k * k) / a0, 2.0 * (k * k - high) / a0, (high - band * k / q + k * k) / a0, 2.0 * (k * k - 1.0) / a0, (1.0 - k / q + k * k) / a0};
    const double h = std::tan(std::numbers::pi * 38.13547087602444 / sampleRate), qh = 0.5003270373238773, c0 = 1.0 + h / qh + h * h;
    highPass_ = {1.0, -2.0, 1.0, 2.0 * (h * h - 1.0) / c0, (1.0 - h / qh + h * h) / c0};
    clear();
}

void ShortTermLoudness::clear() noexcept {
    slices_.fill({});
    at_ = 0;
    for (Filter* f : {&shelf_, &highPass_}) f->s1 = f->s2 = 0.0;
}

double ShortTermLoudness::run(Filter& f, double x) noexcept {
    const double y = f.b0 * x + f.s1;
    f.s1 = f.b1 * x - f.a1 * y + f.s2;
    f.s2 = f.b2 * x - f.a2 * y;
    return y;
}

void ShortTermLoudness::update(const ScopeBuffer& scope, const MeterReading& level) noexcept {
    const std::uint64_t written = scope.written();
    if (written < seen_) seen_ = written;
    // After a pause without frames only the newest part is left. That does no harm to an average.
    const auto fresh = static_cast<int>(std::min<std::uint64_t>(written - seen_, ScopeBuffer::kSize));
    seen_ = written;
    if (fresh == 0) return;
    scope.read(samples_.data(), fresh);

    Slice* slice = &slices_[at_];
    if (slice->frames >= 0.1 * sampleRate_) {
        at_ = (at_ + 1) % kSlices;
        slice = &slices_[at_];
        *slice = {};
    }
    for (int i = 0; i < fresh; ++i) {
        const float s = samples_[static_cast<std::size_t>(i)];
        const double x = std::isfinite(s) ? static_cast<double>(s) : 0.0, y = run(highPass_, run(shelf_, x));
        slice->plain += x * x;
        slice->weighted += y * y;
    }
    for (Filter* f : {&shelf_, &highPass_})                 // a fading filter becomes very slow once its state is denormal
        for (double* s : {&f->s1, &f->s2})
            if (std::abs(*s) < 1.0e-30) *s = 0.0;
    slice->both += (static_cast<double>(level.rmsL) * level.rmsL + static_cast<double>(level.rmsR) * level.rmsR) * fresh;
    slice->frames += fresh;
}

std::optional<double> ShortTermLoudness::lufs() const noexcept {
    Slice all;
    for (const Slice& s : slices_) {
        all.weighted += s.weighted;
        all.plain += s.plain;
        all.both += s.both;
        all.frames += s.frames;
    }
    if (all.frames < 0.5 * sampleRate_ || all.both <= 0.0) return {};
    // What is out of phase is missing in the sum; without anything to go by it counts as it is.
    const double weight = all.plain > 1.0e-12 ? all.weighted / all.plain : 1.0, energy = all.both / all.frames * weight;
    const double lufs = energy > 0.0 ? -0.691 + 10.0 * std::log10(energy) : -200.0;
    return lufs < -70.0 ? std::nullopt : std::optional<double>(lufs);
}

}  // namespace bitlody::ui::topbar
