#pragma once
#include <algorithm>
#include <cmath>

namespace bitlody::dsp {

// ADSR with exponential segments, like analog envelopes. Times in milliseconds; a time is how long a
// full-scale segment takes. Retriggering starts from the current level, so it never clicks.
class Adsr {
public:
    void prepare(double sampleRate) noexcept { rate_ = sampleRate; }
    void set(float attackMs, float decayMs, float sustain, float releaseMs) noexcept {
        attack_ = coefficient(attackMs, 0.3);          // near-linear rise
        decay_ = coefficient(decayMs, 0.0001);
        release_ = coefficient(releaseMs, 0.0001);
        sustain_ = std::clamp(sustain, 0.0f, 1.0f);
    }
    void noteOn() noexcept { stage_ = Stage::attack; }
    void noteOff() noexcept { if (stage_ != Stage::idle) stage_ = Stage::release; }
    void kill() noexcept { stage_ = Stage::idle; level_ = 0.0f; }
    bool active() const noexcept { return stage_ != Stage::idle; }
    bool releasing() const noexcept { return stage_ == Stage::release; }
    float level() const noexcept { return level_; }

    float next() noexcept {
        switch (stage_) {
            case Stage::idle: return 0.0f;
            case Stage::attack:
                level_ += (1.3f - level_) * attack_;
                if (level_ >= 1.0f) { level_ = 1.0f; stage_ = Stage::decay; }
                break;
            case Stage::decay:
                level_ += (sustain_ - 0.0001f - level_) * decay_;
                if (level_ <= sustain_) { level_ = sustain_; stage_ = sustain_ > 0.0f ? Stage::sustain : Stage::idle; }
                break;
            case Stage::sustain: level_ += (sustain_ - level_) * 0.002f; break;   // follows knob changes
            case Stage::release:
                level_ += (-0.0001f - level_) * release_;
                if (level_ <= 0.0f) { level_ = 0.0f; stage_ = Stage::idle; }
                break;
        }
        return level_;
    }

private:
    enum class Stage { idle, attack, decay, sustain, release };
    float coefficient(float ms, double overshoot) const noexcept {
        const double n = std::max(1.0, static_cast<double>(ms) * 0.001 * rate_);
        return static_cast<float>(1.0 - std::exp(-std::log((1.0 + overshoot) / overshoot) / n));
    }
    double rate_ = 48000.0;
    float attack_ = 1, decay_ = 1, sustain_ = 1, release_ = 1, level_ = 0;
    Stage stage_ = Stage::idle;
};

}  // namespace bitlody::dsp
