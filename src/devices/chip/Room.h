#pragma once
// A small, lively room around the drums: two diffusers per side feed four delay lines whose outputs
// are mixed back into each other. Dies away within half a second.
#include "dsp/DelayLine.h"
#include "dsp/Filters.h"

#include <array>
#include <cmath>
#include <cstddef>

namespace bitlody::chip {

class Room {
public:
    void prepare(double sampleRate) {           // allocates
        constexpr std::array<double, 4> kLineMs = {13.7, 17.3, 23.9, 29.3};
        constexpr std::array<double, 4> kDiffuserMs = {2.3, 5.1, 2.9, 4.3};
        constexpr double kSeconds = 0.45;       // time to die away (-60 dB)
        for (std::size_t i = 0; i < lines_.size(); ++i) {
            lineLength_[i] = static_cast<int>(kLineMs[i] * 0.001 * sampleRate);
            lines_[i].resize(lineLength_[i] + 1);
            feedback_[i] = static_cast<float>(std::pow(10.0, -3.0 * kLineMs[i] * 0.001 / kSeconds));
            damping_[i].setLowpass(5500.0, sampleRate);
            diffuserLength_[i] = static_cast<int>(kDiffuserMs[i] * 0.001 * sampleRate);
            diffusers_[i].resize(diffuserLength_[i] + 1);
        }
        for (auto& f : lowCut_) f.setLowpass(180.0, sampleRate);    // no room for the low end
        reset();
    }
    void reset() noexcept {
        for (auto& l : lines_) l.clear();
        for (auto& d : diffusers_) d.clear();
        for (auto& d : damping_) d.reset();
        for (auto& f : lowCut_) f.reset();
    }

    struct Out { float left, right; };
    // Only the sound of the room, without the input.
    Out process(float left, float right) noexcept {
        const float a = diffuse(1, diffuse(0, lowCut_[0].high(left))), b = diffuse(3, diffuse(2, lowCut_[1].high(right)));
        std::array<float, 4> x;
        float sum = 0.0f;
        for (std::size_t i = 0; i < x.size(); ++i) {
            x[i] = feedback_[i] * damping_[i].low(lines_[i].at(lineLength_[i]));
            sum += x[i];
        }
        // Householder matrix: every line feeds all others and no energy is lost.
        for (std::size_t i = 0; i < x.size(); ++i) lines_[i].push(dsp::flush((i % 2 == 0 ? a : b) + x[i] - 0.5f * sum));
        return {x[0] + 0.7f * x[2] - 0.3f * x[3], x[1] + 0.7f * x[3] - 0.3f * x[2]};
    }

private:
    float diffuse(std::size_t i, float x) noexcept {
        constexpr float kAmount = 0.6f;
        const float delayed = diffusers_[i].at(diffuserLength_[i]), y = delayed - kAmount * x;
        diffusers_[i].push(dsp::flush(x + kAmount * y));
        return y;
    }

    std::array<dsp::DelayLine, 4> lines_, diffusers_;
    std::array<int, 4> lineLength_{1, 1, 1, 1}, diffuserLength_{1, 1, 1, 1};
    std::array<float, 4> feedback_{};
    std::array<dsp::OnePole, 4> damping_;
    std::array<dsp::OnePole, 2> lowCut_;
};

}  // namespace bitlody::chip
