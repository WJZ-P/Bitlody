#pragma once
// Band-limited oscillators (PolyBLEP / PolyBLAMP) and a fast random generator.
#include <cmath>
#include <cstdint>
#include <numbers>

namespace bitlody::dsp {

inline double pitchToHz(double midiPitch) noexcept { return 440.0 * std::exp2((midiPitch - 69.0) / 12.0); }

// Correction around a unit step at phase 0. t = phase 0..1, dt = phase increment.
inline double polyBlep(double t, double dt) noexcept {
    if (t < dt) { t /= dt; return t + t - t * t - 1.0; }
    if (t > 1.0 - dt) { t = (t - 1.0) / dt; return t * t + t + t + 1.0; }
    return 0.0;
}
// Correction around a corner (slope change) at phase 0.
inline double polyBlamp(double t, double dt) noexcept {
    if (t < dt) { t = t / dt - 1.0; return -1.0 / 3.0 * t * t * t; }
    if (t > 1.0 - dt) { t = (t - 1.0) / dt + 1.0; return 1.0 / 3.0 * t * t * t; }
    return 0.0;
}
inline double wrap01(double x) noexcept { return x - std::floor(x); }

// Phase accumulator with the classic shapes. Keep dt = hz / sampleRate below 0.5.
struct Oscillator {
    double phase = 0.0;

    void advance(double dt) noexcept { phase += dt; if (phase >= 1.0) phase -= std::floor(phase); }
    double sine() const noexcept { return std::sin(2.0 * std::numbers::pi * phase); }
    double saw(double dt) const noexcept { return 2.0 * phase - 1.0 - polyBlep(phase, dt); }
    double pulse(double width, double dt) const noexcept {   // mean removed, so width changes do not thump
        return (phase < width ? 1.0 : -1.0) + polyBlep(phase, dt) - polyBlep(wrap01(phase + 1.0 - width), dt) - (2.0 * width - 1.0);
    }
    double triangle(double dt) const noexcept {
        const double t = wrap01(phase + 0.25);               // starts at 0 and rises, like the sine
        return 1.0 - 4.0 * std::abs(t - 0.5) + 4.0 * dt * (polyBlamp(t, dt) - polyBlamp(wrap01(t + 0.5), dt));
    }
};

// xorshift32: deterministic per seed, good enough for noise and humanising.
class Random {
public:
    explicit Random(std::uint32_t seed = 0x9E3779B9u) noexcept : s_(seed ? seed : 1u) {}
    std::uint32_t next() noexcept { s_ ^= s_ << 13; s_ ^= s_ >> 17; s_ ^= s_ << 5; return s_; }
    float unit() noexcept { return static_cast<float>(next() >> 8) * (1.0f / 16777216.0f); }        // 0..1
    float bipolar() noexcept { return unit() * 2.0f - 1.0f; }                                       // -1..1
private:
    std::uint32_t s_;
};

}  // namespace bitlody::dsp
