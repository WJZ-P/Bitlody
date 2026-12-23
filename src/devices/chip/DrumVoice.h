#pragma once
// One hit of the drum machine: a synthesised DrumSound or an audio file. The settings are fixed when
// the hit starts.
#include "devices/chip/ChipOscillator.h"
#include "devices/chip/Common.h"
#include "devices/chip/DrumSound.h"
#include "devices/chip/DrumState.h"
#include "devices/chip/LofiConverter.h"
#include "dsp/Filters.h"
#include "dsp/Oscillator.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace bitlody::chip {

struct DrumHit {
    int pad = 0;
    const DrumSound* sound = nullptr;
    const DrumPad* settings = nullptr;
    float velocity = 1.0f;          // 0..1
    float tune = 0.0f;              // semitones, on top of the pad
    float decay = 1.0f;             // factor, on top of the pad
    float bright = 0.0f;            // octaves, small random changes
    int delay = 0;                  // samples until it sounds
};

// Six square waves at the frequencies of the TR-808 cymbal circuit.
class MetalSource {
public:
    void start() noexcept { phases_ = {0.0f, 0.37f, 0.71f, 0.13f, 0.53f, 0.89f}; }
    void set(double factor, double sampleRate) noexcept {
        constexpr std::array<double, 6> kHz = {205.3, 304.4, 369.6, 522.7, 540.0, 800.0};
        for (std::size_t i = 0; i < steps_.size(); ++i) steps_[i] = static_cast<float>(std::min(kHz[i] * factor / sampleRate, 0.24));
    }
    float next() noexcept {
        float sum = 0.0f;
        for (std::size_t i = 0; i < phases_.size(); ++i) {
            float p = phases_[i] + steps_[i];
            p -= p >= 1.0f ? 1.0f : 0.0f;
            phases_[i] = p;
            const float opposite = p >= 0.5f ? p - 0.5f : p + 0.5f;
            sum += (p < 0.5f ? 1.0f : -1.0f) + static_cast<float>(dsp::polyBlep(p, steps_[i]) - dsp::polyBlep(opposite, steps_[i]));
        }
        return sum * (1.0f / 6.0f);
    }

private:
    std::array<float, 6> phases_{}, steps_{};
};

class DrumVoice {
public:
    void prepare(double sampleRate, const BlepTable& blep, std::uint32_t seed) noexcept {
        rate_ = sampleRate;
        blep_ = &blep;
        random_ = dsp::Random(seed);
        clickRandom_ = dsp::Random(seed ^ 0x5BD1E995u);
        whiteGain_ = static_cast<float>(1.6 * std::sqrt(sampleRate / 48000.0)); // same loudness in the audible band at every rate
        air_.setLowpass(9000.0, sampleRate);
    }

    // Only on a voice that is not active and holds no sample.
    void start(const DrumHit& hit) noexcept {
        const DrumPad& pad = *hit.settings;
        const DrumSound& s = *hit.sound;
        sound_ = &s;
        pad_ = hit.pad;
        choke_ = pad.choke;
        delay_ = hit.delay;
        ticksLeft_ = 0;
        fade_ = 1.0f;
        fadeStep_ = 0.0f;
        level_ = 0.0f;
        const float gain = velocityGain(hit.velocity, pad.velocity);
        left_ = pad.left * gain;
        right_ = pad.right * gain;
        const float tune = std::exp2((hit.tune + pad.tune) / 12.0f), decay = hit.decay * pad.decay;
        const float soft = pad.velocity * std::max(0.0f, 0.8f - hit.velocity);  // soft hits are darker and have less attack
        if (pad.sample) startSample(pad, tune, decay, pad.tone + hit.bright - soft, pad.punch - soft);
        else startSynth(s, pad, tune, decay, 1.5f * pad.tone + hit.bright - soft, std::max(0.0f, 1.0f + pad.punch - soft));
        active_ = true;
    }

    bool active() const noexcept { return active_; }
    int pad() const noexcept { return pad_; }
    int chokeGroup() const noexcept { return choke_; }
    bool playsSample() const noexcept { return sample_ != nullptr; }
    bool fading() const noexcept { return fadeStep_ > 0.0f; }
    float level() const noexcept { return level_; }             // about 0..1, for the display and for stealing

    void fadeOut(double seconds) noexcept {
        if (delay_ > 0) silence();                              // nobody has heard it yet
        fadeStep_ = std::max(fadeStep_, static_cast<float>(1.0 / std::max(1.0, seconds * rate_)));
    }
    // The file of a finished hit; the caller decides on which thread to let go of it.
    AudioDataPtr takeSample() noexcept { return std::move(sample_); }
    void silence() noexcept { active_ = false; }                // at once, for reset()

    // Adds n samples, multiplied by gain[i].
    void render(float* left, float* right, const float* gain, int n) noexcept {
        while (n > 0 && active_) {
            if (delay_ > 0) {
                const int wait = std::min(delay_, n);
                delay_ -= wait;
                left += wait; right += wait; gain += wait; n -= wait;
                continue;
            }
            if (ticksLeft_ == 0) {
                if (!tick()) { active_ = false; return; }
                ticksLeft_ = kTick;
            }
            const int count = std::min(n, ticksLeft_);
            Buffer l, r;
            if (sample_) readSample(l.data(), r.data(), count);
            else { synthesise(l.data(), count); r = l; }
            for (int i = 0; i < count; ++i) {
                const float g = gain[i] * fade_;
                fade_ = std::max(0.0f, fade_ - fadeStep_);
                left[i] += g * left_ * l[static_cast<std::size_t>(i)];
                right[i] += g * right_ * r[static_cast<std::size_t>(i)];
            }
            left += count; right += count; gain += count;
            n -= count;
            ticksLeft_ -= count;
        }
    }

private:
    static constexpr float kSilence = 3.0e-5f;                  // -90 dB: a part of the sound is over
    using Buffer = std::array<float, kTick>;

    float decayFactor(float ms) const noexcept { return std::exp(-6.9078f / std::max(1.0f, static_cast<float>(ms * 0.001 * rate_))); }

    // bright: octaves; punch: factor for bend and click.
    void startSynth(const DrumSound& s, const DrumPad& pad, float tune, float decay, float bright, float punch) noexcept {
        tone_ = s.tone > 0.0f ? s.tone : 0.0f;
        toneDecay_ = decayFactor(s.toneMs * decay);
        hz_ = s.hz * tune;
        bend_ = s.bend * punch;
        bendDecay_ = std::exp(-3.0f * kTick / std::max(1.0f, static_cast<float>(s.bendMs * 0.001 * rate_)));    // 95% of the way in bendMs
        phase1_ = phase2_ = 0;
        stepTo_ = 0.0;
        first_.start(0, 1);
        second_.start(0, 1);
        if (s.toneBand > 0.0f) band_.set(s.toneBand * tune * std::exp2(0.5f * bright), 1.2, rate_);
        band_.reset();

        const float amount = pad.noise >= 0.0f ? 1.0f + pad.noise : (1.0f + pad.noise) * (1.0f + pad.noise);
        const bool noisy = (s.noise > 0.0f || s.metal > 0.0f) && amount > 0.0f;
        noiseLevel_ = s.noise * amount;
        metalLevel_ = s.metal * amount;
        noise_ = noisy ? 1.0f : 0.0f;
        burstsLeft_ = noisy ? std::max(0, s.bursts - 1) : 0;
        untilBurst_ = gap_ = std::max(1, static_cast<int>(s.gapMs * 0.001 * rate_));
        tail_ = decayFactor(s.noiseMs * decay);
        noiseDecay_ = burstsLeft_ > 0 ? decayFactor(s.gapMs * 1.6f) : tail_;
        swell_ = s.swellMs > 0.0f ? 0.0f : 1.0f;
        swellStep_ = 1.0f / std::max(1.0f, static_cast<float>(s.swellMs * 0.001 * rate_));
        chip_.start(0, 0x7FFF);
        clock_ = s.clock * tune * std::exp2(bright);
        metalSource_.start();
        metalSource_.set(s.metalTune * tune, rate_);
        filter_.set(s.cutoff * tune * std::exp2(bright), s.q, rate_);
        filter_.reset();

        click_ = s.click * punch;
        clickDecay_ = decayFactor(s.clickMs);
        clickFilter_.setLowpass(s.clickHz * std::exp2(bright), rate_);
        clickFilter_.reset();

        drive_ = s.drive + 1.5f * std::max(0.0f, bright);       // more harmonics when brighter
        driveGain_ = drive_ > 0.0f ? 1.0f / dsp::softClip(1.0f + drive_) : 1.0f;
        darker_ = bright < 0.0f;
        darkFilter_.setLowpass(16000.0 * std::exp2(2.5f * bright), rate_);
        darkFilter_.reset();
        output_ = static_cast<float>(dbToGain(s.level));
        converter_.clear();
        converterStep_ = s.rate > 0.0f ? std::min(1.0, s.rate / rate_) : 1.0;
        converterPhase_ = 1.0 - converterStep_;                 // the first value is converted at once
    }

    // tone: -1 dark .. 1 thin; accent: -1 soft .. 1 hard attack.
    void startSample(const DrumPad& pad, float tune, float decay, float tone, float accent) noexcept {
        sample_ = pad.sample;
        const double frames = static_cast<double>(sample_->frames()), first = pad.start * frames, last = std::max(first + 1.0, pad.end * frames);
        speed_ = static_cast<double>(tune) * sample_->sampleRate / rate_;
        remaining_ = (last - first) / speed_;
        fadeLength_ = 0.003 * rate_;                            // so that the cut at the end does not click
        if (decay < 1.0f) {
            remaining_ *= decay;
            fadeLength_ = std::max(fadeLength_, 0.3 * remaining_);
        }
        position_ = first;
        if (pad.reverse) {
            position_ = last - 1.0;
            speed_ = -speed_;
        }
        fadeIn_ = pad.start > 0.0 || pad.reverse ? 0.0f : 1.0f; // a file may begin with full force, a cut may not
        fadeInStep_ = static_cast<float>(1.0 / (0.002 * rate_));
        accent_ = 0.5f * std::clamp(accent, -1.0f, 1.0f);
        accentDecay_ = decayFactor(60.0f);
        filtered_ = tone != 0.0f;
        thin_ = tone > 0.0f;
        const double cutoff = thin_ ? 20.0 * std::exp2(7.0 * std::min(tone, 1.0f)) : 20000.0 * std::exp2(5.3 * std::max(tone, -1.0f));
        for (auto& f : sampleFilter_) { f.set(cutoff, 0.7, rate_); f.reset(); }
    }

    // Prepares the next kTick samples. False when the hit is over.
    bool tick() noexcept {
        if (fade_ <= 0.0f) return false;
        if (sample_) return remaining_ > 0.0;
        const bool noiseOver = noise_ < kSilence && burstsLeft_ == 0;
        if (tone_ < kSilence) tone_ = 0.0f;
        if (noiseOver) noise_ = 0.0f;
        if (click_ < kSilence) click_ = 0.0f;
        const double from = stepTo_;
        stepTo_ = std::min(0.45, hz_ * std::exp2(bend_ / 12.0f) / rate_);
        stepFrom_ = from > 0.0 ? from : stepTo_;
        bend_ = std::abs(bend_) < 0.001f ? 0.0f : bend_ * bendDecay_;
        level_ = std::min(1.0f, std::max({tone_, noise_ * swell_ * std::max(noiseLevel_, metalLevel_), click_})) * fade_;
        return tone_ > 0.0f || noise_ > 0.0f || click_ > 0.0f || burstsLeft_ > 0;
    }

    void synthesise(float* out, int count) noexcept {
        const DrumSound& s = *sound_;
        std::fill_n(out, count, 0.0f);
        if (tone_ > 0.0f) addTone(out, count);
        if (noise_ > 0.0f || burstsLeft_ > 0) addNoise(out, count);
        if (click_ > 0.0f)
            for (int i = 0; i < count; ++i) {
                out[i] += click_ * clickFilter_.low(whiteGain_ * clickRandom_.bipolar());
                click_ *= clickDecay_;
            }
        if (drive_ > 0.0f)
            for (int i = 0; i < count; ++i) out[i] = dsp::softClip(out[i] * (1.0f + drive_)) * driveGain_;
        if (darker_)
            for (int i = 0; i < count; ++i) out[i] = darkFilter_.low(out[i]);
        if (s.bits < 16 || converterStep_ < 1.0) converterPhase_ = converter_.process(out, count, converterPhase_, converterStep_, s.bits, blep_);
        for (int i = 0; i < count; ++i) out[i] *= output_;
    }

    void addTone(float* out, int count) noexcept {
        const DrumSound& s = *sound_;
        const int at = kTick - ticksLeft_;
        Buffer x;
        if (s.shape == DrumShape::sine) {
            const double slope = (stepTo_ - stepFrom_) / kTick;
            float bend = s.fm * tone_;
            for (int i = 0; i < count; ++i) {
                const double step = stepFrom_ + slope * (at + i);
                float y = 0.0f;
                std::uint32_t shift = 0;
                if (s.second > 0.0f || s.fm > 0.0f) {
                    const float other = fastSine(phase2_);
                    phase2_ += phaseStep(step * s.ratio);
                    y = s.second * other;
                    shift = phaseShift(bend * other);
                    bend *= toneDecay_;
                }
                x[static_cast<std::size_t>(i)] = y + fastSine(phase1_ + shift);
                phase1_ += phaseStep(step);
            }
        } else {
            ChipOscillator::Settings settings;
            settings.wave = s.shape == DrumShape::triangle ? ChipWave::triangle : s.shape == DrumShape::saw ? ChipWave::saw : ChipWave::pulse;
            settings.width = s.shape == DrumShape::pulse ? 0.25f : 0.5f;
            settings.sampleRate = rate_;
            settings.hz = stepTo_ * rate_;
            settings.blep = blep_;
            first_.render(settings, x.data(), count);
            if (s.second > 0.0f) {
                Buffer y;
                settings.hz = std::min(settings.hz * s.ratio, 0.45 * rate_);
                second_.render(settings, y.data(), count);
                for (int i = 0; i < count; ++i) x[static_cast<std::size_t>(i)] += s.second * y[static_cast<std::size_t>(i)];
            }
        }
        for (int i = 0; i < count; ++i) {
            float y = x[static_cast<std::size_t>(i)];
            if (s.toneBand > 0.0f) y = 1.4f * band_.process(y).band;
            out[i] += tone_ * y;
            tone_ *= toneDecay_;
        }
    }

    void addNoise(float* out, int count) noexcept {
        const DrumSound& s = *sound_;
        Buffer x{};
        if (metalLevel_ > 0.0f)
            for (int i = 0; i < count; ++i) x[static_cast<std::size_t>(i)] = metalLevel_ * metalSource_.next();
        if (noiseLevel_ > 0.0f && s.clock <= 0.0f)
            for (int i = 0; i < count; ++i) x[static_cast<std::size_t>(i)] += noiseLevel_ * whiteGain_ * random_.bipolar();
        for (int i = 0; i < count; ++i) x[static_cast<std::size_t>(i)] = air_.low(x[static_cast<std::size_t>(i)]);      // drums do not hiss like a radio
        if (noiseLevel_ > 0.0f && s.clock > 0.0f) {
            Buffer chip;
            ChipOscillator::Settings settings;
            settings.wave = s.shortNoise ? ChipWave::shortNoise : ChipWave::noise;
            settings.hz = clock_ / (s.shortNoise ? ChipOscillator::kShortPeriod : ChipOscillator::kNoiseClocks);
            settings.sampleRate = rate_;
            settings.blep = blep_;
            chip_.render(settings, chip.data(), count);
            for (int i = 0; i < count; ++i) x[static_cast<std::size_t>(i)] += noiseLevel_ * chip[static_cast<std::size_t>(i)];
        }
        for (int i = 0; i < count; ++i) {
            const auto y = filter_.process(x[static_cast<std::size_t>(i)]);
            out[i] += noise_ * swell_ * (s.filter == DrumFilter::high ? y.high : s.filter == DrumFilter::band ? y.band : y.low);
            noise_ *= noiseDecay_;
            swell_ = std::min(1.0f, swell_ + swellStep_);
            if (burstsLeft_ > 0 && --untilBurst_ == 0) {
                untilBurst_ = gap_;
                noise_ = 1.0f;
                if (--burstsLeft_ == 0) noiseDecay_ = tail_;
            }
        }
    }

    // Reads `count` samples of the file, four-point interpolated.
    void readSample(float* l, float* r, int count) noexcept {
        const AudioData& a = *sample_;
        const float* left = a.channel(0);
        const float* right = a.channel(1);
        const std::int64_t last = a.frames() - 1;
        float peak = 0.0f;
        for (int i = 0; i < count; ++i) {
            const double floor = std::floor(position_);
            const auto f = static_cast<float>(position_ - floor);
            const auto at = static_cast<std::int64_t>(floor);
            const auto read = [&](const float* x) {
                const auto get = [&](std::int64_t k) { return x[static_cast<std::size_t>(std::clamp<std::int64_t>(k, 0, last))]; };
                const float p0 = get(at - 1), p1 = get(at), p2 = get(at + 1), p3 = get(at + 2);
                const float c1 = 0.5f * (p2 - p0), c2 = p0 - 2.5f * p1 + 2.0f * p2 - 0.5f * p3, c3 = 0.5f * (p3 - p0) + 1.5f * (p1 - p2);
                return ((c3 * f + c2) * f + c1) * f + p1;
            };
            const float gain = fadeIn_ * static_cast<float>(std::clamp(remaining_ / fadeLength_, 0.0, 1.0)) * (1.0f + accent_);
            fadeIn_ = std::min(1.0f, fadeIn_ + fadeInStep_);
            accent_ *= accentDecay_;
            l[i] = gain * read(left);
            r[i] = gain * read(right);
            position_ += speed_;
            remaining_ -= 1.0;
            peak = std::max(peak, std::abs(l[i]));
        }
        if (std::abs(accent_) < 1.0e-4f) accent_ = 0.0f;
        level_ = std::min(1.0f, std::max(peak, 0.8f * level_));
        if (filtered_)
            for (int i = 0; i < count; ++i) {
                const auto a1 = sampleFilter_[0].process(l[i]), b1 = sampleFilter_[1].process(r[i]);
                l[i] = thin_ ? a1.high : a1.low;
                r[i] = thin_ ? b1.high : b1.low;
            }
    }

    double rate_ = 48000.0;
    const BlepTable* blep_ = nullptr;
    const DrumSound* sound_ = nullptr;
    bool active_ = false;
    int pad_ = 0, choke_ = 0, delay_ = 0, ticksLeft_ = 0;
    float left_ = 0.0f, right_ = 0.0f, level_ = 0.0f, output_ = 1.0f;
    float fade_ = 1.0f, fadeStep_ = 0.0f;
    dsp::Random random_, clickRandom_;                          // one each, so that the order of the calls does not matter
    float whiteGain_ = 1.0f;

    // Tone
    float tone_ = 0.0f, toneDecay_ = 0.0f, hz_ = 100.0f, bend_ = 0.0f, bendDecay_ = 0.0f;
    std::uint32_t phase1_ = 0, phase2_ = 0;
    double stepFrom_ = 0.0, stepTo_ = 0.0;                      // cycles per sample at the start and end of the tick
    ChipOscillator first_, second_;
    dsp::Svf band_;

    // Noise
    float noise_ = 0.0f, noiseDecay_ = 0.0f, tail_ = 0.0f, noiseLevel_ = 0.0f, metalLevel_ = 0.0f;
    float swell_ = 1.0f, swellStep_ = 0.0f, clock_ = 0.0f;
    int burstsLeft_ = 0, untilBurst_ = 0, gap_ = 0;
    ChipOscillator chip_;
    MetalSource metalSource_;
    dsp::OnePole air_;
    dsp::Svf filter_;

    // Click and treatment
    float click_ = 0.0f, clickDecay_ = 0.0f, drive_ = 0.0f, driveGain_ = 1.0f;
    bool darker_ = false;
    dsp::OnePole clickFilter_, darkFilter_;
    LofiConverter converter_;
    double converterPhase_ = 0.0, converterStep_ = 1.0;

    // Audio file
    AudioDataPtr sample_;
    double position_ = 0.0, speed_ = 1.0, remaining_ = 0.0, fadeLength_ = 1.0;      // remaining and fade in output samples
    float fadeIn_ = 1.0f, fadeInStep_ = 0.01f, accent_ = 0.0f, accentDecay_ = 1.0f;
    bool filtered_ = false, thin_ = false;
    std::array<dsp::Svf, 2> sampleFilter_;
};

}  // namespace bitlody::chip
