#include "devices/effects/EffectCurves.h"

#include "core/Automation.h"

namespace bitlody {

double duckerAmount(const DuckerShape& s, double phase) noexcept {
    const auto recovering = [&](double p) {
        const double t = (p - s.attack - s.hold) / std::max(1.0e-6, s.release);
        return t <= 0.0 ? 1.0 : t >= 1.0 ? 0.0 : 1.0 - bendCurve(t, s.bend);
    };
    if (phase >= s.attack) return recovering(phase);
    const double rest = recovering(1.0);   // a long release is cut off by the next cycle
    return rest + (1.0 - rest) * phase / s.attack;
}

SaturatorCurve saturatorCurve(SaturatorType type, double driveDb) noexcept {
    constexpr float reference = 0.25f;
    SaturatorCurve c;
    c.type = type;
    c.gain = static_cast<float>(std::pow(10.0, driveDb / 20.0));
    c.level = reference / detail::rationalTanh(c.gain * reference);
    // Folding many times moves ever more of the sound above the audible range.
    if (type == SaturatorType::fold) c.level *= 1.0f + 0.8f * std::clamp(static_cast<float>(driveDb) / 20.0f - 1.0f, 0.0f, 1.0f);
    const float t = std::clamp(static_cast<float>(driveDb) / 6.0f, 0.0f, 1.0f);
    c.amount = t * t * (3.0f - 2.0f * t);
    return c;
}

double filterQ(double resonance) noexcept { return std::numbers::sqrt2 / 2.0 * std::pow(20.0 * std::numbers::sqrt2, std::clamp(resonance, 0.0, 100.0) / 100.0); }

double filterResponseDb(FilterMode mode, bool steep, double cutoff, double resonance, double hz, double sampleRate) noexcept {
    const auto warp = [&](double f) { return std::tan(std::numbers::pi * std::clamp(f, 1.0, sampleRate * 0.4999) / sampleRate); };
    const double w = warp(hz) / warp(std::min(cutoff, sampleRate * 0.49)), w2 = w * w;
    const auto section = [&](double q) {
        const double real = 1.0 - w2, imag = w / q;
        double top = 1.0;
        switch (mode) {
            case FilterMode::lowpass: break;
            case FilterMode::highpass: top = w2 * w2; break;
            case FilterMode::bandpass: top = imag * imag; break;
            case FilterMode::notch: top = real * real; break;
        }
        return top / (real * real + imag * imag);
    };
    const double q = filterQ(resonance);
    double power = section(steep && (mode == FilterMode::lowpass || mode == FilterMode::highpass) ? q * 1.8477590650225735 : q);
    if (steep) power *= section(mode == FilterMode::lowpass || mode == FilterMode::highpass ? 0.5411961001461970 : q);
    return 10.0 * std::log10(std::max(1.0e-20, power));
}

}  // namespace bitlody
