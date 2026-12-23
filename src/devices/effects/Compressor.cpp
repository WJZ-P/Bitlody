// "compressor": feed-forward compressor that works in decibels. The static curve is in CompressorCurve.h.
//
// The detector listens to the input, or to the track named in the device state under "sidechain": the
// engine passes its audio in ProcessInfo. The audio is always delayed by kLookaheadMs so that the
// latency does not depend on the lookahead setting; without lookahead the detector is delayed as well.
//
// visuals.reductionDb = strongest reduction in the block
// visuals.values[0] = level that the detector sees, dB (position of the dot on the curve)
// visuals.values[1] = gain now, dB, including makeup
// visuals.values[2] = 1 while an external sidechain signal is used
#include "devices/effects/CompressorCurve.h"
#include "devices/effects/Registry.h"
#include "dsp/DelayLine.h"
#include "dsp/Filters.h"

#include <algorithm>
#include <cmath>

namespace bitlody::fx {

namespace {

constexpr double kLookaheadMs = 3.0;

class Compressor final : public AudioEffect {
public:
    enum { kThreshold, kRatio, kKnee, kAttack, kRelease, kMakeup, kAutoMakeup, kMix, kDetector, kLookahead, kScLowCut, kScListen, kCount };

private:
    void start() override {
        delay_ = framesFor(kLookaheadMs);
        for (auto* line : {&left_, &right_, &level_}) line->resize(delay_ + 2);
        for (Control* c : {&threshold_, &slope_, &knee_, &makeup_, &mix_, &listen_, &keyCut_}) c->prepare(rate(), 15.0);
        rms_ = coefficient(10.0);
        setLatency(delay_);
    }

    void clear() noexcept override {
        for (auto* line : {&left_, &right_, &level_}) line->clear();
        cutL_.reset();
        cutR_.reset();
        meanL_ = meanR_ = hold_ = reduction_ = 0.0f;
        show(0, kQuietDb);
    }

    void update(bool jump) noexcept override {
        const CompressorCurve curve{param(kThreshold), param(kRatio), param(kKnee)};
        threshold_.set(param(kThreshold), jump);
        slope_.set(1.0f - 1.0f / param(kRatio), jump);
        knee_.set(param(kKnee), jump);
        makeup_.set(param(kMakeup) + (on(kAutoMakeup) ? static_cast<float>(compressorAutoMakeupDb(curve)) : 0.0f), jump);
        mix_.set(param(kMix) * 0.01f, jump);
        listen_.set(on(kScListen) ? 1.0f : 0.0f, jump);
        attack_ = coefficient(param(kAttack));
        release_ = coefficient(param(kRelease));
        ahead_ = std::min(delay_, framesFor(param(kLookahead)));
        // At its lowest setting the filter is out of the way completely.
        keyCut_.set(param(kScLowCut) > 20.5f ? 1.0f : 0.0f, jump);
        for (auto* f : {&cutL_, &cutR_}) f->set(param(kScLowCut), 0.7071, rate());
    }

    // Reduction in dB for a level in dB, with the smoothed settings.
    float reductionFor(float db) const noexcept {
        const float over = db - threshold_.value(), knee = knee_.value();
        if (2.0f * over <= -knee) return 0.0f;
        if (2.0f * over >= knee) return slope_.value() * over;
        const float into = over + 0.5f * knee;
        return slope_.value() * into * into / (2.0f * knee);
    }

    void render(const ProcessInfo& info, float* left, float* right) noexcept override {
        const float* keyL = info.sidechainL ? info.sidechainL : left;
        const float* keyR = info.sidechainL ? (info.sidechainR ? info.sidechainR : info.sidechainL) : right;
        const bool rms = whole(kDetector) == 1;
        float loudest = 0.0f, strongest = 0.0f, gainDb = makeup_.value();
        inChunks(info.frames,
            [&](int) {
                for (Control* c : {&threshold_, &slope_, &knee_, &makeup_, &mix_, &listen_, &keyCut_}) c->tick();
                quiet_ = toGain(std::min(threshold_.value(), threshold_.goal()) - 0.5f * std::max(knee_.value(), knee_.goal()));
            },
            [&](int from, int count) {
                for (int i = from; i < from + count; ++i) {
                    for (Control* c : {&threshold_, &slope_, &knee_, &keyCut_}) c->next();
                    float kl = keyL[i], kr = keyR[i];
                    if (!(std::abs(kl) + std::abs(kr) < 1.0e6f)) kl = kr = 0.0f;    // the sidechain comes from another track, unchecked
                    kl += keyCut_.value() * (cutL_.process(kl).high - kl);
                    kr += keyCut_.value() * (cutR_.process(kr).high - kr);

                    float level = std::max(std::abs(kl), std::abs(kr));
                    if (rms) {
                        meanL_ += (kl * kl - meanL_) * rms_;
                        meanR_ += (kr * kr - meanR_) * rms_;
                        level = std::sqrt(std::max(meanL_, meanR_));
                    }
                    level_.push(level);
                    level = level_.at(delay_ - ahead_ + 1);
                    loudest = std::max(loudest, level);

                    // Smooth decoupled detector (Giannoulis et al. 2012): the peak is held by the
                    // release, then smoothed by the attack, so that the steady state is the static curve.
                    const float wanted = level > quiet_ ? reductionFor(toDb(level)) : 0.0f;
                    hold_ = std::max(wanted, hold_ + (wanted - hold_) * release_);
                    reduction_ += (hold_ - reduction_) * attack_;
                    strongest = std::max(strongest, reduction_);

                    gainDb = makeup_.next() - reduction_;
                    const float gain = 1.0f + mix_.next() * (toGain(gainDb) - 1.0f);
                    left_.push(left[i]);
                    right_.push(right[i]);
                    const float listen = listen_.next(), outL = left_.at(delay_ + 1) * gain, outR = right_.at(delay_ + 1) * gain;
                    left[i] = outL + listen * (kl - outL);
                    right[i] = outR + listen * (kr - outR);
                }
            });
        visuals.reductionDb.store(strongest, std::memory_order_relaxed);
        show(0, std::max(kQuietDb, toDb(loudest)));
        show(1, gainDb);
        show(2, info.sidechainL ? 1.0f : 0.0f);
    }

    dsp::DelayLine left_, right_, level_;
    dsp::Svf cutL_, cutR_;
    Control threshold_, slope_, knee_, makeup_, mix_, listen_, keyCut_;
    int delay_ = 0, ahead_ = 0;
    float attack_ = 1.0f, release_ = 1.0f, rms_ = 1.0f;
    float quiet_ = 0.0f;            // below this level nothing is reduced
    float meanL_ = 0.0f, meanR_ = 0.0f, hold_ = 0.0f, reduction_ = 0.0f;
};

}  // namespace

void addCompressor(std::vector<DeviceSpec>& list) {
    DeviceSpec s = makeSpec(DeviceKind::audioEffect, kDynamics, "compressor", "arrows-in-simple", "Compressor", "压缩器",
        "Evens out loud and quiet parts: turns the signal down when it is louder than the threshold. Use it to control vocals, add punch to drums, glue a mix, or, "
        "with a sidechain, to make a bass duck under the kick.");
    s.stateHelp = "{\"sidechain\": \"t3\"}: id of the track whose audio controls the compressor; leave it out to listen to the own signal.";
    using C = Compressor;
    Params p(s, C::kCount);
    p[C::kThreshold] = ParamSpec::db("threshold", "Threshold", "阈值", -60, 0, -18).in("Compression", "压缩").tip("Signals above this level are turned down.");
    p[C::kRatio] = ParamSpec::linear("ratio", "Ratio", "压缩比", 1, 30, 4, "x").in("Compression", "压缩").tip("How strongly: with 4, a signal 4 dB over the threshold comes out 1 dB over it. 1 does nothing.");
    p[C::kRatio].curve = ParamSpec::Curve::log;
    p[C::kKnee] = ParamSpec::db("knee", "Knee", "拐点", 0, 24, 6).in("Compression", "压缩").tip("Width of the soft transition around the threshold. 0 is hard.");
    p[C::kAttack] = ParamSpec::time("attack", "Attack", "启动", 0.05, 250, 10).in("Compression", "压缩").tip("Time to reach about two thirds of the reduction. Short tames peaks, long lets the punch through.");
    p[C::kRelease] = ParamSpec::time("release", "Release", "释放", 5, 2500, 120).in("Compression", "压缩").tip("Time to recover about two thirds of the level after a peak.");
    p[C::kMakeup] = ParamSpec::db("makeup", "Makeup", "补偿", -12, 36, 0).in("Output", "输出").tip("Gain after the compression.");
    p[C::kAutoMakeup] = ParamSpec::toggle("auto_makeup", "Auto makeup", "自动补偿", false).in("Output", "输出").tip("Adds makeup gain that suits threshold and ratio.");
    p[C::kMix] = ParamSpec::percent("mix", "Mix", "混合", 100).in("Output", "输出").tip("Less than 100 % keeps some of the uncompressed signal (parallel compression).");
    p[C::kDetector] = ParamSpec::choice("detector", "Detector", "检测", {"peak", "rms"}, 0, {"峰值", "均方根"}).in("Detector", "检测").tip("Peak reacts to every peak, RMS to the loudness.");
    p[C::kLookahead] = ParamSpec::linear("lookahead", "Lookahead", "预读", 0, kLookaheadMs, 0, "ms").in("Detector", "检测").tip("Sees peaks this much in advance. The latency is the same for every setting.");
    p[C::kScLowCut] = ParamSpec::freq("sc_low_cut", "SC low cut", "侧链低切", 20, 1000, 20).in("Detector", "检测").tip("Keeps bass from triggering the compressor. 20 Hz is off.");
    p[C::kScListen] = ParamSpec::toggle("sc_listen", "SC listen", "监听侧链", false).in("Detector", "检测").tip("Plays what the detector hears.");

    addPreset(s, "Gentle", "轻柔", kDynamics, {});
    addPreset(s, "Vocal", "人声", kDynamics, {{"threshold", -22}, {"ratio", 3.5}, {"knee", 8}, {"attack", 5}, {"release", 90}, {"auto_makeup", 1}, {"detector", 1}});
    addPreset(s, "Drum punch", "鼓组冲击", kDynamics, {{"threshold", -20}, {"ratio", 5}, {"knee", 3}, {"attack", 25}, {"release", 80}, {"auto_makeup", 1}, {"sc_low_cut", 80}});
    addPreset(s, "Parallel smash", "并行重压", kDynamics, {{"threshold", -36}, {"ratio", 12}, {"knee", 0}, {"attack", 1}, {"release", 120}, {"makeup", 14}, {"mix", 40}});
    addPreset(s, "Bass leveller", "贝斯平衡", kDynamics, {{"threshold", -24}, {"ratio", 4}, {"attack", 15}, {"release", 180}, {"auto_makeup", 1}, {"detector", 1}});
    addPreset(s, "Mix glue", "混音胶水", kDynamics, {{"threshold", -14}, {"ratio", 2}, {"knee", 10}, {"attack", 30}, {"release", 250}, {"makeup", 1.5}, {"detector", 1}, {"sc_low_cut", 100}});
    addPreset(s, "Kick duck", "底鼓闪避", kDynamics, {{"threshold", -30}, {"ratio", 8}, {"knee", 4}, {"attack", 1}, {"release", 160}, {"lookahead", 1}});
    addPreset(s, "Peak stop", "峰值压制", kDynamics, {{"threshold", -8}, {"ratio", 20}, {"knee", 0}, {"attack", 0.1}, {"release", 60}, {"lookahead", 2}});
    addDevice<Compressor>(list, std::move(s));
}

}  // namespace bitlody::fx
