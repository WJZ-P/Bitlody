#pragma once
// Small parts shared by the chip synth, the FM synth and the drum machine. Audio thread only.
#include "devices/Device.h"
#include "dsp/Oscillator.h"
#include "dsp/Realtime.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <string>
#include <vector>

namespace bitlody::chip {

// Pitch, envelopes and modulation are updated once per tick, amplitudes run in straight lines in
// between. The ticks of a voice count from the start of its note, so a note sounds the same wherever
// the audio blocks begin and end.
inline constexpr int kTick = 16;

// Calls render(from, count) for the stretches between the events of a block and apply(event) at the
// exact frame of each event.
template <class Render, class Apply>
void splitAtEvents(const EventBuffer& events, int frames, Render&& render, Apply&& apply) noexcept {
    int done = 0;
    for (const Event& e : events) {
        const int at = std::clamp(static_cast<int>(e.frame), done, std::max(done, frames));
        if (at > done) render(done, at - done);
        done = at;
        apply(e);
    }
    if (frames > done) render(done, frames - done);
}

// One step of an exponential approach. Ends exactly on the target, so nothing creeps on as a denormal
// number. Returns whether the value moved.
inline bool approach(float& value, float target, float amount) noexcept {
    const float gap = target - value;
    if (gap == 0.0f) return false;
    const float next = value + gap * amount;
    value = std::abs(gap) < 1.0e-5f || next == value ? target : next;      // large numbers are too coarse for the last bit of the way
    return true;
}
// Amount per step for a time constant in seconds.
inline float approachAmount(double seconds, double stepsPerSecond) noexcept { return static_cast<float>(1.0 - std::exp(-1.0 / (seconds * stepsPerSecond))); }

// Pitch wheel, modulation wheel and pressure as they stand.
struct Controllers {
    float bend = 0.0f;                          // -1..1
    float wheel = 0.0f, pressure = 0.0f;        // 0..1

    void handle(const Event& e) noexcept {
        if (e.type == Event::Type::pitchBend) bend = std::clamp(e.value, -1.0f, 1.0f);
        else if (e.type == Event::Type::pressure) pressure = std::clamp(e.value, 0.0f, 1.0f);
        else if (e.type == Event::Type::control && e.pitch == 1) wheel = std::clamp(e.value, 0.0f, 1.0f);
        else if (e.type == Event::Type::control && e.pitch == 121) *this = {};      // "reset all controllers"
    }
    float modulation() const noexcept { return std::max(wheel, pressure); }
};

enum class PlayMode { poly, mono, legato };

// The pitch of a voice: jumps to each new note or slides there in a fixed time, evenly in semitones.
class Glide {
public:
    // A new note. `last` is the pitch of the latest note of the instrument (-1: none yet).
    void start(float pitch, float& last, float ticks, PlayMode mode, bool legato, bool sounding) noexcept {
        if (ticks >= 1.0f && last >= 0.0f && (legato || mode != PlayMode::legato)) {
            if (!sounding || mode == PlayMode::poly) now_ = last;
            step_ = (pitch - now_) / ticks;
        } else {
            now_ = pitch;
        }
        last = target_ = pitch;
    }
    float next() noexcept {
        if (now_ != target_) {
            now_ += step_;
            if (step_ >= 0.0f ? now_ >= target_ : now_ <= target_) now_ = target_;
        }
        return now_;
    }

private:
    float now_ = 60.0f, target_ = 60.0f, step_ = 0.0f;
};

enum class LfoWave { sine, triangle, square, saw, random };

// Slow oscillator for vibrato and tremolo. Starts with the note and may set in later.
class NoteLfo {
public:
    struct Settings {
        LfoWave wave = LfoWave::sine;
        double step = 0.0;                      // cycles per tick
        float delay = 0.0f, growth = 1.0f;      // ticks of silence, then depth gained per tick
        void set(double hz, double delaySeconds, double ticksPerSecond) noexcept {
            step = std::min(1.0, hz / ticksPerSecond);
            delay = static_cast<float>(delaySeconds * ticksPerSecond);
            growth = 1.0f / std::clamp(delay, 1.0f, static_cast<float>(0.3 * ticksPerSecond));      // sets in gently after a delay
        }
    };
    void start(std::uint32_t seed) noexcept {
        phase_ = 0.0;
        age_ = 0.0f;
        random_ = dsp::Random(seed);
        held_ = random_.bipolar();
    }
    float value() const noexcept { return value_; }     // -1..1
    float depth() const noexcept { return depth_; }     // 0..1, how far it has set in

    void next(const Settings& s) noexcept {
        const auto x = static_cast<float>(phase_);
        switch (s.wave) {
            case LfoWave::sine: value_ = std::sin(2.0f * std::numbers::pi_v<float> * x); break;
            case LfoWave::triangle: value_ = x < 0.25f ? 4.0f * x : x < 0.75f ? 2.0f - 4.0f * x : 4.0f * x - 4.0f; break;
            case LfoWave::square: value_ = x < 0.5f ? 1.0f : -1.0f; break;
            case LfoWave::saw: value_ = 1.0f - 2.0f * x; break;
            case LfoWave::random: value_ = held_; break;
        }
        phase_ += s.step;
        if (phase_ >= 1.0) {
            phase_ -= 1.0;
            held_ = random_.bipolar();
        }
        age_ += 1.0f;
        depth_ = std::clamp((age_ - s.delay) * s.growth, 0.0f, 1.0f);
    }

private:
    double phase_ = 0.0;
    float value_ = 0.0f, depth_ = 0.0f, held_ = 0.0f, age_ = 0.0f;
    dsp::Random random_;
};

// Fades a voice out and in again around changes that cannot be gradual, such as another waveform.
class Dip {
public:
    void prepare(double ticksPerSecond) noexcept { step_ = static_cast<float>(std::min(1.0, 750.0 / ticksPerSecond)); }    // 1.3 ms down, 1.3 ms up
    void reset() noexcept { gain_ = 1.0f; }
    float gain() const noexcept { return gain_; }       // for the end of this tick
    // Once per tick. True when the voice has become silent, so that the change can happen.
    bool step(bool wanted) noexcept {
        const bool silent = gain_ == 0.0f;
        gain_ = std::clamp(gain_ + (wanted ? -step_ : step_), 0.0f, 1.0f);
        return wanted && silent;
    }

private:
    float gain_ = 1.0f, step_ = 0.25f;
};

// sin(2 pi phase / 2^32), exact to -103 dB. The terms are grouped so that they can be computed side by side.
inline float fastSine(std::uint32_t phase) noexcept {
    const float t = static_cast<float>(static_cast<std::int32_t>(phase)) * (1.0f / 4294967296.0f);
    const float q = t * t;
    return (t * (0.25f - q)) * ((25.1321691f - 64.7927386f * q) + (q * q) * (66.2388759f - 32.6091678f * q));
}
// A phase shift in cycles (-8..8) as a fixed-point phase, which wraps around by itself.
inline std::uint32_t phaseShift(float cycles) noexcept { return static_cast<std::uint32_t>(static_cast<std::int32_t>(cycles * 268435456.0f)) << 4; }
// Cycles per sample as a fixed-point step, below half the sample rate.
inline std::uint32_t phaseStep(double cyclesPerSample) noexcept { return static_cast<std::uint32_t>(std::clamp(cyclesPerSample, 0.0, 0.49) * 4294967296.0); }

// Velocity 0..1 to gain; `sensitivity` 0 = every note at full level, 1 = square law.
inline float velocityGain(float velocity, float sensitivity) noexcept {
    const float v = std::clamp(velocity, 0.0f, 1.0f);
    return 1.0f - sensitivity * (1.0f - v * v);
}

// Tempo-synced step lengths. Entry 0 means that a rate in Hz applies instead.
inline constexpr std::array<double, 9> kSyncBeats = {0.0, 1.0, 0.5, 1.0 / 3.0, 0.25, 1.0 / 6.0, 0.125, 1.0 / 12.0, 0.0625};
inline std::vector<std::string> syncNames() { return {"free", "1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32", "1/32T", "1/64"}; }
inline std::vector<std::string> syncNamesZh() { return {"自由", "1/4", "1/8", "1/8 三连", "1/16", "1/16 三连", "1/32", "1/32 三连", "1/64"}; }
inline double syncedRate(int choice, double freeHz, double bpm) noexcept {
    const auto i = static_cast<std::size_t>(std::clamp(choice, 0, static_cast<int>(kSyncBeats.size()) - 1));
    return i == 0 ? freeHz : std::clamp(bpm, 10.0, 1000.0) / 60.0 / kSyncBeats[i];
}

// Level meters and oscilloscope of a device. Also notices when the device has fallen silent, so that
// idle instruments cost nothing.
class OutputMonitor {
public:
    void reset() noexcept { quietFrames_ = 0; }
    // Nothing has been heard for so long that the oscilloscope shows a flat line, too.
    bool asleep() const noexcept { return quietFrames_ >= static_cast<int>(ScopeBuffer::kSize); }

    // At the end of process().
    void publish(DeviceVisuals& visuals, const float* left, const float* right, int frames, int voices) noexcept {
        float peakL = 0.0f, peakR = 0.0f;
        for (int i = 0; i < frames; ++i) {
            peakL = std::max(peakL, std::abs(left[i]));
            peakR = std::max(peakR, std::abs(right[i]));
        }
        visuals.peakL.store(peakL, std::memory_order_relaxed);
        visuals.peakR.store(peakR, std::memory_order_relaxed);
        visuals.voices.store(voices, std::memory_order_relaxed);
        visuals.output.writeMono(left, right, frames);
        const bool quiet = voices == 0 && std::max(peakL, peakR) < 1.0e-6f;
        quietFrames_ = quiet ? std::min(quietFrames_ + frames, static_cast<int>(ScopeBuffer::kSize)) : 0;
    }

private:
    int quietFrames_ = 0;
};

}  // namespace bitlody::chip
