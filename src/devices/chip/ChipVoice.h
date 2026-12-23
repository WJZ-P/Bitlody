#pragma once
// One note of the chip synth: up to eight oscillators, the macros of chip music (arpeggio, duty
// sequence, sweep, noise burst) and an amplitude envelope. Used through dsp::VoicePool.
#include "devices/chip/ChipOscillator.h"
#include "devices/chip/ChipState.h"
#include "devices/chip/Common.h"
#include "dsp/Envelope.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>

namespace bitlody::chip {

inline constexpr int kMaxUnison = 4;

// Values that sounding voices follow smoothly when they change.
enum Smooth { sWidth1, sWidth2, sMix, sDetune, sUnisonDetune, sSpread, sVibrato, sWheel, sBend, sBurst, sCount };

enum class Macro { off, loop, once };

class ChipVoice;

// What all voices share: the parameters of the device in the units the voices need.
struct ChipPatch {
    struct Shape {                                      // changing these needs a moment of silence
        std::array<ChipWave, 2> wave{};
        int unison = 1;
        friend bool operator==(const Shape& a, const Shape& b) noexcept { return a.wave == b.wave && a.unison == b.unison; }
    };

    double sampleRate = 48000.0;
    const BlepTable* blep = nullptr;                    // null in authentic mode
    const ChipState* state = nullptr;
    Shape shape;
    std::array<float, sCount> target{};                 // widths and mix 0..1, pitches in semitones
    float smoothing = 0.1f, panSmoothing = 0.02f;       // approach() amounts per tick; panning moves in steps, so in smaller ones
    PlayMode mode = PlayMode::poly;
    float transpose = 0.0f;                             // semitones
    float glideTicks = 0.0f;
    float sweep = 0.0f, sweepStep = 1.0f;               // semitones; part of the way per tick
    NoteLfo::Settings vibrato;
    float velocity = 0.0f;                              // sensitivity 0..1
    bool volumeSteps = false;
    Macro arp = Macro::off, dutySeq = Macro::off;
    double arpStep = 0.0, dutyStep = 0.0;               // steps per tick
    float burstDecay = 0.0f;                            // factor per tick

    // Written by the voices.
    float lastPitch = -1.0f;                            // of the latest note, -1 before the first
    const ChipVoice* newest = nullptr;
};

// Position in a macro list.
class SequencePlayer {
public:
    void restart() noexcept { index_ = 0; clock_ = 0.0; }
    int index() const noexcept { return index_; }

    // Current value; then moves on by `steps` (a fraction of a step).
    float next(const Sequence& s, bool loop, double steps) noexcept {
        index_ = std::min(index_, s.size - 1);          // the list may have become shorter
        const float value = s.values[static_cast<std::size_t>(index_)];
        clock_ += std::min(steps, 1.0);
        if (clock_ >= 1.0) {
            clock_ -= 1.0;
            if (index_ + 1 < s.size) ++index_;
            else if (loop) index_ = s.loop;
        }
        return value;
    }

private:
    int index_ = 0;
    double clock_ = 0.0;
};

class ChipVoice {
public:
    void attach(ChipPatch& patch) noexcept { patch_ = &patch; }
    void prepare(double sampleRate) noexcept {
        envelope_.prepare(sampleRate / kTick);
        dip_.prepare(sampleRate / kTick);
    }
    void setEnvelope(float attackMs, float decayMs, float sustain, float releaseMs) noexcept { envelope_.set(attackMs, decayMs, sustain, releaseMs); }

    // ---- For VoicePool
    void start(int pitch, float velocity, bool legato) noexcept {
        ChipPatch& p = *patch_;
        glide_.start(static_cast<float>(pitch), p.lastPitch, p.glideTicks, p.mode, legato, on_);
        if (legato) return;                             // only the pitch moves; what has already died away stays silent

        p.newest = this;
        velocityTarget_ = velocityGain(velocity, p.velocity);
        arp_.restart();
        duty_.restart();
        sweep_ = 1.0f;
        vibrato_.start(1);
        burstLevel_ = 1.0f;
        dying_ = false;
        if (!on_) {                                     // a stolen voice carries on from where it is, which cannot click
            on_ = true;
            ticksLeft_ = 0;
            now_ = p.target;
            velocity_ = velocityTarget_;
            amp_ = Line{};
            burst_ = Line{};
            dip_.reset();
            envelope_.kill();
            burstOscillator_.start(0, 0x2A5Bu);
            adoptShape();
        }
        envelope_.noteOn();
    }
    void release() noexcept { envelope_.noteOff(); }
    void kill() noexcept { dying_ = on_; }
    bool active() const noexcept { return on_; }
    float loudness() const noexcept { return amp_.to; }

    void silence() noexcept { on_ = dying_ = false; }   // at once, for reset()

    // ---- For the display
    int arpStep() const noexcept { return on_ && patch_->arp != Macro::off ? arp_.index() : -1; }
    float width() const noexcept { return width_[0]; }

    // Adds n samples.
    void render(float* left, float* right, int n) noexcept {
        settings_.table = &patch_->state->wave;         // the state may have been replaced since the last block, even within a tick
        while (n > 0) {
            if (ticksLeft_ == 0) {
                tick();
                if (!on_) return;
                ticksLeft_ = kTick;
            }
            const int count = std::min(n, ticksLeft_), at = kTick - ticksLeft_;
            std::array<float, kTick> mono;
            if (amp_.heard()) {
                std::array<float, kTick> sumL{}, sumR{};
                for (std::size_t o = 0; o < 2; ++o) {
                    if (!audible_[o]) continue;
                    settings_.wave = shape_.wave[o];
                    settings_.width = width_[o];
                    for (int u = 0; u < shape_.unison; ++u) {
                        Part& part = parts_[o][static_cast<std::size_t>(u)];
                        settings_.hz = hz_ * part.ratio;
                        part.oscillator.render(settings_, mono.data(), count);
                        for (std::size_t i = 0; i < static_cast<std::size_t>(count); ++i) {
                            sumL[i] += part.left * mono[i];
                            sumR[i] += part.right * mono[i];
                        }
                    }
                }
                for (int i = 0; i < count; ++i) {
                    const float amp = amp_.at(at + i);
                    left[i] += amp * sumL[static_cast<std::size_t>(i)];
                    right[i] += amp * sumR[static_cast<std::size_t>(i)];
                }
            }
            if (burst_.heard()) {
                settings_.wave = ChipWave::noise;
                settings_.hz = kBurstHz;
                burstOscillator_.render(settings_, mono.data(), count);
                for (int i = 0; i < count; ++i) {
                    const float x = burst_.at(at + i) * mono[static_cast<std::size_t>(i)];
                    left[i] += x;
                    right[i] += x;
                }
            }
            left += count;
            right += count;
            n -= count;
            ticksLeft_ -= count;
        }
    }

private:
    static constexpr float kVoiceGain = 0.3f;           // leaves room for chords
    static constexpr double kBurstHz = 700.0;           // the noise burst sounds like the noise wave at this pitch
    static constexpr float kBurstGain = 0.7f;

    // Brings the waves to a similar loudness: a pulse is much louder than a triangle of the same height.
    static float waveGain(ChipWave w) noexcept {
        switch (w) {
            case ChipWave::pulse: return 0.6f;
            case ChipWave::triangle: return 1.05f;
            case ChipWave::saw: return 0.85f;
            case ChipWave::noise: return 0.5f;
            case ChipWave::shortNoise: return 0.55f;
            case ChipWave::table: break;
        }
        return 0.9f;
    }

    struct Part { ChipOscillator oscillator; double ratio = 1.0; float left = 0.0f, right = 0.0f; };

    // Amplitude over one tick.
    struct Line {
        float from = 0.0f, to = 0.0f;
        bool heard() const noexcept { return from > 0.0f || to > 0.0f; }
        float at(int i) const noexcept { return from + (to - from) * (static_cast<float>(i + 1) / kTick); }
        void go(float next) noexcept { from = to; to = next; }
    };

    void adoptShape() noexcept {
        shape_ = patch_->shape;
        for (std::size_t o = 0; o < 2; ++o)
            for (std::size_t u = 0; u < static_cast<std::size_t>(kMaxUnison); ++u)     // apart from each other, or unison would begin with one loud peak
                parts_[o][u].oscillator.start(static_cast<std::uint32_t>(u) * 0x9E3779B9u, 0x7FFFu ^ static_cast<std::uint32_t>(u * 0x1234u + o * 0x0777u));
        updateMix();
    }

    // Level, stereo position and tuning of every oscillator.
    void updateMix() noexcept {
        const float mix = now_[sMix], rest = 1.0f - mix, most = std::max(mix, rest), angle = 0.5f * std::numbers::pi_v<float> * mix;
        for (std::size_t o = 0; o < 2; ++o) {
            const float gain = (o == 0 ? std::cos(angle) : std::sin(angle)) * waveGain(shape_.wave[o]) / std::sqrt(static_cast<float>(shape_.unison));
            audible_[o] = gain > 1.0e-4f;
            for (int u = 0; u < shape_.unison; ++u) {
                const float place = shape_.unison > 1 ? 2.0f * static_cast<float>(u) / static_cast<float>(shape_.unison - 1) - 1.0f : 0.0f;   // -1..1
                // Without unison the two oscillators move apart, the louder one less far, which keeps the balance.
                const float pan = now_[sSpread] * (shape_.unison > 1 ? (o == 0 ? place : -place) : (o == 0 ? -mix : rest) / most);
                Part& part = parts_[o][static_cast<std::size_t>(u)];
                part.left = gain * std::sqrt(1.0f - pan);
                part.right = gain * std::sqrt(1.0f + pan);
                part.ratio = std::exp2((0.5 * place * now_[sUnisonDetune] + (o == 0 ? 0.0 : now_[sDetune])) / 12.0);
            }
        }
    }

    void tick() noexcept {
        const ChipPatch& p = *patch_;
        const bool otherShape = !(shape_ == p.shape);
        if (dip_.step(dying_ || otherShape)) {
            if (dying_) { silence(); return; }
            adoptShape();
        }
        bool moved = false;
        for (std::size_t i = 0; i < now_.size(); ++i) {
            const bool changed = approach(now_[i], p.target[i], i == sMix || i == sSpread ? p.panSmoothing : p.smoothing);
            moved = moved || (changed && i >= sMix && i <= sSpread);
        }
        if (moved) updateMix();

        width_ = {now_[sWidth1], now_[sWidth2]};
        if (p.dutySeq != Macro::off) width_[0] = width_[1] = duty_.next(p.state->duty, p.dutySeq == Macro::loop, p.dutyStep);

        vibrato_.next(p.vibrato);
        float pitch = glide_.next() + p.transpose + now_[sBend];
        if (p.arp != Macro::off) pitch += arp_.next(p.state->arp, p.arp == Macro::loop, p.arpStep);
        if (sweep_ > 0.0f) {
            pitch += p.sweep * sweep_;
            sweep_ -= p.sweepStep;
        }
        pitch += vibrato_.value() * (now_[sVibrato] * vibrato_.depth() + now_[sWheel]);
        hz_ = 440.0 * std::exp2((static_cast<double>(pitch) - 69.0) / 12.0);

        approach(velocity_, velocityTarget_, p.smoothing);
        const float fade = dip_.gain() * kVoiceGain;
        float level = envelope_.next() * velocity_;
        if (p.volumeSteps) level = std::floor(level * 15.0f + 0.5f) / 15.0f;
        amp_.go(level * fade);
        if (p.volumeSteps && !p.blep) amp_.from = amp_.to;      // the hardware jumps

        if (p.target[sBurst] <= 0.0f || burstLevel_ < 0.001f) burstLevel_ = 0.0f;
        burst_.go(burstLevel_ * now_[sBurst] * velocity_ * fade * kBurstGain);
        burstLevel_ *= p.burstDecay;

        if (!envelope_.active() && !amp_.heard() && !burst_.heard()) on_ = false;
        settings_.sampleRate = p.sampleRate;
        settings_.blep = p.blep;
    }

    ChipPatch* patch_ = nullptr;
    bool on_ = false, dying_ = false;
    int ticksLeft_ = 0;
    std::array<std::array<Part, kMaxUnison>, 2> parts_;
    std::array<bool, 2> audible_{};
    std::array<float, 2> width_{};
    ChipOscillator burstOscillator_;
    ChipOscillator::Settings settings_;
    ChipPatch::Shape shape_;
    std::array<float, sCount> now_{};
    dsp::Adsr envelope_;
    Glide glide_;
    Dip dip_;
    SequencePlayer arp_, duty_;
    double hz_ = 440.0;
    Line amp_, burst_;
    float velocity_ = 0.0f, velocityTarget_ = 0.0f;
    float burstLevel_ = 0.0f;
    float sweep_ = 0.0f;                                // 1 at the start of a note, 0 when the pitch has arrived
    NoteLfo vibrato_;
};

}  // namespace bitlody::chip
