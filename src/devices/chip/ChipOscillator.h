#pragma once
// The sound sources of early game consoles: pulse, 4-bit staircase triangle, saw, shift register
// noise with a long and a short period, and a drawn wave of 32 steps. Output is mono, about -1..1.
#include "devices/chip/Blep.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace bitlody::chip {

enum class ChipWave { pulse, triangle, saw, noise, shortNoise, table };

inline constexpr int kWaveSteps = 32;
using WaveTable = std::array<float, static_cast<std::size_t>(kWaveSteps)>;   // -1..1

class ChipOscillator {
public:
    struct Settings {
        ChipWave wave = ChipWave::pulse;        // to change it, fade out and call start()
        double hz = 440.0;
        double sampleRate = 48000.0;
        float width = 0.5f;                     // pulse only, 0..1
        const WaveTable* table = nullptr;       // drawn wave only
        const BlepTable* blep = nullptr;        // null: plain jumps, which alias like cheap hardware
    };

    // Forgets everything. `phase` is a fraction of a period in 1/2^32, `seed` starts the noise.
    void start(std::uint32_t phase, std::uint32_t seed) noexcept {
        phase_ = phase;
        shift_ = (seed & 0x7FFFu) != 0 ? seed & 0x7FFFu : 0x7FFFu;
        level_ = mean_ = 0.0f;
        fresh_ = true;
        out_.clear();
    }

    // Writes n (<= StepBuffer::kMaxRun) samples.
    void render(const Settings& s, float* out, int n) noexcept {
        switch (s.wave) {
            case ChipWave::pulse: pulse(s, n); break;
            case ChipWave::triangle: steps(s, triangleTable(), n); break;
            case ChipWave::table: steps(s, s.table ? *s.table : triangleTable(), n); break;
            case ChipWave::saw: saw(s, n); break;
            case ChipWave::noise: noise(s, kNoiseClocks, 1, n); break;
            case ChipWave::shortNoise: noise(s, kShortPeriod, 6, n); break;
        }
        out_.take(out, n);
    }

    // 15 14 .. 1 0 0 1 .. 14 15, the triangle of the NES.
    static const WaveTable& triangleTable() noexcept {
        static constexpr WaveTable table = [] {
            WaveTable t{};
            for (int i = 0; i < kWaveSteps; ++i) t[static_cast<std::size_t>(i)] = static_cast<float>(i < 16 ? 15 - i : i - 16) / 7.5f - 1.0f;
            return t;
        }();
        return table;
    }

    static constexpr int kNoiseClocks = 32;            // shift register clocks per period of the played note
    static constexpr int kShortPeriod = 93;            // the short noise repeats after 93 clocks, so it plays in tune

private:
    static constexpr double kCycle = 4294967296.0;     // 2^32

    static std::uint32_t increment(const Settings& s) noexcept { return static_cast<std::uint32_t>(std::clamp(s.hz / s.sampleRate, 1.0e-7, 0.49) * kCycle); }

    // Where the waveform stands before the first sample. The first level of a note is no jump: the
    // amplitude envelope starts from silence.
    void begin(const Settings& s, float level) noexcept {
        if (fresh_) level_ = level;
        else if (level != level_) jumpTo(s, 0, level, 0.0f);    // the wave was redrawn
        fresh_ = false;
    }
    void jumpTo(const Settings& s, int i, float level, float ago) noexcept {
        if (s.blep && level != level_) out_.jump(*s.blep, i, level - level_, ago);
        level_ = level;
    }

    void pulse(const Settings& s, int n) noexcept {
        const std::uint32_t inc = increment(s);
        const float perSample = 1.0f / static_cast<float>(inc);
        const auto edge = static_cast<std::uint32_t>(std::clamp(static_cast<double>(s.width), 0.01, 0.99) * kCycle);
        const float mean = 2.0f * s.width - 1.0f;       // removed, so that a new width does not thump
        if (fresh_) { mean_ = mean; begin(s, phase_ < edge ? 1.0f : -1.0f); }
        for (int i = 0; i < n; ++i) {
            phase_ += inc;
            const bool wrapped = phase_ < inc;
            if (level_ > 0.0f && (wrapped || phase_ >= edge)) jumpTo(s, i, -1.0f, static_cast<float>(phase_ - edge) * perSample);
            if (wrapped) {
                jumpTo(s, i, 1.0f, static_cast<float>(phase_) * perSample);
                if (phase_ >= edge) jumpTo(s, i, -1.0f, static_cast<float>(phase_ - edge) * perSample);
            }
            const float gap = mean - mean_;
            mean_ = std::abs(gap) < 1.0e-6f ? mean : mean_ + 0.02f * gap;
            out_.level(i, level_ - mean_);
        }
    }

    void steps(const Settings& s, const WaveTable& table, int n) noexcept {
        const std::uint32_t inc = increment(s);
        const float perSample = 1.0f / static_cast<float>(inc);
        begin(s, table[phase_ >> 27]);
        for (int i = 0; i < n; ++i) {
            const std::uint32_t before = phase_ >> 27;
            phase_ += inc;
            for (std::uint32_t k = ((phase_ >> 27) - before) & 31u; k-- > 0;) {     // high notes pass several steps at once
                const std::uint32_t step = ((phase_ >> 27) - k) & 31u;
                jumpTo(s, i, table[step], static_cast<float>(phase_ - (step << 27)) * perSample);
            }
            out_.level(i, level_);
        }
    }

    void saw(const Settings& s, int n) noexcept {
        const std::uint32_t inc = increment(s);
        const float perSample = 1.0f / static_cast<float>(inc);
        for (int i = 0; i < n; ++i) {
            phase_ += inc;
            if (phase_ < inc && s.blep) out_.jump(*s.blep, i, -2.0f, static_cast<float>(phase_) * perSample);
            out_.level(i, static_cast<float>(phase_) * (2.0f / 4294967296.0f) - 1.0f);
        }
    }

    // A 15-bit shift register whose feedback comes from bit 0 and bit `tap`; bit 0 is the output.
    void noise(const Settings& s, int clocksPerPeriod, int tap, int n) noexcept {
        constexpr std::uint32_t kClock = 1u << 27;
        if (fresh_ && tap == 6) shift_ = 0x7FFFu;        // some other states lead to a shorter melody
        begin(s, (shift_ & 1u) != 0 ? 1.0f : -1.0f);
        const auto inc = static_cast<std::uint32_t>(std::clamp(s.hz * clocksPerPeriod / s.sampleRate, 1.0e-6, 15.9) * kClock);
        const float perSample = 1.0f / static_cast<float>(inc);
        phase_ &= kClock - 1u;
        for (int i = 0; i < n; ++i) {
            phase_ += inc;
            std::uint32_t clocks = phase_ >> 27;
            phase_ &= kClock - 1u;
            while (clocks > 0) {
                --clocks;
                shift_ = (shift_ >> 1) | (((shift_ ^ (shift_ >> tap)) & 1u) << 14);
                jumpTo(s, i, (shift_ & 1u) != 0 ? 1.0f : -1.0f, static_cast<float>(phase_ + (clocks << 27)) * perSample);
            }
            out_.level(i, level_);
        }
    }

    StepBuffer out_;
    std::uint32_t phase_ = 0, shift_ = 0x7FFFu;
    float level_ = 0.0f, mean_ = 0.0f;
    bool fresh_ = true;
};

}  // namespace bitlody::chip
