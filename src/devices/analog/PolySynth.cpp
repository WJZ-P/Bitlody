// "poly": two oscillators with unison, sub, noise, ring modulation and hard sync into a multimode filter,
// two envelopes, two LFOs and a small modulation matrix. Everything a voice does is in PolyVoice; the
// PolySynth around it moves the parameters, runs the shared LFOs and mixes the voices.
//
// DeviceVisuals::values: 0 = LFO 1, 1 = LFO 2 (both -1..1), 2 = filter envelope of the newest note (0..1),
// 3 = its cutoff in Hz.
#include "devices/analog/Common.h"
#include "devices/analog/Instruments.h"
#include "devices/analog/Lfo.h"
#include "devices/analog/Oscillators.h"
#include "devices/analog/VoiceFilter.h"
#include "dsp/Envelope.h"
#include "dsp/Voices.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::analog {

namespace {

enum class P : int {
    osc1Wave, osc1Octave, osc1Semi, osc1Fine, osc1Shape,
    osc2Wave, osc2Octave, osc2Semi, osc2Fine, osc2Shape, osc2Sync,
    mix, oscLevel, ring, sub, subWave, subOctave, noise, noiseColor,
    unison, detune, spread, phase, drift,
    filterType, filterSlope, cutoff, resonance, drive, filterKey, filterEnv, filterVelocity,
    filterAttack, filterDecay, filterSustain, filterRelease,
    attack, decay, sustain, release,
    lfo1Shape, lfo1Rate, lfo1Sync, lfo1Beats, lfo1Fade, lfo1Retrigger, lfo1Target, lfo1Amount,
    lfo2Shape, lfo2Rate, lfo2Sync, lfo2Beats, lfo2Fade, lfo2Retrigger, lfo2Target, lfo2Amount,
    mod1Source, mod1Target, mod1Amount,
    mod2Source, mod2Target, mod2Amount,
    mod3Source, mod3Target, mod3Amount,
    mod4Source, mod4Target, mod4Amount,
    mode, voices, glide, bendRange, wheelVibrato, velocity, width, gain,
    count
};
constexpr int kLfoParams = 8, kSlotParams = 3, kLfos = 2, kSlots = 4;
constexpr P operator+(P p, int n) noexcept { return static_cast<P>(static_cast<int>(p) + n); }

enum class Source : int { off, velocity, wheel, pressure, key, filterEnv, ampEnv, lfo1, lfo2, random, bend, count };
enum class Target : int { off, pitch, osc2Pitch, cutoff, resonance, width, mix, noise, amp, pan, detune, lfo1Amount, lfo2Amount, count };
constexpr bool isBipolar(Source s) noexcept { return s == Source::key || s >= Source::lfo1; }

// How far the modulation targets move at 100 %.
constexpr float kPitchDepth = 24.0f, kOsc2PitchDepth = 48.0f;       // semitones
constexpr float kCutoffDepth = 60.0f;                               // semitones
constexpr float kDetuneDepth = 100.0f;                              // cents
constexpr float kVelocityDepth = 48.0f;                             // semitones of cutoff between the softest and the loudest note

constexpr float kVoiceGain = 0.12f;
constexpr std::uint32_t kSeed = 0x2F6E2B1u;
constexpr int kMaxVoices = 32;

// Settings that cannot glide; see Dip.
struct Structure {
    Wave wave1 = Wave::saw, wave2 = Wave::saw, subWave = Wave::sine;
    int unison = 1, subOctave = 1;
    FilterType filter = FilterType::low;
    bool steep = true, sync = false;
    friend bool operator==(const Structure&, const Structure&) = default;
};

struct Slot {
    Source source = Source::off;
    Target target = Target::off;
    float amount = 0.0f;
};

class PolyVoice;

// What the voices share.
struct Shared {
    explicit Shared(const std::vector<ParamSpec>& specs) : params(specs) {}

    ParamBank<P> params;
    Controllers controllers;
    dsp::Random random{kSeed};
    Structure structure;
    std::array<Slot, kSlots> slots;
    std::array<bool, kLfos> lfoUsed{};
    std::array<double, kLfos> lfoCycles{}, lfoStep{};   // cycles so far and per tick, of LFOs that do not follow the notes
    float sampleRate = 48000.0f, msPerTick = 0.333f;
    float lastPitch = -1.0f;                            // where a glide begins; -1 = nothing played yet
    int framesToTick = kTick;
    std::uint32_t envelopeVersion = 1;                  // changes whenever the envelope settings do
    const PolyVoice* newest = nullptr;                  // the voice that started last
};

// A slow random walk around zero: the tuning of old oscillators.
class Wander {
public:
    void start(dsp::Random& random) noexcept {
        value_ = goal_ = random.bipolar();
        left_ = 0;
    }
    void tick(dsp::Random& random) noexcept {
        if (--left_ < 0) {
            goal_ = random.bipolar();
            left_ = 500 + static_cast<int>(1500.0f * random.unit());
        }
        value_ += (goal_ - value_) * 0.003f;
    }
    float value() const noexcept { return value_; }

private:
    float value_ = 0.0f, goal_ = 0.0f;
    int left_ = 0;
};

// ------------------------------------------------------------------------------------------- voice
class PolyVoice {
public:
    void attach(Shared& shared) noexcept { s_ = &shared; }
    void prepare() noexcept {
        amp_.prepare(s_->sampleRate);
        filterEnv_.prepare(s_->sampleRate / static_cast<float>(kTick));     // this one runs once per tick
        envelopeVersion_ = 0;
        for (auto& dc : dc_) dc.prepare(s_->sampleRate);
        reset();
    }
    void reset() noexcept {
        amp_.kill();
        filterEnv_.kill();
        dying_ = false;
    }
    // Takes over the structure of the patch. Notes that sound go on with it.
    void restructure() noexcept {
        const Structure& st = s_->structure;
        osc_[0].configure(st.wave1, st.unison, random_);
        osc_[1].configure(st.wave2, st.unison, random_);
        subOsc_.configure(st.subWave, 1, random_);
        filter_.configure(st.filter, st.steep);
    }

    // ---- Called by the voice pool
    void start(int pitch, float velocity, bool legato) noexcept {
        const bool sounding = amp_.active();
        const bool glides = s_->params[P::glide] > 0.0f && s_->lastPitch >= 0.0f && (legato || static_cast<PlayMode>(s_->params.whole(P::mode)) != PlayMode::legato);
        note_ = static_cast<float>(pitch);
        if (glides && !sounding) pitch_ = s_->lastPitch;
        if (!glides) pitch_ = note_;
        glideTicks_ = glides ? std::max(1, static_cast<int>(s_->params[P::glide] / s_->msPerTick)) : 0;
        s_->lastPitch = note_;
        s_->newest = this;
        dying_ = false;
        if (legato && sounding) return;     // the envelopes go on

        velocity_ = velocity;
        random_ = dsp::Random(s_->random.next());
        chance_ = random_.bipolar();
        lfoSeed_ = random_.next();
        for (int i = 0; i < kLfos; ++i) {
            const auto l = static_cast<std::size_t>(i);
            lfoCycles_[l] = 0.0;
            lfoFade_[l] = s_->params[P::lfo1Fade + i * kLfoParams] > 0.0f ? 0.0f : 1.0f;
            lfo_[l] = lfoRaw(i);
        }
        updateEnvelopes();
        amp_.noteOn();
        filterEnv_.noteOn();
        if (sounding) {                     // a stolen voice changes its pitch without losing its phase, like a mono synth: no click
            update(s_->framesToTick);
            return;
        }
        for (auto& w : wander_) w.start(random_);
        for (auto& dc : dc_) dc.reset();
        for (auto& o : osc_) o.start(random_, s_->params.percent(P::phase));
        subOsc_.start(random_, 0.0f);
        filter_.reset();
        noiseLow_ = {};
        fresh_ = true;
        update(s_->framesToTick);
        for (UnisonOscillator* o : {&osc_[0], &osc_[1], &subOsc_}) o->skip(BlepTable::kHalf);     // they work ahead of the output
        live_ = {};
        runOscillators(s_->framesToTick);
    }
    void release() noexcept {
        amp_.noteOff();
        filterEnv_.noteOff();
    }
    void kill() noexcept { dying_ = amp_.active(); }    // tick() turns the level down and ends the voice
    bool active() const noexcept { return amp_.active(); }
    float loudness() const noexcept { return amp_.level() * (0.2f + velocity_); }

    // ---- Called by the synth
    void tick() noexcept {
        if (dying_ && level_.value < 1.0e-4f) {
            reset();
            return;
        }
        if (glideTicks_ > 0) pitch_ += (note_ - pitch_) / static_cast<float>(glideTicks_--);
        else pitch_ = note_;
        updateEnvelopes();
        filterEnv_.next();
        for (auto& w : wander_) w.tick(random_);
        for (int i = 0; i < kLfos; ++i) {
            const auto l = static_cast<std::size_t>(i);
            if (!s_->lfoUsed[l]) continue;
            lfoCycles_[l] += s_->lfoStep[l];
            lfo_[l] += (lfoRaw(i) - lfo_[l]) * 0.45f;       // rounds the edges of square waves enough not to click
            const float fade = s_->params[P::lfo1Fade + i * kLfoParams];
            lfoFade_[l] = fade > 0.0f ? std::min(1.0f, lfoFade_[l] + s_->msPerTick / fade) : 1.0f;
        }
        update(kTick);
        runOscillators(kTick);
    }

    // Adds n frames, at most up to the next tick.
    void render(float* outLeft, float* outRight, int n) noexcept {
        std::array<float, kTick> left, right;
        mixDown(left.data(), right.data(), n);
        filter_.process(left.data(), stereo_ ? right.data() : nullptr, n);
        const float* second = stereo_ ? right.data() : left.data();
        for (int i = 0; i < n; ++i) {
            const float e = amp_.next() * level_.next();
            outLeft[i] += e * panLeft_.next() * left[static_cast<std::size_t>(i)];
            outRight[i] += e * panRight_.next() * second[i];
        }
    }

    float filterEnvelope() const noexcept { return filterEnv_.level(); }
    float cutoff() const noexcept { return cutoff_; }

private:
    float lfoRaw(int i) const noexcept {
        const auto l = static_cast<std::size_t>(i);
        const auto shape = static_cast<LfoShape>(s_->params.whole(P::lfo1Shape + i * kLfoParams));
        if (s_->params.on(P::lfo1Retrigger + i * kLfoParams)) return lfoValue(shape, lfoCycles_[l], lfoSeed_ + static_cast<std::uint32_t>(i));
        return lfoValue(shape, s_->lfoCycles[l], kSeed + static_cast<std::uint32_t>(i));
    }
    void updateEnvelopes() noexcept {
        if (envelopeVersion_ == s_->envelopeVersion) return;
        envelopeVersion_ = s_->envelopeVersion;
        const auto& p = s_->params;
        amp_.set(p[P::attack], p[P::decay], p.percent(P::sustain), p[P::release]);
        filterEnv_.set(p[P::filterAttack], p[P::filterDecay], p.percent(P::filterSustain), p[P::filterRelease]);
    }
    void move(Ramp& ramp, float goal, int frames) const noexcept {
        if (fresh_) ramp.snap(goal);
        else ramp.to(goal, frames);
    }

    // Works out where everything should be `frames` from now.
    void update(int frames) noexcept {
        const auto& p = s_->params;
        const auto& midi = s_->controllers;

        // ---- Modulation
        std::array<float, static_cast<std::size_t>(Source::count)> source{};
        source[static_cast<std::size_t>(Source::velocity)] = velocity_;
        source[static_cast<std::size_t>(Source::wheel)] = midi.wheel();
        source[static_cast<std::size_t>(Source::pressure)] = midi.pressure();
        source[static_cast<std::size_t>(Source::key)] = std::clamp((pitch_ - 60.0f) / 60.0f, -1.0f, 1.0f);
        source[static_cast<std::size_t>(Source::filterEnv)] = filterEnv_.level();
        source[static_cast<std::size_t>(Source::ampEnv)] = amp_.level();
        source[static_cast<std::size_t>(Source::lfo1)] = lfo_[0] * lfoFade_[0];
        source[static_cast<std::size_t>(Source::lfo2)] = lfo_[1] * lfoFade_[1];
        source[static_cast<std::size_t>(Source::random)] = chance_;
        source[static_cast<std::size_t>(Source::bend)] = midi.bend();

        std::array<float, static_cast<std::size_t>(Target::count)> mod{};
        float loudness = 1.0f;
        const auto route = [&](Target target, float amount, float value, bool bipolar) {
            if (target == Target::amp) {        // only ever turns down, so that no patch gets too loud
                const float up = bipolar ? 0.5f * (value + 1.0f) : value;
                loudness *= std::clamp(amount >= 0.0f ? 1.0f - amount + amount * up : 1.0f + amount * up, 0.0f, 1.0f);
            } else {
                const bool pitched = target == Target::pitch || target == Target::osc2Pitch;
                mod[static_cast<std::size_t>(target)] += (pitched ? amount * std::abs(amount) : amount) * value;    // fine control over small vibratos
            }
        };
        for (const Slot& slot : s_->slots)
            if (slot.source != Source::off && slot.target != Target::off) route(slot.target, slot.amount, source[static_cast<std::size_t>(slot.source)], isBipolar(slot.source));
        for (int i = 0; i < kLfos; ++i) {
            if (!s_->lfoUsed[static_cast<std::size_t>(i)]) continue;
            const float depth = std::clamp(p.percent(P::lfo1Amount + i * kLfoParams) + mod[static_cast<std::size_t>(Target::lfo1Amount) + static_cast<std::size_t>(i)], -1.0f, 1.0f);
            const auto target = static_cast<Target>(p.whole(P::lfo1Target + i * kLfoParams));
            if (depth != 0.0f && target != Target::off) route(target, depth, source[static_cast<std::size_t>(Source::lfo1) + static_cast<std::size_t>(i)], true);
        }
        const auto of = [&](Target t) { return mod[static_cast<std::size_t>(t)]; };

        // ---- Oscillators
        const float drift = p.percent(P::drift);
        const float pitch = pitch_ + midi.bend() * p[P::bendRange] + midi.vibrato() * p[P::wheelVibrato] * 0.01f + of(Target::pitch) * kPitchDepth;
        const float spread = p.percent(P::spread);
        const float cents = std::clamp(p[P::detune] + of(Target::detune) * kDetuneDepth, 0.0f, 2.0f * kDetuneDepth);
        const auto cyclesPerFrame = [&](float midiPitch) { return 440.0f / s_->sampleRate * std::exp2((midiPitch - 69.0f) / 12.0f); };
        for (int o = 0; o < 2; ++o) {
            const int offset = o * (static_cast<int>(P::osc2Wave) - static_cast<int>(P::osc1Wave));
            UnisonOscillator& osc = osc_[static_cast<std::size_t>(o)];
            const float shape = p.percent(P::osc1Shape + offset);
            float key = pitch + 12.0f * static_cast<float>(p.whole(P::osc1Octave + offset)) + p[P::osc1Semi + offset] + 0.01f * p[P::osc1Fine + offset];
            key += drift * 0.07f * wander_[static_cast<std::size_t>(o)].value();
            if (o == 1) key += of(Target::osc2Pitch) * kOsc2PitchDepth;
            osc.setDetune(cents, shape * shape * std::sqrt(shape));
            osc.setSpread(spread);
            osc.setPitch(cyclesPerFrame(key));
            const float width = std::clamp(shape + 0.5f * of(Target::width), 0.03f, 0.97f);
            if (fresh_) osc.snapWidth(width);
            else osc.setWidth(width, frames);
        }
        subOsc_.setDetune(0.0f, 0.0f);
        subOsc_.setSpread(0.0f);
        subOsc_.setPitch(cyclesPerFrame(pitch - 12.0f * static_cast<float>(s_->structure.subOctave)));
        subOsc_.snapWidth(0.5f);

        // ---- Mixer
        const float mix = std::clamp(p.percent(P::mix) + of(Target::mix), 0.0f, 1.0f) * 0.5f * std::numbers::pi_v<float>;
        const float level = p.percent(P::oscLevel);
        move(oscGain_[0], mix > 1.5707f ? 0.0f : level * std::cos(mix), frames);
        move(oscGain_[1], mix <= 0.0f ? 0.0f : level * std::sin(mix), frames);
        move(ring_, p.percent(P::ring), frames);
        move(sub_, p.percent(P::sub), frames);
        move(noise_, std::clamp(p.percent(P::noise) + of(Target::noise), 0.0f, 1.0f), frames);
        noiseWidth_ = spread;
        const float color = p.percent(P::noiseColor);
        const float corner = color > 0.0f ? 20.0f * std::exp2(8.6f * color) : 20000.0f * std::exp2(8.0f * color);
        noiseSpeed_ = 1.0f - std::exp(-2.0f * std::numbers::pi_v<float> * std::min(corner, 0.45f * s_->sampleRate) / s_->sampleRate);
        noiseHigh_ = color > 0.0f;
        noiseLevel_ = noiseHigh_ ? 1.0f : std::min(6.0f, std::sqrt((2.0f - noiseSpeed_) / noiseSpeed_));     // darker, not quieter
        const bool wide = osc_[0].stereo() || osc_[1].stereo() || (spread > 0.0f && !noise_.silent());
        if (wide && !stereo_ && !fresh_) {
            for (auto& b : buffer_) b.right = b.left;
            filter_.widen();
            dc_[1] = dc_[0];
        }
        stereo_ = wide;

        // ---- Filter
        const float semitones = p.percent(P::filterKey) * (pitch - 60.0f) + p[P::filterEnv] * filterEnv_.level() + kCutoffDepth * of(Target::cutoff)
                              - p.percent(P::filterVelocity) * kVelocityDepth * (1.0f - velocity_) + 2.0f * drift * wander_[2].value();
        cutoff_ = std::clamp(p[P::cutoff] * std::exp2(semitones / 12.0f), 16.0f, 20000.0f);
        filter_.glideTo(cutoff_, std::clamp(p.percent(P::resonance) + of(Target::resonance), 0.0f, 1.0f), p.percent(P::drive), s_->sampleRate, frames);

        // ---- Level
        const float goal = dying_ ? 0.0f : kVoiceGain * velocityGain(velocity_, p.percent(P::velocity)) * loudness;
        move(level_, dying_ || fresh_ ? goal : level_.value + (goal - level_.value) * 0.4f, frames);
        const float angle = (std::clamp(of(Target::pan), -1.0f, 1.0f) + 1.0f) * 0.25f * std::numbers::pi_v<float>;
        move(panLeft_, std::numbers::sqrt2_v<float> * std::cos(angle), frames);
        move(panRight_, std::numbers::sqrt2_v<float> * std::sin(angle), frames);
        fresh_ = false;
    }

    // Computes the waves for the frames up to the next tick. Not for each stretch: how numbers are rounded
    // depends on the order in which they are added up, and the block size must not have a say in that.
    void runOscillators(int frames) noexcept {
        const bool ringing = !ring_.silent(), synced = s_->structure.sync;
        if (synced) osc_[0].cycleStarts(frames, sync_);
        const std::array<bool, 3> needed = {ringing || !oscGain_[0].silent(), ringing || !oscGain_[1].silent(), !sub_.silent()};
        for (std::size_t i = 0; i < buffer_.size(); ++i) {
            UnisonOscillator& osc = i < 2 ? osc_[i] : subOsc_;
            const bool stereo = i < 2 && stereo_;
            if (!needed[i]) {
                osc.skip(frames);
            } else {
                if (live_[i]) {
                    buffer_[i].drop(chunk_);
                } else {                            // waves are written ahead of the output, so go back and fill that gap
                    buffer_[i].clear();
                    osc.skip(-BlepTable::kHalf);
                    osc.render(BlepTable::kHalf, buffer_[i], stereo);
                    buffer_[i].drop(BlepTable::kHalf);
                }
                osc.render(frames, buffer_[i], stereo, i == 1 && synced ? &sync_ : nullptr);
            }
            live_[i] = needed[i];
        }
        chunk_ = frames;
        read_ = 0;
    }

    void mixDown(float* left, float* right, int n) noexcept {
        const WaveBuffer &a = buffer_[0], &b = buffer_[1];
        const bool ringing = !ring_.silent();
        const std::size_t from = read_;
        read_ += static_cast<std::size_t>(n);
        for (int i = 0; i < n; ++i) {
            const std::size_t k = from + static_cast<std::size_t>(i);
            const float ga = oscGain_[0].next(), gb = oscGain_[1].next(), gr = ringing ? ring_.next() : 0.0f;
            left[i] = ga * a.left[k] + gb * b.left[k] + gr * a.left[k] * b.left[k];
            if (stereo_) right[i] = ga * a.right[k] + gb * b.right[k] + gr * a.right[k] * b.right[k];
        }
        if (live_[2])
            for (int i = 0; i < n; ++i) {
                const float x = sub_.next() * buffer_[2].left[from + static_cast<std::size_t>(i)];
                left[i] += x;
                if (stereo_) right[i] += x;
            }
        if (!noise_.silent()) addNoise(left, right, n);
        if (ringing || s_->structure.sync)      // both can leave a constant offset, which the envelope would turn into a thump
            for (int i = 0; i < n; ++i) {
                left[i] = dc_[0].process(left[i]);
                if (stereo_) right[i] = dc_[1].process(right[i]);
            }
    }

    void addNoise(float* left, float* right, int n) noexcept {
        const auto tint = [&](float x, float& low) {
            low += noiseSpeed_ * (x - low);
            return noiseLevel_ * (noiseHigh_ ? x - low : low);
        };
        const float same = 1.0f - noiseWidth_, scale = 1.0f / std::sqrt(same * same + noiseWidth_ * noiseWidth_);
        for (int i = 0; i < n; ++i) {
            const float g = noise_.next(), x = random_.bipolar();
            left[i] += g * tint(x, noiseLow_[0]);
            if (stereo_) right[i] += g * tint(scale * (same * x + noiseWidth_ * random_.bipolar()), noiseLow_[1]);
        }
        for (float& z : noiseLow_) z = dsp::flush(z);
    }

    Shared* s_ = nullptr;
    dsp::Random random_{kSeed};
    dsp::Adsr amp_, filterEnv_;
    std::uint32_t envelopeVersion_ = 0;
    bool dying_ = false, fresh_ = true, stereo_ = false;

    float note_ = 60.0f, pitch_ = 60.0f, velocity_ = 1.0f, chance_ = 0.0f, cutoff_ = 0.0f;
    int glideTicks_ = 0;
    std::array<double, kLfos> lfoCycles_{};
    std::array<float, kLfos> lfo_{}, lfoFade_{};
    std::uint32_t lfoSeed_ = 0;
    std::array<Wander, 3> wander_;                      // both oscillators and the filter

    std::array<UnisonOscillator, 2> osc_;
    UnisonOscillator subOsc_;
    UnisonOscillator::SyncList sync_;
    std::array<WaveBuffer, 3> buffer_;                  // both oscillators and the sub; the frames up to the next tick
    std::array<bool, 3> live_{};                        // which of them are in use
    int chunk_ = 0;                                     // how many frames they hold
    std::size_t read_ = 0;                              // how many of those have been played
    std::array<Ramp, 2> oscGain_;
    Ramp ring_, sub_, noise_;
    std::array<float, 2> noiseLow_{};
    float noiseWidth_ = 0.0f, noiseSpeed_ = 1.0f, noiseLevel_ = 1.0f;
    bool noiseHigh_ = false;
    std::array<dsp::DcBlocker, 2> dc_;
    VoiceFilter filter_;
    Ramp level_, panLeft_, panRight_;
};

// ------------------------------------------------------------------------------------------- synth
const std::vector<ParamSpec>& paramSpecs();

class PolySynth final : public DeviceProcessor {
    using Pool = dsp::VoicePool<PolyVoice, kMaxVoices>;

public:
    PolySynth() : shared_(paramSpecs()) {
        BlepTable::get();
        for (auto& v : pool_.voices) v.attach(shared_);
        prepare(48000.0, 512);
    }

    void prepare(double sampleRate, int) override {
        shared_.sampleRate = static_cast<float>(sampleRate);
        shared_.msPerTick = static_cast<float>(1000.0 * kTick / sampleRate);
        shared_.params.prepare(sampleRate);
        shared_.controllers.prepare(sampleRate);
        for (auto& v : pool_.voices) v.prepare();
        reset();
    }
    void setParam(int index, float value) override {
        shared_.params.set(index, value);
        if (index == static_cast<int>(P::release)) tail_.store(0.001 * value, std::memory_order_relaxed);
    }
    double tailSeconds() const noexcept override { return tail_.load(std::memory_order_relaxed); }

    void reset() noexcept override {
        pool_.killAll();
        for (auto& v : pool_.voices) v.reset();
        shared_.controllers.reset();
        shared_.random = dsp::Random(kSeed);
        shared_.lfoCycles = {};
        shared_.lastPitch = -1.0f;
        shared_.newest = nullptr;
        clock_.reset();
        dip_.reset();
        structured_ = false;
    }

    void process(const ProcessInfo& info, EventBuffer& events, float* left, float* right) noexcept override {
        clock_.run(
            events, info.frames, [&] { return pool_.activeCount() == 0; }, [&](int frame) { tick(info, frame); },
            [&](const Event& e) {
                shared_.framesToTick = clock_.framesToNextTick();
                shared_.controllers.handle(e);
                pool_.handle(e);
            },
            [&](int at, int n) { render(left + at, right + at, n); });
        publish(info, left, right);
    }

private:
    void tick(const ProcessInfo& info, int frame) noexcept {
        const bool silent = pool_.activeCount() == 0;
        auto& p = shared_.params;
        const bool moving = p.moving();
        p.tick();
        if (silent) p.snap();
        shared_.controllers.tick(silent);

        pool_.setMode(static_cast<Pool::Mode>(p.whole(P::mode)));
        pool_.setPolyphony(p.whole(P::voices));
        if (moving || silent) ++shared_.envelopeVersion;
        updateStructure(silent);
        updateModulation(info, frame);
        for (auto& v : pool_.voices)
            if (v.active()) v.tick();

        output_.tick(p[P::gain], p.percent(P::width), shared_.controllers, dip_.level(), silent);
    }

    void updateStructure(bool silent) noexcept {
        const auto& p = shared_.params;
        Structure wanted;
        wanted.wave1 = static_cast<Wave>(p.whole(P::osc1Wave));
        wanted.wave2 = static_cast<Wave>(p.whole(P::osc2Wave));
        wanted.sync = p.on(P::osc2Sync);
        wanted.subWave = std::array{Wave::sine, Wave::triangle, Wave::pulse}[static_cast<std::size_t>(p.whole(P::subWave))];
        wanted.subOctave = 1 + p.whole(P::subOctave);
        wanted.unison = p.whole(P::unison);
        wanted.filter = static_cast<FilterType>(p.whole(P::filterType));
        wanted.steep = p.whole(P::filterSlope) == 1;
        const bool change = !structured_ || !(wanted == shared_.structure);
        if (!dip_.tick(change, silent)) return;
        structured_ = true;
        shared_.structure = wanted;
        for (auto& v : pool_.voices) v.restructure();
    }

    void updateModulation(const ProcessInfo& info, int frame) noexcept {
        const auto& p = shared_.params;
        for (int i = 0; i < kSlots; ++i)
            shared_.slots[static_cast<std::size_t>(i)] = {static_cast<Source>(p.whole(P::mod1Source + i * kSlotParams)), static_cast<Target>(p.whole(P::mod1Target + i * kSlotParams)), p.percent(P::mod1Amount + i * kSlotParams)};
        const double beatsPerFrame = info.bpm / (60.0 * info.sampleRate);
        for (int i = 0; i < kLfos; ++i) {
            const auto l = static_cast<std::size_t>(i);
            const int offset = i * kLfoParams;
            shared_.lfoUsed[l] = p.whole(P::lfo1Target + offset) != 0 && p[P::lfo1Amount + offset] != 0.0f;
            for (const Slot& slot : shared_.slots)
                if (slot.source == static_cast<Source>(static_cast<int>(Source::lfo1) + i) || slot.target == static_cast<Target>(static_cast<int>(Target::lfo1Amount) + i)) shared_.lfoUsed[l] = true;
            if (p.on(P::lfo1Sync + offset)) {
                const double beats = kNoteValues[static_cast<std::size_t>(p.whole(P::lfo1Beats + offset))].beats;
                shared_.lfoStep[l] = beatsPerFrame * kTick / beats;
                shared_.lfoCycles[l] = info.playing ? (info.beat + frame * beatsPerFrame) / beats : shared_.lfoCycles[l] + shared_.lfoStep[l];
            } else {
                shared_.lfoStep[l] = static_cast<double>(p[P::lfo1Rate + offset]) * kTick / info.sampleRate;
                shared_.lfoCycles[l] += shared_.lfoStep[l];
            }
        }
    }

    void render(float* left, float* right, int n) noexcept {
        std::fill_n(left, n, 0.0f);
        std::fill_n(right, n, 0.0f);
        for (auto& v : pool_.voices)
            if (v.active()) v.render(left, right, n);
        output_.process(left, right, n);
    }

    void publish(const ProcessInfo& info, const float* left, const float* right) noexcept {
        publishVisuals(visuals, left, right, info.frames, pool_.activeCount());
        for (int i = 0; i < kLfos; ++i) {
            const auto shape = static_cast<LfoShape>(shared_.params.whole(P::lfo1Shape + i * kLfoParams));
            visuals.values[static_cast<std::size_t>(i)].store(lfoValue(shape, shared_.lfoCycles[static_cast<std::size_t>(i)], kSeed + static_cast<std::uint32_t>(i)), std::memory_order_relaxed);
        }
        const PolyVoice* voice = shared_.newest;
        const bool sounds = voice && voice->active();
        visuals.values[2].store(sounds ? voice->filterEnvelope() : 0.0f, std::memory_order_relaxed);
        visuals.values[3].store(sounds ? voice->cutoff() : shared_.params[P::cutoff], std::memory_order_relaxed);
    }

    Shared shared_;
    Pool pool_;
    TickClock clock_;
    Dip dip_;
    bool structured_ = false;
    OutputStage output_;
    std::atomic<double> tail_{0.0};
};

// -------------------------------------------------------------------------------------- parameters
const std::vector<ParamSpec>& paramSpecs() {
    static const std::vector<ParamSpec> specs = [] {
        std::vector<ParamSpec> list(static_cast<std::size_t>(P::count));
        const auto add = [&](P p, ParamSpec spec) { list[static_cast<std::size_t>(p)] = std::move(spec); };
        const std::vector<std::string> waves = {"saw", "pulse", "triangle", "sine", "supersaw"}, wavesZh = {"锯齿", "脉冲", "三角", "正弦", "超级锯齿"};

        for (int o = 0; o < 2; ++o) {
            const int offset = o * (static_cast<int>(P::osc2Wave) - static_cast<int>(P::osc1Wave));
            const std::string n = std::to_string(o + 1), id = "osc" + n, group = "Osc " + n, groupZh = "振荡器 " + n;
            add(P::osc1Wave + offset, ParamSpec::choice(id + "_wave", "Wave", "波形", waves, 0, wavesZh).in(group, groupZh).tip("Waveform of oscillator " + n + "; the supersaw is seven detuned saws in one."));
            add(P::osc1Octave + offset, ParamSpec::whole(id + "_octave", "Octave", "八度", -3, 3, 0, "oct").in(group, groupZh).tip("Shifts oscillator " + n + " by whole octaves."));
            add(P::osc1Semi + offset, ParamSpec::whole(id + "_semi", "Semi", "半音", -12, 12, 0, "st").in(group, groupZh).tip("Shifts oscillator " + n + " by semitones, e.g. 7 for a fifth."));
            add(P::osc1Fine + offset, ParamSpec::linear(id + "_fine", "Fine", "微调", -100, 100, o == 0 ? 0 : 7, "ct").in(group, groupZh).tip("Fine tuning of oscillator " + n + "; a few cents against the other oscillator make the sound fuller."));
            add(P::osc1Shape + offset, ParamSpec::percent(id + "_shape", "Shape", "形状", 50).in(group, groupZh).tip("Pulse: width, 50% is a square. Supersaw: how far the seven saws are detuned. No effect on the other waves."));
        }
        add(P::osc2Sync, ParamSpec::toggle("osc2_sync", "Sync", "硬同步", false).in("Osc 2", "振荡器 2").tip("Hard sync: oscillator 2 restarts with every cycle of oscillator 1; sweep its pitch for screaming leads."));

        add(P::mix, ParamSpec::percent("osc_mix", "Mix", "混合", 40).in("Mixer", "混合").tip("Balance of the oscillators: 0% only oscillator 1, 100% only oscillator 2."));
        add(P::oscLevel, ParamSpec::percent("osc_level", "Level", "电平", 100).in("Mixer", "混合").tip("Level of both oscillators; at 0% only sub, noise and ring modulation are left."));
        add(P::ring, ParamSpec::percent("ring_mod", "Ring", "环形调制", 0).in("Mixer", "混合").tip("Adds oscillator 1 multiplied by oscillator 2: metallic and bell-like tones."));
        add(P::sub, ParamSpec::percent("sub_level", "Sub", "超低音", 0).in("Mixer", "混合").tip("Level of the sub oscillator below oscillator 1, for weight in the bass."));
        add(P::subWave, ParamSpec::choice("sub_wave", "Sub Wave", "超低音波形", {"sine", "triangle", "square"}, 0, {"正弦", "三角", "方波"}).in("Mixer", "混合").tip("Waveform of the sub oscillator: sine is the deepest, square the most audible on small speakers."));
        add(P::subOctave, ParamSpec::choice("sub_octave", "Sub Octave", "超低音八度", {"-1", "-2"}, 0).in("Mixer", "混合").tip("How many octaves the sub oscillator sounds below the note."));
        add(P::noise, ParamSpec::percent("noise_level", "Noise", "噪声", 0).in("Mixer", "混合").tip("Level of the noise generator: breath, air and effects."));
        add(P::noiseColor, ParamSpec::percent("noise_color", "Color", "噪声音色", 0, -100, 100).in("Mixer", "混合").tip("Tone of the noise: negative is dark, 0 white, positive thin and bright."));

        add(P::unison, ParamSpec::whole("unison", "Unison", "齐奏", 1, 7, 1).in("Unison", "齐奏").tip("Number of detuned copies of both oscillators per note."));
        add(P::detune, ParamSpec::linear("uni_detune", "Detune", "失谐", 0, 100, 14, "ct").in("Unison", "齐奏").tip("Distance of the outermost unison copies from the note."));
        add(P::spread, ParamSpec::percent("uni_spread", "Spread", "展开", 60).in("Unison", "齐奏").tip("Spreads unison copies, the saws of a supersaw and the noise over the stereo field."));
        add(P::phase, ParamSpec::percent("uni_phase", "Phase", "随机相位", 100).in("Unison", "齐奏").tip("Random start phase: 0% starts every note the same way with a hard attack, 100% is softer and different each time."));
        add(P::drift, ParamSpec::percent("drift", "Drift", "漂移", 15).in("Unison", "齐奏").tip("Slow random changes of tuning and cutoff, like warm analog circuits."));

        add(P::filterType, ParamSpec::choice("filter_type", "Filter", "滤波器", {"low pass", "band pass", "high pass", "notch", "ladder"}, 0, {"低通", "带通", "高通", "陷波", "梯形"}).in("Filter", "滤波").tip("Kind of filter; the ladder is a low pass that saturates and whistles at high resonance."));
        add(P::filterSlope, ParamSpec::choice("filter_slope", "Slope", "斜率", {"12 dB", "24 dB"}, 1).in("Filter", "滤波").tip("Steepness per octave: 12 dB is open and bright, 24 dB cuts more clearly."));
        add(P::cutoff, ParamSpec::freq("cutoff", "Cutoff", "截止频率", 20, 20000, 2400).in("Filter", "滤波").tip("Corner frequency of the filter before envelope, keys and modulation."));
        add(P::resonance, ParamSpec::percent("resonance", "Resonance", "共振", 12).in("Filter", "滤波").tip("Emphasises the cutoff frequency; the ladder starts to whistle near 100%."));
        add(P::drive, ParamSpec::percent("drive", "Drive", "过载", 0).in("Filter", "滤波").tip("Saturation in the filter: thicker, louder harmonics."));
        add(P::filterKey, ParamSpec::percent("filter_key", "Key Track", "键盘跟踪", 40).in("Filter", "滤波").tip("How much the cutoff follows the played note; 100% keeps the tone equal over the keyboard."));
        add(P::filterEnv, ParamSpec::linear("filter_env", "Env", "包络量", -96, 96, 24, "st").in("Filter", "滤波").tip("How far the filter envelope moves the cutoff, in semitones; negative closes the filter."));
        add(P::filterVelocity, ParamSpec::percent("filter_velocity", "Velocity", "力度", 25).in("Filter", "滤波").tip("Softer notes sound darker: at 100% the softest note is four octaves darker."));

        const auto envelope = [&](P first, const std::string& prefix, const std::string& group, const std::string& groupZh, const std::string& what, double a, double d, double s, double r) {
            add(first, ParamSpec::time(prefix + "attack", "Attack", "起音", 0.5, 10000, a).in(group, groupZh).tip("Time " + what + " takes to rise."));
            add(first + 1, ParamSpec::time(prefix + "decay", "Decay", "衰减", 5, 20000, d).in(group, groupZh).tip("Time " + what + " takes to fall to the sustain level (a full fall of 80 dB)."));
            add(first + 2, ParamSpec::percent(prefix + "sustain", "Sustain", "延音", s).in(group, groupZh).tip("Where " + what + " stays while the key is held."));
            add(first + 3, ParamSpec::time(prefix + "release", "Release", "释音", 5, 20000, r).in(group, groupZh).tip("Time " + what + " takes to fall to zero after the key is released."));
        };
        envelope(P::filterAttack, "filter_", "Filter Env", "滤波包络", "the filter envelope", 1, 1400, 25, 900);
        envelope(P::attack, "", "Amp Env", "音量包络", "the volume", 2, 2600, 70, 450);

        const std::vector<std::string> targets = {"off", "pitch", "osc 2 pitch", "cutoff", "resonance", "width", "osc mix", "noise", "amp", "pan", "detune"};
        const std::vector<std::string> targetsZh = {"关", "音高", "振荡器 2 音高", "截止频率", "共振", "脉宽", "振荡器混合", "噪声", "音量", "声像", "失谐"};
        for (int i = 0; i < kLfos; ++i) {
            const int offset = i * kLfoParams;
            const std::string n = std::to_string(i + 1), id = "lfo" + n, group = "LFO " + n;
            add(P::lfo1Shape + offset, ParamSpec::choice(id + "_shape", "Shape", "波形", lfoShapeNames(), 0, lfoShapeNamesZh()).in(group, group).tip("Waveform of LFO " + n + "."));
            auto rate = ParamSpec::freq(id + "_rate", "Rate", "速率", 0.02, 40, i == 0 ? 5 : 0.4);
            add(P::lfo1Rate + offset, std::move(rate).in(group, group).tip("Speed of LFO " + n + " when it does not follow the tempo."));
            add(P::lfo1Sync + offset, ParamSpec::toggle(id + "_sync", "Sync", "同步", false).in(group, group).tip("Follows the song tempo with the note value set by Beats, locked to the song position."));
            add(P::lfo1Beats + offset, ParamSpec::choice(id + "_beats", "Beats", "音符时值", noteValueNames(), 7).in(group, group).tip("Length of one cycle when Sync is on; T = triplet, a dot = dotted."));
            auto fade = ParamSpec::linear(id + "_fade", "Fade In", "淡入", 0, 5000, 0, "ms");
            fade.curve = ParamSpec::Curve::square;
            add(P::lfo1Fade + offset, std::move(fade).in(group, group).tip("Time after the start of a note until LFO " + n + " has its full effect."));
            add(P::lfo1Retrigger + offset, ParamSpec::toggle(id + "_retrigger", "Retrigger", "重触发", false).in(group, group).tip("Restarts LFO " + n + " with every note; off = all notes share one LFO."));
            add(P::lfo1Target + offset, ParamSpec::choice(id + "_target", "Target", "目标", targets, i == 0 ? 1 : 3, targetsZh).in(group, group).tip("What LFO " + n + " moves."));
            add(P::lfo1Amount + offset, ParamSpec::percent(id + "_amount", "Amount", "深度", 0, -100, 100).in(group, group).tip("Depth of LFO " + n + ". 100% = 2 octaves of pitch (8% is a gentle vibrato), 5 octaves of cutoff, or the full range."));
        }

        auto slotTargets = targets, slotTargetsZh = targetsZh;
        for (const char* t : {"lfo 1 amount", "lfo 2 amount"}) slotTargets.emplace_back(t);
        for (const char* t : {"LFO 1 深度", "LFO 2 深度"}) slotTargetsZh.emplace_back(t);
        const std::vector<std::string> sources = {"off", "velocity", "wheel", "pressure", "key", "filter env", "amp env", "lfo 1", "lfo 2", "random", "bend"};
        const std::vector<std::string> sourcesZh = {"关", "力度", "调制轮", "触后", "音高位置", "滤波包络", "音量包络", "LFO 1", "LFO 2", "随机", "弯音轮"};
        for (int i = 0; i < kSlots; ++i) {
            const int offset = i * kSlotParams;
            const std::string n = std::to_string(i + 1), id = "mod" + n;
            add(P::mod1Source + offset, ParamSpec::choice(id + "_source", "Source " + n, "来源 " + n, sources, 0, sourcesZh).in("Modulation", "调制").tip("What controls modulation slot " + n + "; random is a new value for each note."));
            add(P::mod1Target + offset, ParamSpec::choice(id + "_target", "Target " + n, "目标 " + n, slotTargets, 0, slotTargetsZh).in("Modulation", "调制").tip("What modulation slot " + n + " moves."));
            add(P::mod1Amount + offset, ParamSpec::percent(id + "_amount", "Amount " + n, "深度 " + n, 0, -100, 100).in("Modulation", "调制").tip("Depth of modulation slot " + n + ", with the same ranges as the LFO amounts; osc 2 pitch moves up to 4 octaves."));
        }

        add(P::mode, ParamSpec::choice("mode", "Mode", "模式", {"poly", "mono", "legato"}, 0, {"复音", "单音", "连音"}).in("Voice", "演奏").tip("Poly plays chords; mono one note at a time; legato is mono without a new attack (and with glide) between overlapping notes."));
        add(P::voices, ParamSpec::whole("voices", "Voices", "复音数", 1, kMaxVoices, 16).in("Voice", "演奏").tip("Most notes that sound at the same time in poly mode."));
        auto glide = ParamSpec::linear("glide", "Glide", "滑音", 0, 2000, 0, "ms");
        glide.curve = ParamSpec::Curve::square;
        add(P::glide, std::move(glide).in("Voice", "演奏").tip("Time to slide from the previous note to the new one."));
        add(P::bendRange, ParamSpec::whole("bend_range", "Bend", "弯音范围", 0, 24, 2, "st").in("Voice", "演奏").tip("Range of the pitch wheel in both directions."));
        add(P::wheelVibrato, ParamSpec::linear("wheel_vibrato", "Vibrato", "调制轮颤音", 0, 100, 30, "ct").in("Voice", "演奏").tip("Depth of the vibrato that the modulation wheel adds."));
        add(P::velocity, ParamSpec::percent("velocity", "Velocity", "力度", 60).in("Voice", "演奏").tip("How much the volume depends on how hard a note is played."));
        add(P::width, ParamSpec::percent("width", "Width", "立体声宽度", 100, 0, 200).in("Output", "输出").tip("Stereo width of the result: 0% mono, 100% as it is, 200% extra wide."));
        add(P::gain, ParamSpec::db("gain", "Gain", "增益", -36, 18, 0).in("Output", "输出").tip("Output level of the instrument."));
        return list;
    }();
    return specs;
}

}  // namespace

DeviceSpec polySynthSpec() {
    DeviceSpec d;
    d.type = "poly";
    d.name = "Poly Synth";
    d.nameZh = "复音合成器";
    d.kind = DeviceKind::instrument;
    d.category = "Synth";
    d.categoryZh = "合成器";
    d.icon = "wave-sawtooth";
    d.help = "The main synthesizer for modern production: two oscillators with unison and supersaw, sub, noise, sync and ring modulation, "
             "multimode filter, two envelopes, two LFOs and a modulation matrix. Start from a preset: basses, leads, pads, plucks, keys, brass, strings, arps and effects.";
    d.params = paramSpecs();
    d.presets = polySynthPresets();
    d.create = [] { return std::make_unique<PolySynth>(); };
    return d;
}

}  // namespace bitlody::analog
