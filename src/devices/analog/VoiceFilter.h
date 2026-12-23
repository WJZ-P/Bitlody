#pragma once
// The filter of a voice: a state variable filter (low, band, high, notch) with 12 or 24 dB per octave, or
// a transistor ladder that saturates and sings at high resonance. Both can be driven. Runs mono or stereo.
//
//     filter.configure(FilterType::low, true);
//     every kTick frames:  filter.glideTo(hz, resonance, drive, sampleRate, frames);
//     every stretch:       filter.process(left, rightOrNull, n);
//
// Coefficients move in straight lines between two calls of glideTo(). That is safe: with zero input each
// step of the filter is a linear map that cannot increase the energy stored in it, and so is every
// mixture of two such maps.
#include "devices/analog/Common.h"
#include "devices/analog/Saturator.h"
#include "dsp/Filters.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace bitlody::analog {

enum class FilterType { low, band, high, notch, ladder };

class VoiceFilter {
public:
    void configure(FilterType type, bool steep) noexcept {
        type_ = type;
        steep_ = steep;
        drive_ = -1.0f;
        reset();
    }
    void reset() noexcept {
        state_ = {};
        saturator_.reset();
        fresh_ = true;
    }
    // The right channel goes on from where the left one is, for the moment a mono voice becomes stereo.
    void widen() noexcept { state_[1] = state_[0]; }

    // Sets where the filter is after `frames` frames; after reset() it starts there. resonance and drive 0..1.
    void glideTo(float hz, float resonance, float drive, float sampleRate, int frames) noexcept {
        const float g = std::tan(dsp::kPi * std::clamp(hz, 10.0f, sampleRate * 0.45f) / sampleRate);
        std::array<float, kCoefficients> goal{};
        if (type_ == FilterType::ladder) {
            goal[0] = g / (1.0f + g);
            goal[1] = 4.1f * resonance * std::clamp((20000.0f - hz) * (1.0f / 8000.0f), 0.0f, 1.0f);     // at the very top it would only add aliasing
        } else {
            constexpr float topQ = 12.0f;
            const float q = steep_ ? 1.3066f : 0.7071f;                 // Butterworth without resonance
            stageGoal(goal.data(), g, 1.0f / (q * std::exp2(resonance * std::log2(topQ / q))));
            if (steep_) stageGoal(goal.data() + 4, g, 1.0f / 0.5412f);
        }
        if (drive != drive_) {
            drive_ = drive;
            // Other filters stay clean without drive: the level in front of the curve goes down to nothing there.
            const float in = type_ == FilterType::ladder ? 0.4f * std::exp2(4.0f * drive) : 0.35f * std::exp2(4.0f * drive) * std::clamp(10.0f * drive, 0.02f, 1.0f);
            driveGoal_ = {in, std::exp2(1.4f * drive) / in};
        }
        goal[8] = driveGoal_[0];
        goal[9] = driveGoal_[1];
        goal[10] = 1.0f - 0.3f * resonance;                             // peaks add level, so take some away
        for (std::size_t i = 0; i < goal.size(); ++i) {
            if (fresh_) ramps_[i].snap(goal[i]);
            else ramps_[i].to(goal[i], frames);
        }
        crossOver(type_ == FilterType::ladder || drive > 0.0f ? 1.0f : 0.0f, frames);
        fresh_ = false;
        saturator_.flushDenormals();
        for (auto& channel : state_)
            for (float& s : channel) s = std::abs(s) < 1.0e-15f ? 0.0f : s;     // before it turns into a denormal number
    }

    // Filters in place. `right` is null for a mono voice.
    void process(float* left, float* right, int n) noexcept {
        if (type_ == FilterType::ladder) {
            if (right) ladder<true>(left, right, n);
            else ladder<false>(left, right, n);
        } else {
            if (!driven_.silent()) saturate(left, right, n);
            if (steep_) {
                if (right) stateVariable<true, true>(left, right, n);
                else stateVariable<false, true>(left, right, n);
            } else {
                if (right) stateVariable<true, false>(left, right, n);
                else stateVariable<false, false>(left, right, n);
            }
        }
    }

private:
    static constexpr std::size_t kCoefficients = 11;

    // Coefficients of one state variable stage: three for the filter and the share of the band output.
    void stageGoal(float* goal, float g, float k) const noexcept {
        goal[0] = 1.0f / (1.0f + g * (g + k));
        goal[1] = g * goal[0];
        goal[2] = g * goal[1];
        goal[3] = type_ == FilterType::low ? 0.0f : type_ == FilterType::band ? std::sqrt(k) : -k;    // band: equal loudness at any width
    }

    template <bool Stereo, bool Steep>
    void stateVariable(float* left, float* right, int n) noexcept {
        const float direct = type_ == FilterType::high || type_ == FilterType::notch ? 1.0f : 0.0f;
        const float low = type_ == FilterType::low ? 1.0f : type_ == FilterType::high ? -1.0f : 0.0f;
        std::array<Ramp, kCoefficients> r = ramps_;
        auto s = state_;
        const auto stage = [&](float x, float* z, const Ramp* c) {
            const float v3 = x - z[1], v1 = c[0].value * z[0] + c[1].value * v3, v2 = z[1] + c[1].value * z[0] + c[2].value * v3;
            z[0] = 2.0f * v1 - z[0];
            z[1] = 2.0f * v2 - z[1];
            return direct * x + c[3].value * v1 + low * v2;
        };
        for (int i = 0; i < n; ++i) {
            for (std::size_t c = 0; c < (Steep ? 8u : 4u); ++c) r[c].next();
            const float level = r[10].next();
            float l = left[i], rr = Stereo ? right[i] : 0.0f;
            if constexpr (Steep) {
                l = stage(l, s[0].data() + 2, r.data() + 4);
                if constexpr (Stereo) rr = stage(rr, s[1].data() + 2, r.data() + 4);
            }
            left[i] = level * stage(l, s[0].data(), r.data());
            if constexpr (Stereo) right[i] = level * stage(rr, s[1].data(), r.data());
        }
        state_ = s;
        for (std::size_t c = 0; c < (Steep ? 8u : 4u); ++c) ramps_[c].value = r[c].value;
        ramps_[10].value = r[10].value;
    }

    // The saturator delays the sound a little, so it is crossed over to within a millisecond when it is needed.
    void crossOver(float goal, int frames) noexcept {
        if (driven_.silent()) saturator_.reset();
        if (fresh_ || std::abs(goal - driven_.value) < 1.0e-3f) driven_.snap(goal);
        else driven_.to(std::clamp(goal, driven_.value - 0.25f, driven_.value + 0.25f), frames);
    }
    void saturate(float* left, float* right, int n) noexcept {
        if (driven_.value == 1.0f && driven_.step == 0.0f) {
            saturator_.process(left, right, n, ramps_[8], ramps_[9]);
            return;
        }
        std::array<float, kTick> l, r;
        std::copy_n(left, n, l.begin());
        if (right) std::copy_n(right, n, r.begin());
        saturator_.process(l.data(), right ? r.data() : nullptr, n, ramps_[8], ramps_[9]);
        for (int i = 0; i < n; ++i) {
            const float mix = driven_.next();
            left[i] += mix * (l[static_cast<std::size_t>(i)] - left[i]);
            if (right) right[i] += mix * (r[static_cast<std::size_t>(i)] - right[i]);
        }
    }

    // Four one-pole stages with zero-delay feedback. The feedback is limited, which keeps the whistle in check
    // and lets loud sounds push the resonance back.
    template <bool Stereo>
    void ladder(float* left, float* right, int n) noexcept {
        Ramp unity;
        unity.snap(1.0f);
        saturator_.process(left, right, n, ramps_[8], unity);
        std::array<Ramp, kCoefficients> r = ramps_;
        auto s = state_;
        const int tap = steep_ ? 3 : 1;
        for (int i = 0; i < n; ++i) {
            const float g = r[0].next(), k = r[1].next(), out = r[9].next(), boost = 1.0f + 0.5f * k;      // some of the bass that resonance costs is given back
            const float h = 1.0f - g, gg = g * g, g4 = gg * gg, solve = 1.0f / (1.0f + k * g4);
            const auto run = [&](float x, float* z) {
                const float y4 = (g4 * x + h * (g * (gg * z[0] + g * z[1] + z[2]) + z[3])) * solve;
                const float back = std::clamp(k * y4, -1.5f, 1.5f);
                float y = x - back * (1.0f - (4.0f / 27.0f) * back * back), taps[4];
                for (int stage = 0; stage < 4; ++stage) {
                    const float v = g * (y - z[stage]);
                    y = v + z[stage];
                    z[stage] = y + v;
                    taps[stage] = y;
                }
                return taps[tap];
            };
            left[i] = out * run(boost * left[i], s[0].data());
            if constexpr (Stereo) right[i] = out * run(boost * right[i], s[1].data());
        }
        state_ = s;
        for (std::size_t c : {0u, 1u, 9u}) ramps_[c].value = r[c].value;
    }

    FilterType type_ = FilterType::low;
    bool steep_ = true, fresh_ = true;
    float drive_ = -1.0f;
    std::array<float, 2> driveGoal_{};
    std::array<Ramp, kCoefficients> ramps_{};           // 0-7 coefficients of the stages, 8 and 9 level in front of and behind the saturation, 10 output
    Ramp driven_;                                       // how much of the sound goes through the saturator
    Saturator saturator_;
    std::array<std::array<float, 4>, 2> state_{};       // per channel
};

// A gentle low pass over a whole instrument. At 20 kHz it is out of the way completely; on the way there
// and back the filtered and the original sound are mixed.
class ToneControl {
public:
    ToneControl() noexcept { filter_.configure(FilterType::low, false); }

    void tick(float hz, float sampleRate, bool silent) noexcept {
        const float goal = hz < 19900.0f ? 1.0f : 0.0f;
        if (silent || mix_.silent()) filter_.reset();
        if (silent || std::abs(goal - mix_.value) < 1.0e-3f) mix_.snap(goal);
        else mix_.to(std::clamp(goal, mix_.value - 0.1f, mix_.value + 0.1f), kTick);
        filter_.glideTo(hz, 0.0f, 0.0f, sampleRate, kTick);
    }
    void process(float* left, float* right, int n) noexcept {
        if (mix_.silent()) return;
        std::array<float, kTick> l, r;
        std::copy_n(left, n, l.begin());
        std::copy_n(right, n, r.begin());
        filter_.process(l.data(), r.data(), n);
        for (int i = 0; i < n; ++i) {
            const float mix = mix_.next();
            left[i] += mix * (l[static_cast<std::size_t>(i)] - left[i]);
            right[i] += mix * (r[static_cast<std::size_t>(i)] - right[i]);
        }
    }

private:
    VoiceFilter filter_;
    Ramp mix_;
};

}  // namespace bitlody::analog
