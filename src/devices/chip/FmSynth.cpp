// The FM synth: parameters, oversampling and description. The notes themselves are in FmVoice.h.
//
// DeviceVisuals::values: 0..3 = level of operators 1..4 of the newest note (0..1), 4 = its LFO (-1..1).
#include "devices/chip/ChipInstruments.h"
#include "devices/chip/Common.h"
#include "devices/chip/FmVoice.h"
#include "devices/chip/HalfBand.h"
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
#include <utility>
#include <vector>

namespace bitlody {

namespace {

using namespace chip;

enum OperatorParam { oWave, oCoarse, oFine, oFixed, oHz, oDetune, oLevel, oVelocity, oLevelScale, oAttack, oDecay, oSustain, oRelease, oRateScale, oTremolo, oCount };

enum Param {
    pAlgorithm, pFeedback,
    pOperators,                                         // kOperators blocks of oCount parameters
    pOctave = pOperators + kOperators * oCount, pTune, pBendRange, pGlide, pSweep, pSweepTime, pMode, pSpread,
    pLfoWave, pLfoRate, pLfoDelay, pLfoPitch, pLfoAmp,
    pDac, pVolume,
    pCount
};

const std::vector<ParamSpec>& paramTable() {
    static const std::vector<ParamSpec> table = [] {
        const auto squared = [](ParamSpec p) { p.curve = ParamSpec::Curve::square; return p; };
        std::vector<ParamSpec> t(pCount);
        t[pAlgorithm] = ParamSpec::choice("algorithm", "Algorithm", "算法",
            {"1 > 2 > 3 > 4", "(1 + 2) > 3 > 4", "(1 + (2 > 3)) > 4", "((1 > 2) + 3) > 4", "1 > 2, 3 > 4", "1 > (2 + 3 + 4)", "1 > 2, 3, 4", "1, 2, 3, 4"}, 4)
            .in("Algorithm", "算法").tip("How the operators are connected. \">\" means that the left side modulates the right side; what stands before a comma or at the end is heard. Long chains are bright and complex, side by side they add up like an organ.");
        t[pFeedback] = ParamSpec::percent("feedback", "Feedback", "反馈", 0).in("Algorithm", "算法").tip("Operator 1 modulates itself, the more the higher its level. At full level 30% turns its sine into a saw and more than 45% into noise; a modulator at level 50 takes 60-80% to get as bright.");

        std::vector<std::string> ratios = {"0.5"};
        for (int i = 1; i <= 16; ++i) ratios.push_back(std::to_string(i));
        for (int k = 0; k < kOperators; ++k) {
            const std::string n = std::to_string(k + 1), id = "op" + n + "_", group = "Operator " + n, groupZh = "算子 " + n;
            const auto put = [&](OperatorParam o, ParamSpec p) { t[static_cast<std::size_t>(pOperators + k * oCount + o)] = std::move(p).in(group, groupZh); };
            put(oWave, ParamSpec::choice(id + "wave", "Wave", "波形", {"sine", "half", "absolute", "quarter"}, 0, {"正弦", "半波", "全波", "四分之一波"}).tip("Waveform of the operator: sine, or the half, rectified and quarter sines of the OPL2 chip, which are brighter."));
            put(oCoarse, ParamSpec::choice(id + "ratio", "Ratio", "倍率", ratios, 1).tip("Frequency as a multiple of the played note. Whole ratios between modulator and carrier sound harmonic, odd fractions like a bell."));
            put(oFine, ParamSpec::linear(id + "fine", "Fine", "细调", 0, 1, 0).tip("Added to the ratio: ratio 3 and fine 0.5 give 3.5."));
            put(oFixed, ParamSpec::toggle(id + "fixed", "Fixed", "固定频率", false).tip("The operator ignores the keys and runs at the frequency below, for drums, clicks and formants."));
            put(oHz, ParamSpec::freq(id + "freq", "Frequency", "频率", 1, 8000, 440).tip("Frequency when Fixed is on."));
            put(oDetune, ParamSpec::linear(id + "detune", "Detune", "失谐", -50, 50, 0, "ct").tip("Fine tuning; a few cents between two stacks make the sound swim."));
            put(oLevel, ParamSpec::percent(id + "level", "Level", "电平", k == 1 ? 100 : k == 0 ? 40 : 0).tip("Volume of a carrier, or brightness when the operator modulates another one. Quadratic: 50% is a quarter of the amplitude; a modulator at 100% bends the phase by 4 pi."));
            put(oVelocity, ParamSpec::percent(id + "velocity", "Velocity", "力度", 50).tip("How much soft playing lowers the level. On modulators soft notes also get darker."));
            put(oLevelScale, ParamSpec::linear(id + "level_scale", "Level scaling", "电平键位", -12, 12, 0, "dB/oct").tip("Level change per octave above C4 (the opposite below). Negative values on modulators keep high notes from getting shrill."));
            put(oAttack, ParamSpec::time(id + "attack", "Attack", "起音", 0.5, 5000, 1).tip("Time to reach the full level."));
            put(oDecay, ParamSpec::time(id + "decay", "Decay", "衰减", 2, 20000, 1000).tip("Time to fall from the full level to the sustain level."));
            put(oSustain, ParamSpec::percent(id + "sustain", "Sustain", "延音", 70).tip("Level while the key is held, relative to Level."));
            put(oRelease, ParamSpec::time(id + "release", "Release", "释音", 2, 10000, 200).tip("Time to fade out after the key is released."));
            put(oRateScale, ParamSpec::percent(id + "rate_scale", "Rate scaling", "速率键位", 0).tip("Higher notes get faster envelopes, as on struck and plucked instruments. 100% = twice as fast per octave."));
            put(oTremolo, ParamSpec::toggle(id + "tremolo", "Tremolo", "震音", false).tip("The LFO moves the level of this operator by LFO amp: tremolo on carriers, wah on modulators."));
        }

        t[pOctave] = ParamSpec::whole("octave", "Octave", "八度", -3, 3, 0).in("Pitch", "音高").tip("Transposes the instrument by octaves.");
        t[pTune] = ParamSpec::linear("tune", "Fine tune", "微调", -100, 100, 0, "ct").in("Pitch", "音高").tip("Tuning of the whole instrument.");
        t[pBendRange] = ParamSpec::whole("bend_range", "Bend range", "弯音范围", 0, 24, 2, "st").in("Pitch", "音高").tip("How far the pitch wheel bends.");
        t[pGlide] = squared(ParamSpec::linear("glide", "Glide", "滑音", 0, 2000, 0, "ms")).in("Pitch", "音高").tip("Time to slide from the previous note to the next. In legato mode only tied notes slide.");
        t[pSweep] = ParamSpec::linear("sweep", "Sweep", "扫频", -48, 48, 0, "st").in("Pitch", "音高").tip("Every note starts this far from its pitch and reaches it within the sweep time. Positive falls (drum, laser), small negative values give brass its scoop.");
        t[pSweepTime] = ParamSpec::time("sweep_time", "Sweep time", "扫频时间", 5, 3000, 120).in("Pitch", "音高").tip("Duration of the pitch sweep.");
        t[pMode] = ParamSpec::choice("mode", "Mode", "发声", {"poly", "mono", "legato"}, 0, {"复音", "单音", "连音"}).in("Voice", "声部").tip("poly plays chords of up to 16 notes, mono one note at a time, legato one note without a new attack while the keys overlap.");
        t[pSpread] = ParamSpec::percent("spread", "Spread", "声场", 0).in("Voice", "声部").tip("Stereo width: pans the audible operators apart. Needs an algorithm with several of them.");

        t[pLfoWave] = ParamSpec::choice("lfo_wave", "Wave", "波形", {"sine", "triangle", "square", "saw", "random"}, 0, {"正弦", "三角", "方波", "锯齿", "随机"}).in("LFO", "LFO").tip("Shape of the slow modulation; saw falls and starts with each note, so a slow saw works as a pitch envelope.");
        t[pLfoRate] = ParamSpec::freq("lfo_rate", "Rate", "速度", 0.05, 40, 5).in("LFO", "LFO").tip("Speed of the LFO.");
        t[pLfoDelay] = squared(ParamSpec::linear("lfo_delay", "Delay", "延迟", 0, 3000, 0, "ms")).in("LFO", "LFO").tip("Time before the LFO sets in; it then grows gently. At 0 it is there at once.");
        t[pLfoPitch] = squared(ParamSpec::linear("lfo_pitch", "Pitch", "音高", 0, 2400, 0, "ct")).in("LFO", "LFO").tip("Vibrato depth. The modulation wheel and key pressure add up to 50 cents.");
        t[pLfoAmp] = ParamSpec::percent("lfo_amp", "Amp", "音量", 0).in("LFO", "LFO").tip("Tremolo depth of the operators whose Tremolo switch is on.");

        t[pDac] = ParamSpec::choice("dac", "Converter", "转换器", {"clean", "9 bit", "lo-fi"}, 0, {"干净", "9 位", "低保真"}).in("Output", "输出").tip("9 bit imitates the converter of the original chip, whose crossover gap makes fading notes buzz; lo-fi is coarser still.");
        t[pVolume] = ParamSpec::db("volume", "Volume", "音量", -48, 12, 0).in("Output", "输出").tip("Output level.");
        return t;
    }();
    return table;
}

class FmSynth final : public DeviceProcessor {
public:
    FmSynth() {
        for (std::size_t i = 0; i < params_.size(); ++i) params_[i] = static_cast<float>(paramTable()[i].def);
        for (auto& v : pool_.voices) v.attach(patch_);
    }

    void prepare(double sampleRate, int) override {
        deviceRate_ = sampleRate;
        patch_.oversampling = sampleRate < 70000.0 ? 2 : 1;     // above that the sidebands have room enough
        patch_.sampleRate = sampleRate * patch_.oversampling;
        latency_.store(patch_.oversampling == 2 ? HalfBand::kDelay : 0, std::memory_order_relaxed);
        patch_.smoothing = approachAmount(0.005, sampleRate / kTick);
        patch_.panSmoothing = approachAmount(0.02, sampleRate / kTick);
        patch_.tremoloStep = static_cast<float>(kTick / (0.002 * sampleRate));
        for (auto& v : pool_.voices) v.prepare(sampleRate);
        for (auto& d : dc_) d.prepare(sampleRate);
        volume_.prepare(sampleRate, 5.0);
        update();
        reset();
    }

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
        for (auto& h : halfBand_) h.reset();
        for (auto& d : dc_) d.reset();
        volume_.snap();
        monitor_.reset();
    }

    void process(const ProcessInfo& info, EventBuffer& events, float* left, float* right) noexcept override {
        const bool asleep = monitor_.asleep();
        std::fill_n(left, info.frames, 0.0f);
        std::fill_n(right, info.frames, 0.0f);
        if (asleep && events.empty()) return;
        if (dirty_) update();
        if (asleep) volume_.snap();                     // nothing sounds, so it may jump

        splitAtEvents(events, info.frames,
            [&](int from, int count) { render(left + from, right + from, count); },
            [&](const Event& e) {
                controllers_.handle(e);
                followControllers();
                pool_.handle(e);
            });
        for (int i = 0; i < info.frames; ++i) {
            const float gain = volume_.next();
            left[i] = dc_[0].process(left[i]) * gain;
            right[i] = dc_[1].process(right[i]) * gain;
        }

        const FmVoice* v = patch_.newest;
        for (int k = 0; k < kOperators; ++k) visuals.values[static_cast<std::size_t>(k)].store(v ? v->operatorLevel(k) : 0.0f, std::memory_order_relaxed);
        visuals.values[4].store(v ? v->lfo() : 0.0f, std::memory_order_relaxed);
        monitor_.publish(visuals, left, right, info.frames, pool_.activeCount());
    }

    int latency() const noexcept override { return latency_.load(std::memory_order_relaxed); }
    double tailSeconds() const noexcept override { return tail_.load(std::memory_order_relaxed); }

private:
    using Pool = dsp::VoicePool<FmVoice, 16>;

    int choice(int p) const noexcept { return static_cast<int>(params_[static_cast<std::size_t>(p)] + 0.5f); }
    bool on(int p) const noexcept { return params_[static_cast<std::size_t>(p)] >= 0.5f; }

    // Translates the parameters for the voices.
    void update() noexcept {
        dirty_ = false;
        const double ticksPerSecond = deviceRate_ / kTick;
        const auto ticks = [&](Param p) { return static_cast<float>(params_[p] * 0.001 * ticksPerSecond); };
        const auto square = [](float percent) { return percent * percent * 1.0e-4f; };
        FmPatch& p = patch_;
        ++p.revision;
        p.shape.algorithm = std::clamp(choice(pAlgorithm), 0, static_cast<int>(kFmAlgorithms.size()) - 1);
        p.feedback = 2.0f * square(params_[pFeedback]);     // up to 4 pi, like the YM2612
        float release = 0.0f;
        for (std::size_t k = 0; k < p.op.size(); ++k) {
            const auto value = [&](OperatorParam o) { return params_[static_cast<std::size_t>(pOperators) + k * oCount + o]; };
            FmPatch::Operator& op = p.op[k];
            const float coarse = std::floor(value(oCoarse) + 0.5f);
            p.shape.wave[k] = static_cast<FmWave>(std::clamp(static_cast<int>(value(oWave) + 0.5f), 0, 3));
            p.shape.fixed[k] = value(oFixed) >= 0.5f;
            op.tune = value(oDetune) * 0.01f + 12.0f * std::log2(p.shape.fixed[k] ? value(oHz) / 440.0f : (coarse < 1.0f ? 0.5f : coarse) + value(oFine)) + (p.shape.fixed[k] ? 69.0f : 0.0f);
            op.level = square(value(oLevel));
            op.levelScale = value(oLevelScale);
            op.rateScale = value(oRateScale) * 0.01f;
            op.velocity = value(oVelocity) * 0.01f;
            op.attack = value(oAttack);
            op.decay = value(oDecay);
            op.sustain = value(oSustain) * 0.01f;
            op.release = value(oRelease);
            op.tremolo = value(oTremolo) >= 0.5f;
            if ((kFmAlgorithms[static_cast<std::size_t>(p.shape.algorithm)].carriers >> k & 1) != 0) release = std::max(release, op.release);
        }
        p.transpose = 12.0f * params_[pOctave] + 0.01f * params_[pTune];
        p.glideTicks = ticks(pGlide);
        p.sweep = params_[pSweep];
        p.sweepStep = 1.0f / std::max(1.0f, ticks(pSweepTime));
        p.mode = static_cast<PlayMode>(std::clamp(choice(pMode), 0, 2));
        p.spread = params_[pSpread] * 0.01f;
        p.lfo.wave = static_cast<LfoWave>(std::clamp(choice(pLfoWave), 0, 4));
        p.lfo.set(params_[pLfoRate], params_[pLfoDelay] * 0.001, ticksPerSecond);
        p.lfoPitch = params_[pLfoPitch] * 0.01f;
        p.lfoAmp = params_[pLfoAmp] * 0.01f;
        p.dac = static_cast<FmDac>(std::clamp(choice(pDac), 0, 2));
        pool_.setMode(static_cast<Pool::Mode>(p.mode));
        followControllers();
        volume_.set(static_cast<float>(dbToGain(params_[pVolume])));
        tail_.store(release * 0.001, std::memory_order_relaxed);
    }

    void followControllers() noexcept {
        patch_.bend = controllers_.bend * params_[pBendRange];
        patch_.wheel = controllers_.modulation() * 0.5f;
    }

    // Adds the voices to the output, by way of twice the sample rate when needed.
    void render(float* left, float* right, int frames) noexcept {
        const int factor = patch_.oversampling;
        for (int done = 0; done < frames;) {
            const int count = std::min(frames - done, HalfBand::kMaxFrames);
            std::array<float, 2 * HalfBand::kMaxFrames> l, r;
            std::fill_n(l.data(), count * factor, 0.0f);
            std::fill_n(r.data(), count * factor, 0.0f);
            for (auto& v : pool_.voices)
                if (v.active()) v.render(l.data(), r.data(), count);
            if (factor == 2) {
                halfBand_[0].process(l.data(), left + done, count);
                halfBand_[1].process(r.data(), right + done, count);
            } else {
                std::copy_n(l.data(), count, left + done);
                std::copy_n(r.data(), count, right + done);
            }
            done += count;
        }
    }

    double deviceRate_ = 48000.0;
    std::array<float, pCount> params_{};
    bool dirty_ = true;
    FmPatch patch_;
    Pool pool_;
    Controllers controllers_;
    std::array<HalfBand, 2> halfBand_;
    std::array<dsp::DcBlocker, 2> dc_;
    Smoothed volume_;
    OutputMonitor monitor_;
    std::atomic<int> latency_{HalfBand::kDelay};
    std::atomic<double> tail_{0.0};
};

}  // namespace

DeviceSpec fmSynthSpec() {
    DeviceSpec s;
    s.type = "fm";
    s.name = "FM Synth";
    s.nameZh = "FM 合成器";
    s.kind = DeviceKind::instrument;
    s.category = "Synth";
    s.categoryZh = "合成器";
    s.icon = "wave-sine";
    s.help = "Four-operator frequency modulation like the sound chips of 16-bit consoles and early sound cards. "
             "Strong at electric pianos, bells, mallets, brass, organs, punchy basses, metallic and glassy sounds. "
             "To design a sound, start with one carrier and one modulator: their ratio sets the character, the level of the modulator the brightness, its decay the attack.";
    s.params = paramTable();
    s.presets = fmPresets(s.params);
    s.create = [] { return std::make_unique<FmSynth>(); };
    return s;
}

}  // namespace bitlody
