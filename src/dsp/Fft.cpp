#include "dsp/Fft.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>

namespace bitlody::dsp {

std::vector<float> hannWindow(int size) {
    std::vector<float> w(static_cast<std::size_t>(std::max(0, size)));
    for (std::size_t i = 0; i < w.size(); ++i)
        w[i] = static_cast<float>(0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * static_cast<double>(i) / size));
    return w;
}

Fft::Fft(int size) {
    size_ = kMinSize;
    while (size_ < size && size_ < kMaxSize) size_ *= 2;
    const auto n = static_cast<std::size_t>(size_);

    window_ = hannWindow(size_);
    for (auto& w : window_) w *= 4.0f / static_cast<float>(size_);   // a windowed sine of amplitude a sums to a * size / 4
    cos_.resize(n);
    sin_.resize(n);
    for (std::size_t k = 0; k < n; ++k) {
        const double angle = -2.0 * std::numbers::pi * static_cast<double>(k) / size_;
        cos_[k] = static_cast<float>(std::cos(angle));
        sin_[k] = static_cast<float>(std::sin(angle));
    }
    for (auto* v : {&aRe_, &aIm_, &bRe_, &bIm_}) v->resize(n / 2);
    windowed_.resize(n);
    re_.resize(n / 2 + 1);
    im_.resize(n / 2 + 1);
}

// The even samples become the real and the odd samples the imaginary part of a complex signal of half the
// length. That is transformed with the Stockham algorithm (radix 4, no bit reversal) and then separated.
void Fft::transform(const float* input, float* re, float* im) noexcept {
    const int half = size_ / 2;
    float *xr = aRe_.data(), *xi = aIm_.data(), *yr = bRe_.data(), *yi = bIm_.data();
    for (int i = 0; i < half; ++i) {
        xr[i] = input[2 * i];
        xi[i] = input[2 * i + 1];
    }

    int n = half, s = 1;   // s interleaved transforms of length n are left to do
    for (; n >= 4; n /= 4, s *= 4) {
        const int quarter = s * (n / 4);
        for (int p = 0; p < n / 4; ++p) {
            const int t = 2 * p * s;
            const float w1r = cos_[static_cast<std::size_t>(t)], w1i = sin_[static_cast<std::size_t>(t)];
            const float w2r = cos_[static_cast<std::size_t>(2 * t)], w2i = sin_[static_cast<std::size_t>(2 * t)];
            const float w3r = cos_[static_cast<std::size_t>(3 * t)], w3i = sin_[static_cast<std::size_t>(3 * t)];
            const float *ar = xr + s * p, *ai = xi + s * p, *br = ar + quarter, *bi = ai + quarter;
            const float *cr = br + quarter, *ci = bi + quarter, *dr = cr + quarter, *di = ci + quarter;
            float *r0 = yr + 4 * s * p, *i0 = yi + 4 * s * p, *r1 = r0 + s, *i1 = i0 + s, *r2 = r1 + s, *i2 = i1 + s, *r3 = r2 + s, *i3 = i2 + s;
            for (int q = 0; q < s; ++q) {
                const float sumR = ar[q] + cr[q], sumI = ai[q] + ci[q], difR = ar[q] - cr[q], difI = ai[q] - ci[q];
                const float bdR = br[q] + dr[q], bdI = bi[q] + di[q], jR = di[q] - bi[q], jI = br[q] - dr[q];
                const float oneR = difR - jR, oneI = difI - jI, twoR = sumR - bdR, twoI = sumI - bdI, threeR = difR + jR, threeI = difI + jI;
                r0[q] = sumR + bdR;
                i0[q] = sumI + bdI;
                r1[q] = w1r * oneR - w1i * oneI;
                i1[q] = w1r * oneI + w1i * oneR;
                r2[q] = w2r * twoR - w2i * twoI;
                i2[q] = w2r * twoI + w2i * twoR;
                r3[q] = w3r * threeR - w3i * threeI;
                i3[q] = w3r * threeI + w3i * threeR;
            }
        }
        std::swap(xr, yr);
        std::swap(xi, yi);
    }
    if (n == 2) {
        for (int q = 0; q < s; ++q) {
            yr[q] = xr[q] + xr[q + s];
            yi[q] = xi[q] + xi[q + s];
            yr[q + s] = xr[q] - xr[q + s];
            yi[q + s] = xi[q] - xi[q + s];
        }
        std::swap(xr, yr);
        std::swap(xi, yi);
    }

    re[0] = xr[0] + xi[0];
    re[half] = xr[0] - xi[0];
    im[0] = im[half] = 0.0f;
    for (int k = 1; k < half; ++k) {
        const float evenR = 0.5f * (xr[k] + xr[half - k]), evenI = 0.5f * (xi[k] - xi[half - k]);
        const float oddR = 0.5f * (xi[k] + xi[half - k]), oddI = 0.5f * (xr[half - k] - xr[k]);
        const float wr = cos_[static_cast<std::size_t>(k)], wi = sin_[static_cast<std::size_t>(k)];
        re[k] = evenR + wr * oddR - wi * oddI;
        im[k] = evenI + wr * oddI + wi * oddR;
    }
}

void Fft::spectrum(const float* input, float* magnitudes) noexcept {
    for (std::size_t i = 0; i < windowed_.size(); ++i) windowed_[i] = input[i] * window_[i];
    transform(windowed_.data(), re_.data(), im_.data());
    for (std::size_t k = 0; k < re_.size(); ++k) magnitudes[k] = std::sqrt(re_[k] * re_[k] + im_[k] * im_[k]);
    // Every other frequency also has a mirror image, which the window scaling accounts for.
    magnitudes[0] *= 0.5f;
    magnitudes[re_.size() - 1] *= 0.5f;
}

}  // namespace bitlody::dsp
