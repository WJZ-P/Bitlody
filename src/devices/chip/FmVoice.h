#pragma once
// One note of the FM synth: four sine-like operators that bend each other's phase, connected in one
// of eight ways, as in the YM2612 of the Sega Mega Drive. Used through dsp::VoicePool.
//
// Operators are computed one after the other for a run of samples, which compilers turn into vector
// code; only operator 1 needs its own last output (feedback) and runs sample by sample.
#include "devices/chip/Common.h"
#include "dsp/Envelope.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace bitlody::chip {

inline constexpr int kOperators = 4;
inline constexpr int kMaxOversampling = 2;

struct FmAlgorithm {
    std::array<std::uint8_t, kOperators> modulators;    // for each operator: bit k set = operator k + 1 bends its phase
    std::uint8_t carriers;                              // bit k set = operator k + 1 is heard
};
inline constexpr std::array<FmAlgorithm, 8> kFmAlgorithms = {{
    {{0, 1, 2, 4}, 8},      // 1 > 2 > 3 > 4
    {{0, 0, 3, 4}, 8},      // (1 + 2) > 3 > 4
    {{0, 0, 2, 5}, 8},      // (1 + (2 > 3)) > 4
    {{0, 1, 0, 6}, 8},      // ((1 > 2) + 3) > 4
    {{0, 1, 0, 4}, 10},     // 1 > 2, 3 > 4
    {{0, 1, 1, 1}, 14},     // 1 > (2 + 3 + 4)
    {{0, 1, 0, 0}, 14},     // 1 > 2, 3, 4
    {{0, 0, 0, 0}, 15},     // 1, 2, 3, 4
}};

enum class FmWave { sine, half, absolute, quarter };
enum class FmDac { clean, nineBit, coarse };

class FmVoice;

// What all voices share: the parameters of the device in the units the voices need.
struct FmPatch {
    struct Operator {
        float tune = 0.0f;                              // semitones above the note, or MIDI pitch when fixed
        float level = 0.0f;                             // 0..1, linear amplitude
        float levelScale = 0.0f;                        // dB per octave above C4
        float rateScale = 0.0f;                         // 1 = envelopes twice as fast per octave above C4
        float velocity = 0.0f;                          // sensitivity 0..1
        float attack = 1.0f, decay = 1000.0f, sustain = 1.0f, release = 200.0f;     // ms, sustain 0..1
        bool tremolo = false;
    };
    struct Shape {                                      // changing these needs a moment of silence
        int algorithm = 0;
        std::array<FmWave, kOperators> wave{};
        std::array<bool, kOperators> fixed{};
        friend bool operator==(const Shape& a, const Shape& b) noexcept { return a.algorithm == b.algorithm && a.wave == b.wave && a.fixed == b.fixed; }
    };

    int oversampling = 2;
    double sampleRate = 96000.0;                        // of the operators
    std::array<Operator, kOperators> op;
    Shape shape;
    std::uint32_t revision = 0;                         // counts parameter changes
    float smoothing = 0.1f, panSmoothing = 0.02f;       // approach() amounts per tick; panning moves in steps, so in smaller ones
    float tremoloStep = 0.2f;                           // most change of the tremolo per tick: a square LFO must not click
    float feedback = 0.0f;                              // cycles at full level of operator 1
    PlayMode mode = PlayMode::poly;
    float transpose = 0.0f, glideTicks = 0.0f;
    float sweep = 0.0f, sweepStep = 1.0f;
    NoteLfo::Settings lfo;
    float lfoPitch = 0.0f, lfoAmp = 0.0f;               // semitones; 0..1
    float bend = 0.0f, wheel = 0.0f;                    // semitones
    float spread = 0.0f;
    FmDac dac = FmDac::clean;

    // Written by the voices.
    float lastPitch = -1.0f;                            // of the latest note, -1 before the first
    const FmVoice* newest = nullptr;
};

// The waves of the OPL2 chip without their constant part, which would only move the loudspeaker.
template <FmWave W>
float fmShape(std::uint32_t phase) noexcept {
    const float s = fastSine(phase);
    if constexpr (W == FmWave::half) return std::max(s, 0.0f) - 0.3183099f;
    else if constexpr (W == FmWave::absolute) return std::abs(s) - 0.6366198f;
    else if constexpr (W == FmWave::quarter) return ((phase & 0x40000000u) != 0 ? 0.0f : std::abs(s)) - 0.3183099f;
    else return s;
}

class FmVoice {
public:
    static constexpr int kRun = kTick * kMaxOversampling;       // most samples per operator run

    void attach(FmPatch& patch) noexcept { patch_ = &patch; }
    void prepare(double sampleRate) noexcept {                  // of the device, not of the operators
        for (auto& e : envelopes_) e.prepare(sampleRate / kTick);
        dip_.prepare(sampleRate / kTick);
    }

    // ---- For VoicePool
    void start(int pitch, float velocity, bool legato) noexcept {
        FmPatch& p = *patch_;
        glide_.start(static_cast<float>(pitch), p.lastPitch, p.glideTicks, p.mode, legato, on_);
        key_ = static_cast<float>(pitch);
        stale_ = true;
        if (legato) return;                             // only the pitch moves; what has already died away stays silent

        p.newest = this;
        velocity_ = velocity;
        sweep_ = 1.0f;
        lfo_.start(0x51F0A3u + static_cast<std::uint32_t>(pitch) * 7919u);
        dying_ = false;
        if (!on_) {                                     // a stolen voice carries on from where it is, which cannot click
            on_ = fresh_ = true;
            ticksLeft_ = 0;
            phases_ = {};
            history_ = {};
            gains_ = {};
            for (auto& e : envelopes_) e.kill();
            dip_.reset();
            shape_ = p.shape;
        }
        refresh();
        if (fresh_) settle();
        for (auto& e : envelopes_) e.noteOn();
    }
    void release() noexcept {
        for (auto& e : envelopes_) e.noteOff();
    }
    void kill() noexcept { dying_ = on_; }
    bool active() const noexcept { return on_; }
    float loudness() const noexcept { return loudness_; }

    void silence() noexcept { on_ = dying_ = false; }   // at once, for reset()

    // ---- For the display
    float operatorLevel(int k) const noexcept { return on_ ? gains_[static_cast<std::size_t>(k)].to : 0.0f; }
    float lfo() const noexcept { return on_ ? lfo_.value() : 0.0f; }

    // Adds n * oversampling samples.
    void render(float* left, float* right, int n) noexcept {
        while (n > 0) {
            if (ticksLeft_ == 0) {
                tick();
                if (!on_) return;
                ticksLeft_ = kTick;
            }
            const int frames = std::min(n, ticksLeft_), count = frames * patch_->oversampling;
            run((kTick - ticksLeft_) * patch_->oversampling, count, left, right);
            left += count;
            right += count;
            n -= frames;
            ticksLeft_ -= frames;
        }
    }

private:
    static constexpr float kIndex = 2.0f;               // cycles a modulator at full level bends a phase: 4 pi radians
    static constexpr float kVoiceGain = 0.32f;          // leaves room for chords

    struct Line { float from = 0.0f, to = 0.0f; };      // level over one tick
    // The part of a line that a run covers. Counts from the start of the tick, so that rounding does not
    // depend on where a run begins: feedback would blow up the difference.
    struct Ramp {
        float from, step;
        int first;
        float at(int i) const noexcept { return from + step * static_cast<float>(first + i); }
    };
    using Buffer = std::array<float, kRun>;

    static bool carrier(const FmAlgorithm& a, std::size_t k) noexcept { return (a.carriers >> k & 1) != 0; }

    // What depends on the played note: level and speed of the envelopes.
    void refresh() noexcept {
        const FmPatch& p = *patch_;
        const float octaves = (key_ - 60.0f) / 12.0f;
        for (std::size_t k = 0; k < envelopes_.size(); ++k) {
            const auto& op = p.op[k];
            const float speed = std::exp2(-octaves * op.rateScale);
            envelopes_[k].set(op.attack * speed, op.decay * speed, op.sustain, op.release * speed);
            levelTarget_[k] = std::min(1.0f, op.level * velocityGain(velocity_, op.velocity) * std::exp2(octaves * op.levelScale / 6.0206f));
        }
        revision_ = p.revision;
        stale_ = false;
    }
    // Takes all smoothed values at once.
    void settle() noexcept {
        const FmPatch& p = *patch_;
        for (std::size_t k = 0; k < tune_.size(); ++k) { tune_[k] = p.op[k].tune; level_[k] = levelTarget_[k]; }
        feedback_ = p.feedback;
        lfoPitch_ = p.lfoPitch;
        lfoAmp_ = p.lfoAmp;
        wheel_ = p.wheel;
        bend_ = p.bend;
        spread_ = p.spread;
        retune();
        place();
    }
    void retune() noexcept {
        for (std::size_t k = 0; k < tune_.size(); ++k)
            factor_[k] = shape_.fixed[k] ? 440.0 * std::exp2((tune_[k] - 69.0) / 12.0) : std::exp2(tune_[k] / 12.0);
    }
    // Spreads the carriers: the first to the left, the last to the right.
    void place() noexcept {
        const auto& a = kFmAlgorithms[static_cast<std::size_t>(shape_.algorithm)];
        int count = 0;
        for (std::size_t k = 0; k < pan_.size(); ++k) count += carrier(a, k) ? 1 : 0;
        int index = 0;
        for (std::size_t k = 0; k < pan_.size(); ++k) {
            if (!carrier(a, k)) continue;
            const float pan = count > 1 ? spread_ * (2.0f * static_cast<float>(index++) / static_cast<float>(count - 1) - 1.0f) : 0.0f;
            const float gain = kVoiceGain / std::sqrt(static_cast<float>(count));
            pan_[k] = {gain * std::sqrt(1.0f - pan), gain * std::sqrt(1.0f + pan)};
        }
    }

    void tick() noexcept {
        const FmPatch& p = *patch_;
        if (dip_.step(dying_ || !(shape_ == p.shape))) {
            if (dying_) { silence(); return; }
            shape_ = p.shape;
            for (std::size_t k = 0; k < tune_.size(); ++k) {
                tune_[k] = p.op[k].tune;
                if (carrier(kFmAlgorithms[static_cast<std::size_t>(shape_.algorithm)], k)) gains_[k].to = 0.0f;     // it may have been a modulator at full level
            }
            retune();
            place();
        }
        if (stale_ || revision_ != p.revision) refresh();

        bool tuneMoved = false;
        for (std::size_t k = 0; k < tune_.size(); ++k) {
            if (shape_.fixed[k] == p.shape.fixed[k]) tuneMoved = approach(tune_[k], p.op[k].tune, p.smoothing) || tuneMoved;
            approach(level_[k], levelTarget_[k], p.smoothing);
        }
        if (tuneMoved) retune();
        if (approach(spread_, p.spread, p.panSmoothing)) place();
        approach(feedback_, p.feedback, p.smoothing);
        approach(lfoPitch_, p.lfoPitch, p.smoothing);
        approach(lfoAmp_, p.lfoAmp, p.smoothing);
        approach(wheel_, p.wheel, p.smoothing);
        approach(bend_, p.bend, p.smoothing);

        lfo_.next(p.lfo);
        float pitch = glide_.next() + p.transpose + bend_ + lfo_.value() * (lfoPitch_ * lfo_.depth() + wheel_);
        if (sweep_ > 0.0f) {
            pitch += p.sweep * sweep_;
            sweep_ -= p.sweepStep;
        }
        const double hz = 440.0 * std::exp2((static_cast<double>(pitch) - 69.0) / 12.0);
        const float tremolo = 1.0f - lfoAmp_ * lfo_.depth() * 0.5f * (1.0f - lfo_.value());
        tremolo_ = fresh_ ? tremolo : std::clamp(tremolo, tremolo_ - p.tremoloStep, tremolo_ + p.tremoloStep);
        fresh_ = false;

        const auto& a = kFmAlgorithms[static_cast<std::size_t>(shape_.algorithm)];
        bool sounding = false;
        loudness_ = 0.0f;
        for (std::size_t k = 0; k < gains_.size(); ++k) {
            increments_[k] = phaseStep((shape_.fixed[k] ? factor_[k] : hz * factor_[k]) / p.sampleRate);
            const bool heard = carrier(a, k);
            const float gain = envelopes_[k].next() * level_[k] * (p.op[k].tremolo ? tremolo_ : 1.0f) * (heard ? dip_.gain() : 1.0f);
            gains_[k] = {gains_[k].to, gain};
            if (heard) {
                loudness_ = std::max(loudness_, gain);
                sounding = sounding || envelopes_[k].active() || gains_[k].from > 0.0f;
            }
        }
        if (!sounding) on_ = false;
    }

    template <FmWave W>
    void modulated(std::size_t k, const float* mod, float* out, Ramp gain, int count) noexcept {
        const std::uint32_t phase = phases_[k], inc = increments_[k];
        for (int i = 0; i < count; ++i) out[i] = gain.at(i) * fmShape<W>(phase + inc * static_cast<std::uint32_t>(i) + phaseShift(mod[i]));
        phases_[k] = phase + inc * static_cast<std::uint32_t>(count);
    }
    template <FmWave W>
    void selfModulated(std::size_t k, float* out, Ramp gain, int count) noexcept {
        // Fed back is the mean of the outputs 2 to 5 samples ago. An average keeps the loop from whistling:
        // this one is as clean and as bright as the original, which takes the last two outputs at half the
        // sample rate, and leaves the CPU time to work on two samples at once.
        std::uint32_t phase = phases_[k];
        auto [y1, y2, y3, y4, y5] = history_;
        const float amount = 0.25f * feedback_;
        for (int i = 0; i < count; ++i) {
            const std::uint32_t shift = phaseShift(((y2 + y3) + (y4 + y5)) * amount);
            y5 = y4;
            y4 = y3;
            y3 = y2;
            y2 = y1;
            y1 = out[i] = gain.at(i) * fmShape<W>(phase + shift);
            phase += increments_[k];
        }
        phases_[k] = phase;
        history_ = {y1, y2, y3, y4, y5};
    }
    void runOperator(std::size_t k, const float* mod, float* out, Ramp gain, int count) noexcept {
        const bool self = k == 0 && feedback_ > 0.0f;       // operator 1 never has other modulators
        switch (shape_.wave[k]) {
            case FmWave::sine: self ? selfModulated<FmWave::sine>(k, out, gain, count) : modulated<FmWave::sine>(k, mod, out, gain, count); break;
            case FmWave::half: self ? selfModulated<FmWave::half>(k, out, gain, count) : modulated<FmWave::half>(k, mod, out, gain, count); break;
            case FmWave::absolute: self ? selfModulated<FmWave::absolute>(k, out, gain, count) : modulated<FmWave::absolute>(k, mod, out, gain, count); break;
            case FmWave::quarter: self ? selfModulated<FmWave::quarter>(k, out, gain, count) : modulated<FmWave::quarter>(k, mod, out, gain, count); break;
        }
    }

    // `at` is the position within the tick.
    void run(int at, int count, float* left, float* right) noexcept {
        const auto& a = kFmAlgorithms[static_cast<std::size_t>(shape_.algorithm)];
        const auto size = static_cast<std::size_t>(count);
        std::array<Buffer, kOperators> out;
        Buffer sumL{}, sumR{};
        for (std::size_t k = 0; k < out.size(); ++k) {
            const Line& line = gains_[k];
            if (line.from <= 0.0f && line.to <= 0.0f) {
                out[k].fill(0.0f);
                phases_[k] += increments_[k] * static_cast<std::uint32_t>(count);
                continue;
            }
            Buffer mod{};
            for (std::size_t m = 0; m < k; ++m)
                if ((a.modulators[k] >> m & 1) != 0)
                    for (std::size_t i = 0; i < size; ++i) mod[i] += kIndex * out[m][i];
            runOperator(k, mod.data(), out[k].data(), {line.from, (line.to - line.from) / static_cast<float>(kTick * patch_->oversampling), at + 1}, count);
            if (carrier(a, k))
                for (std::size_t i = 0; i < size; ++i) {
                    sumL[i] += pan_[k][0] * out[k][i];
                    sumR[i] += pan_[k][1] * out[k][i];
                }
        }
        if (patch_->dac != FmDac::clean) {
            convert(sumL.data(), count);
            convert(sumR.data(), count);
        }
        for (std::size_t i = 0; i < size; ++i) {
            left[i] += sumL[i];
            right[i] += sumR[i];
        }
    }

    // The converter of the original chip: few bits, and a gap between the smallest positive and
    // negative value that makes quiet, fading sounds buzz.
    void convert(float* x, int count) const noexcept {
        const float levels = (patch_->dac == FmDac::nineBit ? 256.0f : 64.0f) / kVoiceGain;
        const float gap = (patch_->dac == FmDac::nineBit ? 3.0f : 0.5f) / levels * std::min(1.0f, loudness_ * 50.0f);
        for (int i = 0; i < count; ++i) x[i] = std::floor(x[i] * levels + 0.5f) / levels + (x[i] >= 0.0f ? gap : -gap);
    }

    FmPatch* patch_ = nullptr;
    bool on_ = false, dying_ = false;
    bool stale_ = true;                                 // refresh() is due
    bool fresh_ = false;                                // the note started from silence and has not had its first tick
    int ticksLeft_ = 0;
    std::uint32_t revision_ = 0;
    FmPatch::Shape shape_;
    std::array<dsp::Adsr, kOperators> envelopes_;
    std::array<std::uint32_t, kOperators> phases_{}, increments_{};
    std::array<Line, kOperators> gains_{};
    std::array<float, 5> history_{};                    // latest outputs of operator 1, newest first
    std::array<float, kOperators> tune_{}, level_{}, levelTarget_{};
    std::array<double, kOperators> factor_{};           // frequency ratio, or Hz when fixed
    std::array<std::array<float, 2>, kOperators> pan_{};
    float feedback_ = 0.0f, spread_ = 0.0f, bend_ = 0.0f, wheel_ = 0.0f;
    float key_ = 60.0f, velocity_ = 1.0f, loudness_ = 0.0f;
    Glide glide_;
    Dip dip_;
    float sweep_ = 0.0f;                                // 1 at the start of a note, 0 when the pitch has arrived
    NoteLfo lfo_;
    float lfoPitch_ = 0.0f, lfoAmp_ = 0.0f, tremolo_ = 1.0f;
};

}  // namespace bitlody::chip
