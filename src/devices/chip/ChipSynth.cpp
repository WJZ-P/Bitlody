// The chip synth: parameters, output stage and description. The notes themselves are in ChipVoice.h.
//
// DeviceVisuals::values: 0 = step of the arpeggio (-1 = none), 1 = pulse width of oscillator 1 (0..1),
// 2 = loudness of the newest note (0..1).
#include "devices/chip/ChipInstruments.h"
#include "devices/chip/ChipState.h"
#include "devices/chip/ChipVoice.h"
#include "devices/chip/Common.h"
#include "devices/chip/LofiConverter.h"
#include "devices/chip/Presets.h"
#include "dsp/Filters.h"
#include "dsp/Voices.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace bitlody {

namespace {

using namespace chip;

enum Param {
    pWave1, pDuty1, pWidth1,
    pWave2, pDuty2, pWidth2, pInterval, pDetune, pMix,
    pOctave, pTune, pBendRange, pGlide, pSweep, pSweepTime, pVibrato, pVibratoRate, pVibratoDelay,
    pMode, pUnison, pUnisonDetune, pSpread, pVelocity,
    pAttack, pDecay, pSustain, pRelease, pVolumeSteps,
    pArp, pArpSync, pArpRate, pDutySeq, pDutyRate, pBurst, pBurstTime,
    pBits, pRate, pTone, pAuthentic, pVolume,
    pCount
};

const std::vector<ParamSpec>& paramTable() {
    static const std::vector<ParamSpec> table = [] {
        const std::vector<std::string> waves = {"pulse", "triangle", "saw", "noise", "short noise", "wavetable"}, wavesZh = {"脉冲", "三角", "锯齿", "噪声", "短噪声", "波表"};
        const std::vector<std::string> duties = {"12.5%", "25%", "50%", "75%", "free"}, dutiesZh = {"12.5%", "25%", "50%", "75%", "自由"};
        const std::vector<std::string> macro = {"off", "loop", "once"}, macroZh = {"关", "循环", "单次"};
        const auto squared = [](ParamSpec p) { p.curve = ParamSpec::Curve::square; return p; };

        std::vector<ParamSpec> t(pCount);
        t[pWave1] = ParamSpec::choice("wave1", "Wave", "波形", waves, 0, wavesZh).in("Oscillator 1", "振荡器 1").tip("Sound source: pulse, the 4-bit staircase triangle of the NES, saw, shift register noise (its pitch follows the keys), short noise (metallic, plays in tune) or the wave drawn in the device state.");
        t[pDuty1] = ParamSpec::choice("duty1", "Duty", "占空比", duties, 2, dutiesZh).in("Oscillator 1", "振荡器 1").tip("Pulse width: 50% is hollow and full, 25% bright, 12.5% thin and nasal; free uses the Width knob.");
        t[pWidth1] = ParamSpec::percent("width1", "Width", "脉宽", 50, 5, 95).in("Oscillator 1", "振荡器 1").tip("Pulse width when Duty is set to free. Automate it for pulse width modulation.");

        t[pWave2] = ParamSpec::choice("wave2", "Wave", "波形", waves, 0, wavesZh).in("Oscillator 2", "振荡器 2").tip("Sound source of the second oscillator, heard when Mix is above 0.");
        t[pDuty2] = ParamSpec::choice("duty2", "Duty", "占空比", duties, 1, dutiesZh).in("Oscillator 2", "振荡器 2").tip("Pulse width of the second oscillator.");
        t[pWidth2] = ParamSpec::percent("width2", "Width", "脉宽", 50, 5, 95).in("Oscillator 2", "振荡器 2").tip("Pulse width of the second oscillator when its Duty is set to free.");
        t[pInterval] = ParamSpec::whole("interval", "Interval", "音程", -36, 36, 0, "st").in("Oscillator 2", "振荡器 2").tip("Pitch of the second oscillator relative to the first in semitones: 12 is an octave, 7 a fifth.");
        t[pDetune] = ParamSpec::linear("detune", "Detune", "失谐", -100, 100, 7, "ct").in("Oscillator 2", "振荡器 2").tip("Fine tuning of the second oscillator. A few cents make the sound wider and livelier.");
        t[pMix] = ParamSpec::percent("mix", "Mix", "混合", 0).in("Oscillator 2", "振荡器 2").tip("Balance of the oscillators: 0% only the first, 50% both, 100% only the second.");

        t[pOctave] = ParamSpec::whole("octave", "Octave", "八度", -3, 3, 0).in("Pitch", "音高").tip("Transposes the instrument by octaves.");
        t[pTune] = ParamSpec::linear("tune", "Fine tune", "微调", -100, 100, 0, "ct").in("Pitch", "音高").tip("Tuning of the whole instrument.");
        t[pBendRange] = ParamSpec::whole("bend_range", "Bend range", "弯音范围", 0, 24, 2, "st").in("Pitch", "音高").tip("How far the pitch wheel bends.");
        t[pGlide] = squared(ParamSpec::linear("glide", "Glide", "滑音", 0, 2000, 0, "ms")).in("Pitch", "音高").tip("Time to slide from the previous note to the next. In legato mode only tied notes slide.");
        t[pSweep] = ParamSpec::linear("sweep", "Sweep", "扫频", -48, 48, 0, "st").in("Pitch", "音高").tip("Every note starts this far from its pitch and reaches it within the sweep time. Positive falls (laser, drum), negative rises (jump).");
        t[pSweepTime] = ParamSpec::time("sweep_time", "Sweep time", "扫频时间", 5, 3000, 120).in("Pitch", "音高").tip("Duration of the pitch sweep.");
        t[pVibrato] = squared(ParamSpec::linear("vibrato", "Vibrato", "颤音", 0, 200, 0, "ct")).in("Pitch", "音高").tip("Depth of the vibrato. The modulation wheel and key pressure add up to 50 cents.");
        t[pVibratoRate] = ParamSpec::freq("vibrato_rate", "Vibrato rate", "颤音速度", 0.1, 30, 5.5).in("Pitch", "音高").tip("Speed of the vibrato.");
        t[pVibratoDelay] = squared(ParamSpec::linear("vibrato_delay", "Vibrato delay", "颤音延迟", 0, 3000, 250, "ms")).in("Pitch", "音高").tip("Time before the vibrato sets in; it then grows gently. At 0 it is there at once.");

        t[pMode] = ParamSpec::choice("mode", "Mode", "发声", {"poly", "mono", "legato"}, 0, {"复音", "单音", "连音"}).in("Voice", "声部").tip("poly plays chords of up to 16 notes, mono one note at a time, legato one note without a new attack while the keys overlap.");
        t[pUnison] = ParamSpec::whole("unison", "Unison", "齐奏", 1, kMaxUnison, 1).in("Voice", "声部").tip("Copies of each oscillator, slightly out of tune with each other.");
        t[pUnisonDetune] = ParamSpec::linear("unison_detune", "Unison detune", "齐奏失谐", 0, 100, 14, "ct").in("Voice", "声部").tip("Pitch distance between the outermost unison copies.");
        t[pSpread] = ParamSpec::percent("spread", "Spread", "声场", 50).in("Voice", "声部").tip("Stereo width: spreads the unison copies, or the two oscillators against each other.");
        t[pVelocity] = ParamSpec::percent("velocity", "Velocity", "力度", 60).in("Voice", "声部").tip("How much soft playing lowers the volume.");

        t[pAttack] = ParamSpec::time("attack", "Attack", "起音", 0.5, 5000, 1).in("Envelope", "包络").tip("Time to reach full volume.");
        t[pDecay] = ParamSpec::time("decay", "Decay", "衰减", 2, 10000, 250).in("Envelope", "包络").tip("Time to fall from full volume to the sustain level.");
        t[pSustain] = ParamSpec::percent("sustain", "Sustain", "延音", 70).in("Envelope", "包络").tip("Volume while the key is held.");
        t[pRelease] = ParamSpec::time("release", "Release", "释音", 2, 10000, 80).in("Envelope", "包络").tip("Time to fade out after the key is released.");
        t[pVolumeSteps] = ParamSpec::toggle("volume_steps", "16 levels", "16 级音量", false).in("Envelope", "包络").tip("The volume moves in the 16 steps of the original hardware instead of smoothly.");

        t[pArp] = ParamSpec::choice("arp", "Arpeggio", "琶音", macro, 0, macroZh).in("Macros", "宏").tip("Steps every note through the semitones listed as \"arp\" in the device state: the classic way to play a chord with one voice. once stays on the last step.");
        t[pArpSync] = ParamSpec::choice("arp_sync", "Arp step", "琶音步长", syncNames(), 0, syncNamesZh()).in("Macros", "宏").tip("Length of an arpeggio step as a note value; free uses the arp speed in Hz.");
        t[pArpRate] = ParamSpec::freq("arp_rate", "Arp speed", "琶音速度", 1, 120, 30).in("Macros", "宏").tip("Arpeggio steps per second when Arp step is free. 60 Hz is one step per video frame.");
        t[pDutySeq] = ParamSpec::choice("duty_seq", "Duty sequence", "占空比序列", macro, 0, macroZh).in("Macros", "宏").tip("Steps the width of both pulses through the list \"duty\" in the device state, for a moving or plucked tone.");
        t[pDutyRate] = ParamSpec::freq("duty_rate", "Duty speed", "占空比速度", 1, 120, 20).in("Macros", "宏").tip("Steps per second of the duty sequence.");
        t[pBurst] = ParamSpec::percent("burst", "Noise burst", "噪声冲击", 0).in("Macros", "宏").tip("Short noise at the start of every note, like the consonant of a syllable.");
        t[pBurstTime] = ParamSpec::time("burst_time", "Burst time", "冲击时长", 2, 500, 25).in("Macros", "宏").tip("Length of the noise burst.");

        t[pBits] = ParamSpec::whole("bits", "Bits", "位深", 2, 16, 16, "bit").in("Output", "输出").tip("Resolution of the output: 16 is clean, 4 to 6 is crunchy.");
        t[pRate] = ParamSpec::freq("rate", "Sample rate", "采样率", 1000, 48000, 48000).in("Output", "输出").tip("Sample rate of the output converter. Low values add the metallic mirror tones of old samplers; the maximum is off.");
        t[pTone] = ParamSpec::freq("tone", "Tone", "音色", 200, 20000, 20000).in("Output", "输出").tip("Gentle low-pass filter at the very end. Lower it for warm, round sounds.");
        t[pAuthentic] = ParamSpec::toggle("authentic", "Authentic", "原汁原味", false).in("Output", "输出").tip("Keeps the aliasing of cheap hardware: high notes get rough and gain out-of-tune overtones. Off is clean.");
        t[pVolume] = ParamSpec::db("volume", "Volume", "音量", -48, 12, 0).in("Output", "输出").tip("Output level.");
        return t;
    }();
    return table;
}

class ChipSynth final : public DeviceProcessor {
public:
    ChipSynth() : blep_(BlepTable::instance()), standard_(parseChipState(Json(), {})) {
        for (std::size_t i = 0; i < params_.size(); ++i) params_[i] = static_cast<float>(paramTable()[i].def);
        patch_.state = &standard_;
        for (auto& v : pool_.voices) v.attach(patch_);
    }

    void prepare(double sampleRate, int) override {
        patch_.sampleRate = sampleRate;
        patch_.smoothing = approachAmount(0.005, sampleRate / kTick);
        patch_.panSmoothing = approachAmount(0.02, sampleRate / kTick);
        for (auto& v : pool_.voices) v.prepare(sampleRate);
        for (auto& c : channels_) c.dc.prepare(sampleRate);
        volume_.prepare(sampleRate, 5.0);
        update();
        reset();
    }

    void setState(const Json& state, const DeviceHost& host) override { state_.publish(std::make_unique<const ChipState>(parseChipState(state, host.report))); }

    void setParam(int index, float value) override {
        if (index < 0 || index >= pCount) return;
        params_[static_cast<std::size_t>(index)] = value;
        dirty_ = true;
    }

    void reset() noexcept override {
        pool_.killAll();
        for (auto& v : pool_.voices) v.silence();
        patch_.lastPitch = -1.0f;
        patch_.newest = nullptr;
        controllers_ = {};
        if (dirty_) update();
        followControllers();
        for (auto& c : channels_) { c.converter.clear(); c.tone.reset(); c.dc.reset(); }
        converterPhase_ = 0.0;
        outputTicks_ = 0;
        monitor_.reset();
        settle();
    }

    void process(const ProcessInfo& info, EventBuffer& events, float* left, float* right) noexcept override {
        if (const ChipState* s = state_.current()) patch_.state = s;
        const bool asleep = monitor_.asleep();
        if (asleep && events.empty()) {
            std::fill_n(left, info.frames, 0.0f);
            std::fill_n(right, info.frames, 0.0f);
            sleep(info.frames);
            return;
        }
        if (dirty_) update();
        if (asleep) settle();
        patch_.arpStep = syncedRate(choice(pArpSync), params_[pArpRate], info.bpm) * kTick / patch_.sampleRate;

        std::fill_n(left, info.frames, 0.0f);
        std::fill_n(right, info.frames, 0.0f);
        splitAtEvents(events, info.frames,
            [&](int from, int count) {
                for (auto& v : pool_.voices)
                    if (v.active()) v.render(left + from, right + from, count);
            },
            [&](const Event& e) {
                controllers_.handle(e);
                followControllers();
                pool_.handle(e);
            });
        finish(left, right, info.frames);

        const ChipVoice* v = patch_.newest;
        const bool sounding = v && v->active();
        visuals.values[0].store(sounding ? static_cast<float>(v->arpStep()) : -1.0f, std::memory_order_relaxed);
        visuals.values[1].store(sounding ? v->width() : patch_.target[sWidth1], std::memory_order_relaxed);
        visuals.values[2].store(sounding ? std::min(1.0f, v->loudness() * 3.0f) : 0.0f, std::memory_order_relaxed);
        monitor_.publish(visuals, left, right, info.frames, pool_.activeCount());
    }

    int latency() const noexcept override { return 2 * BlepTable::kDelay; }     // band-limited jumps of the oscillators and of the converter
    double tailSeconds() const noexcept override { return tail_.load(std::memory_order_relaxed); }

private:
    int choice(Param p) const noexcept { return static_cast<int>(params_[p] + 0.5f); }
    bool on(Param p) const noexcept { return params_[p] >= 0.5f; }

    // Translates the parameters for the voices.
    void update() noexcept {
        dirty_ = false;
        const double ticksPerSecond = patch_.sampleRate / kTick;
        const auto ticks = [&](Param p) { return static_cast<float>(params_[p] * 0.001 * ticksPerSecond); };
        const auto width = [&](Param duty, Param free) {
            constexpr std::array<float, 4> kDuty = {0.125f, 0.25f, 0.5f, 0.75f};
            const int d = choice(duty);
            return d >= 0 && d < 4 ? kDuty[static_cast<std::size_t>(d)] : params_[free] * 0.01f;
        };
        ChipPatch& p = patch_;
        p.blep = on(pAuthentic) ? nullptr : &blep_;
        p.shape.wave = {static_cast<ChipWave>(std::clamp(choice(pWave1), 0, 5)), static_cast<ChipWave>(std::clamp(choice(pWave2), 0, 5))};
        p.shape.unison = std::clamp(choice(pUnison), 1, kMaxUnison);
        p.target[sWidth1] = width(pDuty1, pWidth1);
        p.target[sWidth2] = width(pDuty2, pWidth2);
        p.target[sMix] = params_[pMix] * 0.01f;
        p.target[sDetune] = params_[pInterval] + params_[pDetune] * 0.01f;
        p.target[sUnisonDetune] = params_[pUnisonDetune] * 0.01f;
        p.target[sSpread] = params_[pSpread] * 0.01f;
        p.target[sVibrato] = params_[pVibrato] * 0.01f;
        p.target[sBurst] = params_[pBurst] * 0.01f;
        p.mode = static_cast<PlayMode>(std::clamp(choice(pMode), 0, 2));
        p.transpose = 12.0f * params_[pOctave] + 0.01f * params_[pTune];
        p.glideTicks = ticks(pGlide);
        p.sweep = params_[pSweep];
        p.sweepStep = 1.0f / std::max(1.0f, ticks(pSweepTime));
        p.vibrato.set(params_[pVibratoRate], params_[pVibratoDelay] * 0.001, ticksPerSecond);
        p.velocity = params_[pVelocity] * 0.01f;
        p.volumeSteps = on(pVolumeSteps);
        p.arp = static_cast<Macro>(std::clamp(choice(pArp), 0, 2));
        p.dutySeq = static_cast<Macro>(std::clamp(choice(pDutySeq), 0, 2));
        p.dutyStep = params_[pDutyRate] / ticksPerSecond;
        p.burstDecay = std::exp(-6.9f / std::max(1.0f, ticks(pBurstTime)));
        for (auto& v : pool_.voices) v.setEnvelope(params_[pAttack], params_[pDecay], params_[pSustain] * 0.01f, params_[pRelease]);
        pool_.setMode(static_cast<Pool::Mode>(p.mode));
        followControllers();
        toneTarget_ = std::log2(std::max(20.0f, params_[pTone]));
        volume_.set(static_cast<float>(dbToGain(params_[pVolume])));
        tail_.store(0.001 * std::max(params_[pRelease], params_[pBurst] > 0.0f ? params_[pBurstTime] : 0.0f), std::memory_order_relaxed);
    }

    void followControllers() noexcept {
        patch_.target[sBend] = controllers_.bend * params_[pBendRange];
        patch_.target[sWheel] = controllers_.modulation() * 0.5f;
    }

    double converterStep() const noexcept { return params_[pRate] >= paramTable()[pRate].max ? 1.0 : params_[pRate] / patch_.sampleRate; }

    // While nothing sounds the output stage may jump to its settings.
    void settle() noexcept {
        toneOctave_ = toneTarget_;
        toneReady_ = false;
        volume_.snap();
    }
    // Keeps the clocks running, so that the sound after a pause does not depend on the block size.
    void sleep(int frames) noexcept {
        converterPhase_ += converterStep() * frames;
        converterPhase_ -= std::floor(converterPhase_);
        outputTicks_ = (outputTicks_ + kTick - frames % kTick) % kTick;
    }

    // Converter, tone filter and volume for the sum of all voices.
    void finish(float* left, float* right, int frames) noexcept {
        const double step = converterStep();
        const int bits = choice(pBits);
        const std::array<float*, 2> out = {left, right};
        for (int done = 0; done < frames;) {
            if (outputTicks_ == 0) {
                outputTicks_ = kTick;
                if (approach(toneOctave_, toneTarget_, patch_.smoothing) || !toneReady_) {
                    for (auto& c : channels_) c.tone.set(std::exp2(toneOctave_), 0.7071, patch_.sampleRate);
                    toneReady_ = true;
                }
            }
            const int count = std::min(frames - done, outputTicks_);
            double phase = converterPhase_;
            for (std::size_t c = 0; c < 2; ++c) {
                float* x = out[c] + done;
                phase = channels_[c].converter.process(x, count, converterPhase_, step, bits, patch_.blep);     // same for both
                for (int i = 0; i < count; ++i) x[i] = channels_[c].dc.process(channels_[c].tone.process(x[i]).low);
            }
            converterPhase_ = phase;
            for (int i = 0; i < count; ++i) {
                const float gain = volume_.next();
                left[done + i] *= gain;
                right[done + i] *= gain;
            }
            outputTicks_ -= count;
            done += count;
        }
    }

    using Pool = dsp::VoicePool<ChipVoice, 16>;
    struct Channel { LofiConverter converter; dsp::Svf tone; dsp::DcBlocker dc; };

    const BlepTable& blep_;
    const ChipState standard_;                  // until the first setState()
    Handover<ChipState> state_;
    std::array<float, pCount> params_{};
    bool dirty_ = true;
    ChipPatch patch_;
    Pool pool_;
    Controllers controllers_;
    std::array<Channel, 2> channels_;
    OutputMonitor monitor_;
    double converterPhase_ = 0.0;
    int outputTicks_ = 0;                       // samples until the tone filter is updated
    float toneOctave_ = 0.0f, toneTarget_ = 0.0f;   // log2 of the cutoff
    bool toneReady_ = false;
    Smoothed volume_;
    std::atomic<double> tail_{0.0};
};

}  // namespace

DeviceSpec chipSynthSpec() {
    DeviceSpec s;
    s.type = "chip";
    s.name = "Chip Synth";
    s.nameZh = "芯片合成器";
    s.kind = DeviceKind::instrument;
    s.category = "Synth";
    s.categoryZh = "合成器";
    s.icon = "game-controller";
    s.help = "The sound of 8-bit game consoles: pulse waves, a 4-bit triangle, shift register noise and hand-drawn 32-step waves, with arpeggio and duty macros, pitch sweeps and noise bursts. "
             "Use it for leads, basses, fast chord arpeggios, bells, soft pads, plucks and game sound effects. Clean by default; Authentic, Bits and Sample rate add grit.";
    s.params = paramTable();
    s.presets = chipPresets();
    s.stateHelp = chipStateHelp();
    s.create = [] { return std::make_unique<ChipSynth>(); };
    return s;
}

}  // namespace bitlody
