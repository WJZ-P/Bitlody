#pragma once
// Measurements for the sound tests, in double precision and independent of the code under test.
#include "Rig.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <numbers>
#include <utility>
#include <vector>

namespace bitlody::testing {

inline void fft(std::vector<std::complex<double>>& a) {
    const std::size_t n = a.size();
    for (std::size_t i = 1, j = 0; i < n; ++i) {
        std::size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (std::size_t length = 2; length <= n; length <<= 1) {
        const std::complex<double> root = std::polar(1.0, -2.0 * std::numbers::pi / static_cast<double>(length));
        std::vector<std::complex<double>> twiddle(length / 2);
        std::complex<double> w = 1.0;
        for (auto& t : twiddle) { t = w; w *= root; }
        for (std::size_t i = 0; i < n; i += length)
            for (std::size_t k = 0; k < length / 2; ++k) {
                const auto u = a[i + k], v = a[i + k + length / 2] * twiddle[k];
                a[i + k] = u + v;
                a[i + k + length / 2] = u - v;
            }
    }
}

// Blackman-Harris: side lobes 92 dB down, main lobe 4 bins to each side.
inline double window(std::size_t i, std::size_t n) {
    const double x = 2.0 * std::numbers::pi * static_cast<double>(i) / static_cast<double>(n);
    return 0.35875 - 0.48829 * std::cos(x) + 0.14128 * std::cos(2.0 * x) - 0.01168 * std::cos(3.0 * x);
}

// Amplitude spectrum: a sine of amplitude 1 reads 1. `size` must be a power of two.
inline std::vector<double> spectrum(const std::vector<float>& x, std::size_t start, std::size_t size) {
    std::vector<std::complex<double>> a(size);
    for (std::size_t i = 0; i < size; ++i) a[i] = start + i < x.size() ? x[start + i] * window(i, size) : 0.0;
    fft(a);
    std::vector<double> m(size / 2 + 1);
    for (std::size_t i = 0; i < m.size(); ++i) m[i] = std::abs(a[i]) * 2.0 / (0.35875 * static_cast<double>(size));
    return m;
}

// Amplitude of the partial at exactly `hz`; a sine of amplitude 1 reads 1. Others have to be 4 / windowSeconds Hz away.
inline double amplitudeAt(const std::vector<float>& x, double sampleRate, double hz, double from, double windowSeconds) {
    const auto start = static_cast<std::size_t>(from * sampleRate), n = static_cast<std::size_t>(windowSeconds * sampleRate);
    std::complex<double> sum = 0.0;
    double weight = 0.0;
    for (std::size_t i = 0; i < n && start + i < x.size(); ++i) {
        const double w = window(i, n);
        sum += static_cast<double>(x[start + i]) * w * std::polar(1.0, -2.0 * std::numbers::pi * hz * static_cast<double>(i) / sampleRate);
        weight += w;
    }
    return 2.0 * std::abs(sum) / weight;
}

// Frequency of the partial near `expected`, from how far its phase moves between two windows.
inline double frequencyNear(const std::vector<float>& x, double sampleRate, double expected, double from, double windowSeconds) {
    const auto start = static_cast<std::size_t>(from * sampleRate), n = static_cast<std::size_t>(windowSeconds * sampleRate);
    double f = expected;
    for (int pass = 0; pass < 3; ++pass) {      // the second pass centres the window on the result of the first
        const auto hop = static_cast<std::size_t>(std::min(windowSeconds, 6.0 / expected) * sampleRate);
        const auto project = [&](std::size_t at) {
            std::complex<double> sum = 0.0;
            for (std::size_t i = 0; i < n && at + i < x.size(); ++i)
                sum += static_cast<double>(x[at + i]) * window(i, n) * std::polar(1.0, -2.0 * std::numbers::pi * f * static_cast<double>(at + i) / sampleRate);
            return sum;
        };
        const double turn = std::arg(project(start + hop) * std::conj(project(start)));
        f += turn / (2.0 * std::numbers::pi * static_cast<double>(hop) / sampleRate);
    }
    return f;
}
inline double centsBetween(double hz, double reference) { return 1200.0 * std::log2(hz / reference); }
inline double noteHz(double pitch) { return 440.0 * std::exp2((pitch - 69.0) / 12.0); }

// Loudest level (dB relative to the fundamental) that is not a harmonic of `hz`, between lowHz and highHz.
inline double worstAlias(const std::vector<float>& x, double sampleRate, double hz, double lowHz, double highHz, std::size_t size = 65536) {
    const auto m = spectrum(x, x.size() - size, size);
    const double bin = sampleRate / static_cast<double>(size);
    double fundamental = 0.0, alias = 0.0;
    for (std::size_t i = 0; i < m.size(); ++i) {
        const double f = static_cast<double>(i) * bin, harmonic = std::max(1.0, std::round(f / hz)) * hz;
        if (std::abs(f - hz) < 6.0 * bin) fundamental = std::max(fundamental, m[i]);
        if (f >= lowHz && f <= highHz && std::abs(f - harmonic) > 8.0 * bin) alias = std::max(alias, m[i]);
    }
    return toDb(alias / fundamental);
}

// Amplitude-weighted mean frequency, a measure of brightness.
inline double centroid(const std::vector<float>& x, double sampleRate, double from, std::size_t size = 32768) {
    const auto m = spectrum(x, static_cast<std::size_t>(from * sampleRate), size);
    double sum = 0.0, weighted = 0.0;
    for (std::size_t i = 1; i < m.size(); ++i) {
        const double f = static_cast<double>(i) * sampleRate / static_cast<double>(size);
        if (f < 20.0) continue;
        sum += m[i];
        weighted += m[i] * f;
    }
    return sum > 0.0 ? weighted / sum : 0.0;
}

}  // namespace bitlody::testing
