#include "devices/chip/Blep.h"

#include "devices/chip/Kaiser.h"

#include <cmath>
#include <cstddef>
#include <numbers>
#include <vector>

namespace bitlody::chip {

const BlepTable& BlepTable::instance() {
    static const BlepTable table;
    return table;
}

BlepTable::BlepTable() {
    // Impulse response of the low-pass: at 48 kHz flat to 15 kHz, -4 dB at 20 kHz, below -75 dB from
    // 28 kHz on, so that what still folds back lands above 20 kHz. Its running sum is the step.
    constexpr double kCutoff = 0.435, kBeta = 7.5;      // cutoff in units of the sample rate
    constexpr int kFine = 32;                           // integration steps per phase
    constexpr double kStep = 1.0 / (kPhases * kFine);
    const auto impulse = [&](double t) {
        const double x = 2.0 * std::numbers::pi * kCutoff * t;
        return (std::abs(x) < 1.0e-9 ? 1.0 : std::sin(x) / x) * kaiser(2.0 * t / kTaps, kBeta);
    };
    std::vector<double> step(static_cast<std::size_t>(kTaps * kPhases + 1), 0.0);
    double sum = 0.0;
    for (std::size_t i = 1; i < step.size(); ++i) {
        const double from = static_cast<double>(i - 1) / kPhases - kTaps / 2.0;
        for (int k = 0; k < kFine; ++k) sum += impulse(from + (k + 0.5) * kStep);
        step[i] = sum;
    }
    for (int row = 0; row <= kPhases; ++row)
        for (int k = 0; k < kTaps; ++k)     // tap k lies k - kDelay samples after the sample that follows the jump
            rows_[static_cast<std::size_t>(row * kTaps + k)] = static_cast<float>(step[static_cast<std::size_t>(k * kPhases + row)] / sum - (k >= kDelay ? 1.0 : 0.0));
}

}  // namespace bitlody::chip
