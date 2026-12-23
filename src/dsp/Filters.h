#pragma once
// Small filters. All are mono, header-only and safe on the audio thread.
#include <algorithm>
#include <cmath>
#include <numbers>

namespace bitlody::dsp {

inline constexpr float kPi = std::numbers::pi_v<float>;
inline constexpr float kTwoPi = 2.0f * kPi;

// Denormal numbers slow CPUs down; feedback paths should flush them.
inline float flush(float x) noexcept { return std::abs(x) < 1.0e-20f ? 0.0f : x; }

class OnePole {
public:
    void setLowpass(double hz, double sampleRate) noexcept { a_ = static_cast<float>(1.0 - std::exp(-2.0 * std::numbers::pi * std::min(hz, sampleRate * 0.49) / sampleRate)); }
    void reset(float value = 0.0f) noexcept { z_ = value; }
    float low(float x) noexcept { z_ = flush(z_ + a_ * (x - z_)); return z_; }
    float high(float x) noexcept { return x - low(x); }
private:
    float a_ = 1.0f, z_ = 0.0f;
};

class DcBlocker {
public:
    void prepare(double sampleRate) noexcept { r_ = static_cast<float>(1.0 - 2.0 * std::numbers::pi * 8.0 / sampleRate); }
    void reset() noexcept { x1_ = y1_ = 0.0f; }
    float process(float x) noexcept { y1_ = flush(x - x1_ + r_ * y1_); x1_ = x; return y1_; }
private:
    float r_ = 0.999f, x1_ = 0.0f, y1_ = 0.0f;
};

// Second order section, RBJ cookbook designs. Coefficients may change between samples.
struct Biquad {
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    float z1 = 0, z2 = 0;

    void reset() noexcept { z1 = z2 = 0; }
    float process(float x) noexcept {
        const float y = b0 * x + z1;
        z1 = flush(b1 * x - a1 * y + z2);
        z2 = flush(b2 * x - a2 * y);
        return y;
    }
    // Magnitude in dB at a frequency; use it to draw curves.
    double responseDb(double hz, double sampleRate) const noexcept {
        const double w = 2.0 * std::numbers::pi * hz / sampleRate, c1 = std::cos(w), c2 = std::cos(2 * w), s1 = std::sin(w), s2 = std::sin(2 * w);
        const double nr = b0 + b1 * c1 + b2 * c2, ni = -(b1 * s1 + b2 * s2), dr = 1 + a1 * c1 + a2 * c2, di = -(a1 * s1 + a2 * s2);
        return 10.0 * std::log10(std::max(1.0e-20, (nr * nr + ni * ni) / std::max(1.0e-20, dr * dr + di * di)));
    }

    enum class Type { lowpass, highpass, bandpass, notch, peak, lowShelf, highShelf };
    void design(Type type, double hz, double q, double gainDb, double sampleRate) noexcept {
        const double w = 2.0 * std::numbers::pi * std::clamp(hz, 5.0, sampleRate * 0.49) / sampleRate, c = std::cos(w), s = std::sin(w);
        const double alpha = s / (2.0 * std::max(0.05, q)), A = std::pow(10.0, gainDb / 40.0), sqA = 2.0 * std::sqrt(A) * alpha;
        double B0 = 1, B1 = 0, B2 = 0, A0 = 1, A1 = 0, A2 = 0;
        switch (type) {
            case Type::lowpass: B0 = B2 = (1 - c) / 2; B1 = 1 - c; A0 = 1 + alpha; A1 = -2 * c; A2 = 1 - alpha; break;
            case Type::highpass: B0 = B2 = (1 + c) / 2; B1 = -(1 + c); A0 = 1 + alpha; A1 = -2 * c; A2 = 1 - alpha; break;
            case Type::bandpass: B0 = alpha; B1 = 0; B2 = -alpha; A0 = 1 + alpha; A1 = -2 * c; A2 = 1 - alpha; break;
            case Type::notch: B0 = B2 = 1; B1 = -2 * c; A0 = 1 + alpha; A1 = -2 * c; A2 = 1 - alpha; break;
            case Type::peak: B0 = 1 + alpha * A; B1 = -2 * c; B2 = 1 - alpha * A; A0 = 1 + alpha / A; A1 = -2 * c; A2 = 1 - alpha / A; break;
            case Type::lowShelf: B0 = A * ((A + 1) - (A - 1) * c + sqA); B1 = 2 * A * ((A - 1) - (A + 1) * c); B2 = A * ((A + 1) - (A - 1) * c - sqA);
                A0 = (A + 1) + (A - 1) * c + sqA; A1 = -2 * ((A - 1) + (A + 1) * c); A2 = (A + 1) + (A - 1) * c - sqA; break;
            case Type::highShelf: B0 = A * ((A + 1) + (A - 1) * c + sqA); B1 = -2 * A * ((A - 1) + (A + 1) * c); B2 = A * ((A + 1) + (A - 1) * c - sqA);
                A0 = (A + 1) - (A - 1) * c + sqA; A1 = 2 * ((A - 1) - (A + 1) * c); A2 = (A + 1) - (A - 1) * c - sqA; break;
        }
        b0 = static_cast<float>(B0 / A0); b1 = static_cast<float>(B1 / A0); b2 = static_cast<float>(B2 / A0);
        a1 = static_cast<float>(A1 / A0); a2 = static_cast<float>(A2 / A0);
    }
};

// Trapezoidal state variable filter (Simper). Stable under fast modulation; all outputs at once.
class Svf {
public:
    void set(double hz, double q, double sampleRate) noexcept {
        g_ = static_cast<float>(std::tan(std::numbers::pi * std::clamp(hz, 5.0, sampleRate * 0.49) / sampleRate));
        k_ = static_cast<float>(1.0 / std::max(0.05, q));
        a1_ = 1.0f / (1.0f + g_ * (g_ + k_));
        a2_ = g_ * a1_;
        a3_ = g_ * a2_;
    }
    void reset() noexcept { ic1_ = ic2_ = 0; }
    struct Out { float low, band, high, notch; };
    Out process(float x) noexcept {
        const float v3 = x - ic2_, v1 = a1_ * ic1_ + a2_ * v3, v2 = ic2_ + a2_ * ic1_ + a3_ * v3;
        ic1_ = flush(2 * v1 - ic1_);
        ic2_ = flush(2 * v2 - ic2_);
        return {v2, v1, x - k_ * v1 - v2, x - k_ * v1};
    }
private:
    float g_ = 0, k_ = 1, a1_ = 1, a2_ = 0, a3_ = 0, ic1_ = 0, ic2_ = 0;
};

// Cheap saturation, -1..1, slope 1 at zero.
inline float softClip(float x) noexcept { x = std::clamp(x, -3.0f, 3.0f); return x * (27.0f + x * x) / (27.0f + 9.0f * x * x); }

}  // namespace bitlody::dsp
