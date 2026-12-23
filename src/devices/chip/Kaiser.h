#pragma once
// Window for designing filter kernels. Slow; for building tables only.
#include <algorithm>
#include <cmath>

namespace bitlody::chip {

// Kaiser window at x = -1..1, 1 in the middle. Larger beta: wider transition, less leakage.
inline double kaiser(double x, double beta) noexcept {
    const auto bessel0 = [](double v) {
        double sum = 1.0, term = 1.0;
        for (int k = 1; k < 40; ++k) {
            term *= (v / (2.0 * k)) * (v / (2.0 * k));
            sum += term;
        }
        return sum;
    };
    return bessel0(beta * std::sqrt(std::max(0.0, 1.0 - x * x))) / bessel0(beta);
}

}  // namespace bitlody::chip
