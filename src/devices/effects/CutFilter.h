#pragma once
// A low cut or a high cut for two channels. Its frequency glides, and at the end of its range (20 Hz or
// 20 kHz) it is off, which leaves the signal untouched.
#include "devices/effects/Effect.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>

namespace bitlody::fx {

enum class Cut { lows, highs };

template <Cut What, int Order>      // Order 1: 6 dB per octave, 2: 12 dB (Butterworth)
class CutFilter {
    static_assert(Order == 1 || Order == 2);

public:
    void prepare(double sampleRate) noexcept {
        rate_ = sampleRate;
        octave_.prepare(sampleRate, 12.0);
        amount_.prepare(sampleRate, 12.0);
    }
    void reset() noexcept { state_ = {}; }
    void set(float hz, bool jump) noexcept {
        octave_.set(std::log2(hz), jump);
        amount_.set(What == Cut::lows ? (hz > 20.5f ? 1.0f : 0.0f) : (hz < 19900.0f ? 1.0f : 0.0f), jump);
        if (jump) {
            g_ = goal_ = tangent();
            step_ = 0.0f;
            derive();
        }
    }
    // Once at the start of each chunk.
    void tick() noexcept {
        amount_.tick();
        g_ = goal_;
        if (!octave_.still()) {
            octave_.tick();
            goal_ = tangent();
        }
        step_ = (goal_ - g_) * (1.0f / kChunk);
        derive();
    }
    // Once per frame.
    void process(float& left, float& right) noexcept {
        if (step_ != 0.0f) {
            g_ += step_;
            derive();
        }
        const float amount = amount_.next();
        left += amount * (pass(state_[0], left) - left);
        right += amount * (pass(state_[1], right) - right);
    }

private:
    struct State {
        float s1 = 0.0f, s2 = 0.0f;
    };

    float tangent() const noexcept {
        const double hz = std::min(std::exp2(static_cast<double>(octave_.goal())), 0.49 * rate_);
        return static_cast<float>(std::tan(std::numbers::pi * hz / rate_));
    }
    void derive() noexcept {
        a1_ = Order == 1 ? g_ / (1.0f + g_) : 1.0f / (1.0f + g_ * (g_ + kDamping));
        a2_ = g_ * a1_;
        a3_ = g_ * a2_;
    }
    // Trapezoidal filters: well behaved while the frequency moves.
    float pass(State& s, float x) const noexcept {
        if constexpr (Order == 1) {
            const float v = (x - s.s1) * a1_, low = v + s.s1;
            s.s1 = low + v;
            return What == Cut::lows ? x - low : low;
        } else {
            const float v3 = x - s.s2, v1 = a1_ * s.s1 + a2_ * v3, v2 = s.s2 + a2_ * s.s1 + a3_ * v3;
            s.s1 = 2.0f * v1 - s.s1;
            s.s2 = 2.0f * v2 - s.s2;
            return What == Cut::lows ? x - kDamping * v1 - v2 : v2;
        }
    }

    static constexpr float kDamping = std::numbers::sqrt2_v<float>;
    double rate_ = 48000.0;
    Control octave_, amount_;
    float g_ = 0.0f, goal_ = 0.0f, step_ = 0.0f, a1_ = 0.0f, a2_ = 0.0f, a3_ = 0.0f;
    std::array<State, 2> state_{};
};

}  // namespace bitlody::fx
