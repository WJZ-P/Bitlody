#pragma once
// Pure functions that describe what the effects do, shared by the processors and by the displays of
// the device panels, so that what is drawn is what is heard. The equaliser and the compressor have
// their own headers: EqCurve.h and CompressorCurve.h.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace bitlody {

// ----------------------------------------------------------------------------------------- hashing
// A random number 0..1 that depends only on its arguments. Effects that decide something by chance use
// the song position as argument, so that every playback and every render makes the same decisions.
inline float hashUnit(std::uint64_t a, std::uint64_t b = 0) noexcept {
    std::uint64_t x = a * 0x9E3779B97F4A7C15ull + b * 0xC2B2AE3D27D4EB4Full + 0x165667B19E3779F9ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    x ^= x >> 31;
    return static_cast<float>(x >> 40) * (1.0f / 16777216.0f);
}

// --------------------------------------------------------------------------------------- LFO shapes
// In the order of the "shape" parameters ("sine", "triangle", "ramp up", "ramp down", "square", "random").
enum class LfoShape { sine, triangle, rampUp, rampDown, square, random };

// phase 0..1 -> -1..1. Random holds one value per cycle.
inline float lfoShape(LfoShape shape, double phase, std::int64_t cycle = 0) noexcept {
    switch (shape) {
        case LfoShape::sine: return static_cast<float>(std::sin(2.0 * std::numbers::pi * phase));
        case LfoShape::triangle: return static_cast<float>(phase < 0.25 ? 4.0 * phase : phase < 0.75 ? 2.0 - 4.0 * phase : 4.0 * phase - 4.0);
        case LfoShape::rampUp: return static_cast<float>(2.0 * phase - 1.0);
        case LfoShape::rampDown: return static_cast<float>(1.0 - 2.0 * phase);
        case LfoShape::square: return phase < 0.5 ? 1.0f : -1.0f;
        case LfoShape::random: return 2.0f * hashUnit(static_cast<std::uint64_t>(cycle)) - 1.0f;
    }
    return 0.0f;
}

// ------------------------------------------------------------------------------------------ tremolo
// Volume 0..1 of the "tremolo" effect at full depth. width 0..1 is the part of the cycle that belongs
// to the first half of the shape: the open time of the square, the lean of the others.
inline float tremoloGain(LfoShape shape, double width, double phase, std::int64_t cycle = 0) noexcept {
    const double w = std::clamp(width, 0.01, 0.99);
    const double warped = phase < w ? 0.5 * phase / w : 0.5 + 0.5 * (phase - w) / (1.0 - w);
    return 0.5f + 0.5f * lfoShape(shape, std::min(warped, 0.9999999), cycle);
}

// ------------------------------------------------------------------------------------------- ducker
// One cycle of the "ducker" effect. The parts are fractions of the cycle; bend is -1..1, positive
// recovers slowly at first.
struct DuckerShape {
    double attack = 0.02, hold = 0.05, release = 0.6, bend = 0.3;
};
// How far the volume is pulled down at a phase 0..1: 0 = not at all, 1 = by the full depth. The volume is
// 1 - depth * duckerAmount().
double duckerAmount(const DuckerShape& shape, double phase) noexcept;

// ---------------------------------------------------------------------------------------- saturator
// In the order of the "type" parameter.
enum class SaturatorType { tape, tube, soft, hard, fold };

// Constants of the transfer curve for one drive setting.
struct SaturatorCurve {
    SaturatorType type = SaturatorType::soft;
    float gain = 1.0f;          // into the curve
    float level = 1.0f;         // behind it: keeps signals around -12 dB about as loud as they were
    float amount = 0.0f;        // 0 = clean .. 1 = all through the curve
};
SaturatorCurve saturatorCurve(SaturatorType type, double driveDb) noexcept;   // 0 dB is exactly clean

namespace detail {
constexpr float rationalTanh(float x) noexcept { x = std::clamp(x, -3.0f, 3.0f); return x * (27.0f + x * x) / (27.0f + 9.0f * x * x); }
constexpr float rationalTanhSlope(float x) noexcept {
    const float d = 27.0f + 9.0f * x * x;
    return ((27.0f + 3.0f * x * x) * d - 18.0f * x * x * (27.0f + x * x)) / (d * d);
}
inline float cheapSine(float x) noexcept {   // exact to 2e-4 for any input
    float t = x * 0.15915494309189535f;
    t -= std::floor(t + 0.5f);
    t = std::abs(t) > 0.25f ? std::copysign(0.5f, t) - t : t;
    const float p = t * 6.283185307179586f, q = p * p;
    return p * (1.0f + q * (-1.0f / 6.0f + q * (1.0f / 120.0f - q * (1.0f / 5040.0f))));
}
inline constexpr float kTubeBias = 0.45f;               // working point: the halves of a wave are squashed differently
inline constexpr float kTubeOffset = rationalTanh(kTubeBias);
inline constexpr float kTubeSlope = rationalTanhSlope(kTubeBias);
}  // namespace detail

// The bare curves: slope 1 at zero, bounded.
inline float saturatorShape(SaturatorType type, float x) noexcept {
    switch (type) {
        case SaturatorType::tape: return detail::rationalTanh(x);
        case SaturatorType::tube: return (detail::rationalTanh(x + detail::kTubeBias) - detail::kTubeOffset) * (1.0f / detail::kTubeSlope);
        case SaturatorType::soft: return x / std::sqrt(1.0f + x * x);
        case SaturatorType::hard: return std::clamp(x, -1.0f, 1.0f);
        case SaturatorType::fold: return detail::cheapSine(x);
    }
    return x;
}
// Output for an input sample, without tone, output gain and mix.
inline float saturate(const SaturatorCurve& c, float x) noexcept { return x + c.amount * (saturatorShape(c.type, x * c.gain) * c.level - x); }

// ------------------------------------------------------------------------------------------- filter
// In the order of the "mode" parameter of the "filter" effect.
enum class FilterMode { lowpass, highpass, bandpass, notch };

// Quality factor for a resonance setting of 0..100 %.
double filterQ(double resonancePercent) noexcept;
// Response in dB of the filter at a cutoff frequency (DeviceVisuals::values[0] and [1] hold the
// modulated ones), for signals that are not loud enough to drive the resonance into saturation.
double filterResponseDb(FilterMode mode, bool steep, double cutoffHz, double resonancePercent, double hz, double sampleRate) noexcept;

}  // namespace bitlody
