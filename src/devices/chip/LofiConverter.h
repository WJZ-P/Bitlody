#pragma once
// The converter of an old sampler: holds each value for a while and rounds it to a few bits. The
// staircase it draws has band-limited edges, so it sounds like the machine and not like aliasing.
#include "devices/chip/Blep.h"

#include <cmath>

namespace bitlody::chip {

class LofiConverter {
public:
    void clear() noexcept { out_.clear(); held_ = last_ = 0.0f; }

    // Converts n (<= StepBuffer::kMaxRun) samples in place, BlepTable::kDelay samples late.
    // `phase` is the position between two conversions; returns where it ends, so that two channels can
    // run in step. `step` is the converter rate per sample (1 = no holding), bits 16 = no rounding.
    // blep null: the plain, aliasing staircase.
    double process(float* x, int n, double phase, double step, int bits, const BlepTable* blep) noexcept {
        const float levels = std::exp2(static_cast<float>(bits - 1)) / kFullScale;
        const auto rounded = [&](float v) { return bits >= 16 ? v : std::floor(v * levels + 0.5f) / levels; };
        for (int i = 0; i < n; ++i) {
            if (step >= 1.0) {
                held_ = rounded(x[i]);
            } else if ((phase += step) >= 1.0) {
                phase -= 1.0;
                const auto ago = static_cast<float>(phase / step);
                const float next = rounded(x[i] + (last_ - x[i]) * ago);
                if (blep) out_.jump(*blep, i, next - held_, ago);
                held_ = next;
            }
            last_ = x[i];
            out_.level(i, held_);
        }
        out_.take(x, n);
        return phase;
    }

private:
    static constexpr float kFullScale = 0.5f;       // the level that uses all bits
    StepBuffer out_;
    float held_ = 0.0f, last_ = 0.0f;
};

}  // namespace bitlody::chip
