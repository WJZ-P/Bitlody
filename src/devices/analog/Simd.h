#pragma once
// Four floats at a time, for the few inner loops that compilers leave scalar: sums (floating point must
// keep its order) and, with MSVC on x64, anything that multiplies 32-bit integers.
#include <cmath>
#include <cstdint>

#if defined(__aarch64__) || defined(_M_ARM64)
#define BITLODY_ANALOG_NEON 1
#include <arm_neon.h>
#elif defined(__SSE2__) || defined(_M_X64)
#define BITLODY_ANALOG_SSE2 1
#include <emmintrin.h>
#endif

namespace bitlody::analog {

#if defined(BITLODY_ANALOG_NEON)

struct F4 {
    float32x4_t v;
    static F4 all(float x) noexcept { return {vdupq_n_f32(x)}; }
    static F4 load(const float* p) noexcept { return {vld1q_f32(p)}; }
    static F4 pair(float a, float b) noexcept {             // a b a b
        const float32x2_t p = vset_lane_f32(b, vdup_n_f32(a), 1);
        return {vcombine_f32(p, p)};
    }
    static F4 pairs(float a, float b) noexcept { return {vcombine_f32(vdup_n_f32(a), vdup_n_f32(b))}; }     // a a b b
    void store(float* p) const noexcept { vst1q_f32(p, v); }
    float sum() const noexcept { return vaddvq_f32(v); }
    F4 abs() const noexcept { return {vabsq_f32(v)}; }
    F4 withSignOf(F4 s) const noexcept { return {vbslq_f32(vdupq_n_u32(0x80000000u), s.v, v)}; }
};
inline F4 operator+(F4 a, F4 b) noexcept { return {vaddq_f32(a.v, b.v)}; }
inline F4 operator-(F4 a, F4 b) noexcept { return {vsubq_f32(a.v, b.v)}; }
inline F4 operator*(F4 a, F4 b) noexcept { return {vmulq_f32(a.v, b.v)}; }
inline F4 operator/(F4 a, F4 b) noexcept { return {vdivq_f32(a.v, b.v)}; }
inline F4 mulAdd(F4 a, F4 b, F4 c) noexcept { return {vfmaq_f32(c.v, a.v, b.v)}; }      // a * b + c
inline F4 squareRoot(F4 a) noexcept { return {vsqrtq_f32(a.v)}; }
inline F4 shifted(F4 a, F4 b) noexcept { return {vextq_f32(a.v, b.v, 2)}; }             // the second half of a, then the first half of b

struct U4 {
    uint32x4_t v;
    static U4 ramp(std::uint32_t start, std::uint32_t step) noexcept {
        const std::uint32_t x[4] = {start, start + step, start + 2u * step, start + 3u * step};
        return {vld1q_u32(x)};
    }
    void advance(std::uint32_t step) noexcept { v = vaddq_u32(v, vdupq_n_u32(step)); }
    F4 bipolar() const noexcept { return {vcvtq_n_f32_s32(vreinterpretq_s32_u32(v), 31)}; }
};

#elif defined(BITLODY_ANALOG_SSE2)

struct F4 {
    __m128 v;
    static F4 all(float x) noexcept { return {_mm_set1_ps(x)}; }
    static F4 load(const float* p) noexcept { return {_mm_loadu_ps(p)}; }
    static F4 pair(float a, float b) noexcept { return {_mm_setr_ps(a, b, a, b)}; }
    static F4 pairs(float a, float b) noexcept { return {_mm_setr_ps(a, a, b, b)}; }
    void store(float* p) const noexcept { _mm_storeu_ps(p, v); }
    float sum() const noexcept {
        const __m128 pairs = _mm_add_ps(v, _mm_movehl_ps(v, v));
        return _mm_cvtss_f32(_mm_add_ss(pairs, _mm_shuffle_ps(pairs, pairs, 1)));
    }
    F4 abs() const noexcept { return {_mm_andnot_ps(_mm_set1_ps(-0.0f), v)}; }
    F4 withSignOf(F4 s) const noexcept {
        const __m128 sign = _mm_set1_ps(-0.0f);
        return {_mm_or_ps(_mm_andnot_ps(sign, v), _mm_and_ps(sign, s.v))};
    }
};
inline F4 operator+(F4 a, F4 b) noexcept { return {_mm_add_ps(a.v, b.v)}; }
inline F4 operator-(F4 a, F4 b) noexcept { return {_mm_sub_ps(a.v, b.v)}; }
inline F4 operator*(F4 a, F4 b) noexcept { return {_mm_mul_ps(a.v, b.v)}; }
inline F4 operator/(F4 a, F4 b) noexcept { return {_mm_div_ps(a.v, b.v)}; }
inline F4 mulAdd(F4 a, F4 b, F4 c) noexcept { return {_mm_add_ps(_mm_mul_ps(a.v, b.v), c.v)}; }
inline F4 squareRoot(F4 a) noexcept { return {_mm_sqrt_ps(a.v)}; }
inline F4 shifted(F4 a, F4 b) noexcept { return {_mm_shuffle_ps(a.v, b.v, _MM_SHUFFLE(1, 0, 3, 2))}; }

struct U4 {
    __m128i v;
    static U4 ramp(std::uint32_t start, std::uint32_t step) noexcept {
        return {_mm_setr_epi32(static_cast<int>(start), static_cast<int>(start + step), static_cast<int>(start + 2u * step), static_cast<int>(start + 3u * step))};
    }
    void advance(std::uint32_t step) noexcept { v = _mm_add_epi32(v, _mm_set1_epi32(static_cast<int>(step))); }
    F4 bipolar() const noexcept { return {_mm_mul_ps(_mm_cvtepi32_ps(v), _mm_set1_ps(1.0f / 2147483648.0f))}; }
};

#else

struct F4 {
    float v[4];
    static F4 all(float x) noexcept { return {{x, x, x, x}}; }
    static F4 load(const float* p) noexcept { return {{p[0], p[1], p[2], p[3]}}; }
    static F4 pair(float a, float b) noexcept { return {{a, b, a, b}}; }
    static F4 pairs(float a, float b) noexcept { return {{a, a, b, b}}; }
    void store(float* p) const noexcept { for (int i = 0; i < 4; ++i) p[i] = v[i]; }
    float sum() const noexcept { return (v[0] + v[1]) + (v[2] + v[3]); }
    F4 abs() const noexcept { return {{std::abs(v[0]), std::abs(v[1]), std::abs(v[2]), std::abs(v[3])}}; }
    F4 withSignOf(F4 s) const noexcept { return {{std::copysign(v[0], s.v[0]), std::copysign(v[1], s.v[1]), std::copysign(v[2], s.v[2]), std::copysign(v[3], s.v[3])}}; }
};
inline F4 operator+(F4 a, F4 b) noexcept { return {{a.v[0] + b.v[0], a.v[1] + b.v[1], a.v[2] + b.v[2], a.v[3] + b.v[3]}}; }
inline F4 operator-(F4 a, F4 b) noexcept { return {{a.v[0] - b.v[0], a.v[1] - b.v[1], a.v[2] - b.v[2], a.v[3] - b.v[3]}}; }
inline F4 operator*(F4 a, F4 b) noexcept { return {{a.v[0] * b.v[0], a.v[1] * b.v[1], a.v[2] * b.v[2], a.v[3] * b.v[3]}}; }
inline F4 operator/(F4 a, F4 b) noexcept { return {{a.v[0] / b.v[0], a.v[1] / b.v[1], a.v[2] / b.v[2], a.v[3] / b.v[3]}}; }
inline F4 mulAdd(F4 a, F4 b, F4 c) noexcept { return a * b + c; }
inline F4 squareRoot(F4 a) noexcept { return {{std::sqrt(a.v[0]), std::sqrt(a.v[1]), std::sqrt(a.v[2]), std::sqrt(a.v[3])}}; }
inline F4 shifted(F4 a, F4 b) noexcept { return {{a.v[2], a.v[3], b.v[0], b.v[1]}}; }

struct U4 {
    std::uint32_t v[4];
    static U4 ramp(std::uint32_t start, std::uint32_t step) noexcept { return {{start, start + step, start + 2u * step, start + 3u * step}}; }
    void advance(std::uint32_t step) noexcept { for (auto& x : v) x += step; }
    F4 bipolar() const noexcept {
        F4 out{};
        for (int i = 0; i < 4; ++i) out.v[i] = static_cast<float>(static_cast<std::int32_t>(v[i])) * (1.0f / 2147483648.0f);
        return out;
    }
};

#endif

struct StereoSum { float left, right; };

// {0 + 2, 1 + 3}
inline StereoSum sumOfHalves(F4 a) noexcept {
#if defined(BITLODY_ANALOG_NEON)
    const float32x2_t s = vadd_f32(vget_low_f32(a.v), vget_high_f32(a.v));
    return {vget_lane_f32(s, 0), vget_lane_f32(s, 1)};
#elif defined(BITLODY_ANALOG_SSE2)
    const __m128 s = _mm_add_ps(a.v, _mm_movehl_ps(a.v, a.v));
    return {_mm_cvtss_f32(s), _mm_cvtss_f32(_mm_shuffle_ps(s, s, 1))};
#else
    return {a.v[0] + a.v[2], a.v[1] + a.v[3]};
#endif
}

// Dot products of one kernel with two channels.
inline StereoSum convolve(const float* kernelA, const float* kernelB, float blend, const float* left, const float* right, int taps) noexcept {
    const F4 t = F4::all(blend);
    F4 l = F4::all(0.0f), r = l;
    for (int i = 0; i < taps; i += 4) {
        const F4 a = F4::load(kernelA + i), k = mulAdd(F4::load(kernelB + i) - a, t, a);
        l = mulAdd(k, F4::load(left + i), l);
        r = mulAdd(k, F4::load(right + i), r);
    }
    return {l.sum(), r.sum()};
}
inline float convolve(const float* kernelA, const float* kernelB, float blend, const float* input, int taps) noexcept {
    const F4 t = F4::all(blend);
    F4 sum = F4::all(0.0f);
    for (int i = 0; i < taps; i += 4) {
        const F4 a = F4::load(kernelA + i), k = mulAdd(F4::load(kernelB + i) - a, t, a);
        sum = mulAdd(k, F4::load(input + i), sum);
    }
    return sum.sum();
}

}  // namespace bitlody::analog
