#pragma once
// Shapes and note values of low frequency oscillators.
#include "dsp/Oscillator.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <string>
#include <vector>

namespace bitlody::analog {

enum class LfoShape { sine, triangle, sawUp, sawDown, square, steps, drift };

inline std::vector<std::string> lfoShapeNames() { return {"sine", "triangle", "saw up", "saw down", "square", "random steps", "random drift"}; }
inline std::vector<std::string> lfoShapeNamesZh() { return {"正弦", "三角", "上升锯齿", "下降锯齿", "方波", "随机阶梯", "随机漂移"}; }

// A random number -1..1 that belongs to a cycle, so that a song sounds the same each time it is played.
inline float cycleRandom(std::int64_t cycle, std::uint32_t seed) noexcept {
    std::uint32_t h = static_cast<std::uint32_t>(cycle) * 0x9E3779B1u ^ seed;
    h = (h ^ (h >> 15)) * 0x85EBCA77u;
    h = (h ^ (h >> 13)) * 0xC2B2AE3Du;
    h ^= h >> 16;
    return static_cast<float>(h) * (2.0f / 4294967296.0f) - 1.0f;
}

// Value -1..1 after `cycles` cycles. Sine and triangle start at zero and rise.
inline float lfoValue(LfoShape shape, double cycles, std::uint32_t seed) noexcept {
    const double whole = std::floor(cycles);
    const auto t = static_cast<float>(cycles - whole);
    switch (shape) {
        case LfoShape::sine: return std::sin(2.0f * std::numbers::pi_v<float> * t);
        case LfoShape::triangle: return t < 0.25f ? 4.0f * t : t < 0.75f ? 2.0f - 4.0f * t : 4.0f * t - 4.0f;
        case LfoShape::sawUp: return 2.0f * t - 1.0f;
        case LfoShape::sawDown: return 1.0f - 2.0f * t;
        case LfoShape::square: return t < 0.5f ? 1.0f : -1.0f;
        case LfoShape::steps: return cycleRandom(static_cast<std::int64_t>(whole), seed);
        case LfoShape::drift: {
            const float a = cycleRandom(static_cast<std::int64_t>(whole), seed), b = cycleRandom(static_cast<std::int64_t>(whole) + 1, seed);
            return a + (b - a) * t * t * (3.0f - 2.0f * t);
        }
    }
    return 0.0f;
}

// Length of one cycle when an LFO follows the tempo.
struct NoteValue { const char* name; double beats; };
inline constexpr std::array<NoteValue, 16> kNoteValues = {{
    {"4/1", 16.0}, {"2/1", 8.0}, {"1/1", 4.0}, {"1/2.", 3.0}, {"1/2", 2.0}, {"1/2T", 4.0 / 3.0}, {"1/4.", 1.5}, {"1/4", 1.0},
    {"1/4T", 2.0 / 3.0}, {"1/8.", 0.75}, {"1/8", 0.5}, {"1/8T", 1.0 / 3.0}, {"1/16.", 0.375}, {"1/16", 0.25}, {"1/16T", 1.0 / 6.0}, {"1/32", 0.125}}};

inline std::vector<std::string> noteValueNames() {
    std::vector<std::string> names;
    for (const auto& v : kNoteValues) names.emplace_back(v.name);
    return names;
}

}  // namespace bitlody::analog
