// "gate": noise gate. Opens when the detector exceeds the threshold and closes when it has been below
// threshold - hysteresis for the hold time. The detector listens to the input, or to the track named
// in the device state under "sidechain".
//
// visuals.reductionDb = strongest reduction in the block
// visuals.values[0] = level that the detector sees, dB
// visuals.values[1] = 1 while the gate is open
#include "devices/effects/Registry.h"
#include "dsp/Filters.h"

#include <algorithm>
#include <cmath>

namespace bitlody::fx {

namespace {

class Gate final : public AudioEffect {
public:
    enum { kThreshold, kHysteresis, kAttack, kHold, kRelease, kRange, kScLowCut, kScHighCut, kScListen, kCount };
    static constexpr float kSilent = -80.0f;    // the lowest range means complete silence

private:
    void start() override {
        for (Control* c : {&floor_, &listen_, &lowCut_, &highCut_}) c->prepare(rate(), 10.0);
        decay_ = 1.0f - coefficient(12.0);      // bridges the gaps between the peaks of low notes
    }

    void clear() noexcept override {
        for (auto* f : {&cutL_, &cutR_, &capL_, &capR_}) f->reset();
        level_ = gain_ = 0.0f;
        held_ = 0;
        open_ = false;
        show(0, kQuietDb);
    }

    void update(bool jump) noexcept override {
        opens_ = toGain(param(kThreshold));
        closes_ = toGain(param(kThreshold) - param(kHysteresis));
        hold_ = framesFor(param(kHold));
        const float range = param(kRange);
        floor_.set(range <= kSilent ? 0.0f : toGain(range), jump);
        rise_ = static_cast<float>(1.0 / std::max(1.0, param(kAttack) * 0.001 * rate()));
        // The release falls evenly in dB and takes the set time for the whole way down.
        fall_ = static_cast<float>(std::exp(std::log(toGain(std::min(range, -1.0f))) / std::max(1.0, param(kRelease) * 0.001 * rate())));
        listen_.set(on(kScListen) ? 1.0f : 0.0f, jump);
        lowCut_.set(param(kScLowCut) > 20.5f ? 1.0f : 0.0f, jump);
        highCut_.set(param(kScHighCut) < 19900.0f ? 1.0f : 0.0f, jump);
        for (auto* f : {&cutL_, &cutR_}) f->set(param(kScLowCut), 0.7071, rate());
        for (auto* f : {&capL_, &capR_}) f->set(param(kScHighCut), 0.7071, rate());
        if (jump) gain_ = std::max(gain_, floor_.value());
    }

    float filtered(float x, dsp::Svf& cut, dsp::Svf& cap) const noexcept {
        x += lowCut_.value() * (cut.process(x).high - x);
        return x + highCut_.value() * (cap.process(x).low - x);
    }

    void render(const ProcessInfo& info, float* left, float* right) noexcept override {
        const float* keyL = info.sidechainL ? info.sidechainL : left;
        const float* keyR = info.sidechainL ? (info.sidechainR ? info.sidechainR : info.sidechainL) : right;
        float loudest = 0.0f, lowest = 1.0f;
        inChunks(info.frames,
            [&](int) { for (Control* c : {&floor_, &listen_, &lowCut_, &highCut_}) c->tick(); },
            [&](int from, int count) {
                for (int i = from; i < from + count; ++i) {
                    lowCut_.next();
                    highCut_.next();
                    float kl = keyL[i], kr = keyR[i];
                    if (!(std::abs(kl) + std::abs(kr) < 1.0e6f)) kl = kr = 0.0f;    // the sidechain comes from another track, unchecked
                    kl = filtered(kl, cutL_, capL_);
                    kr = filtered(kr, cutR_, capR_);
                    level_ = std::max(std::max(std::abs(kl), std::abs(kr)), level_ * decay_);
                    loudest = std::max(loudest, level_);

                    if (level_ >= opens_) open_ = true;
                    if (level_ >= closes_) held_ = hold_;
                    else if (held_ > 0) --held_;
                    else open_ = false;

                    const float floor = floor_.next();
                    if (open_) gain_ = std::min(1.0f, gain_ + rise_);
                    else gain_ = gain_ > 1.0e-4f ? gain_ * fall_ : 0.0f;
                    gain_ = std::max(gain_, floor);
                    lowest = std::min(lowest, gain_);

                    const float listen = listen_.next(), outL = left[i] * gain_, outR = right[i] * gain_;
                    left[i] = outL + listen * (kl - outL);
                    right[i] = outR + listen * (kr - outR);
                }
            });
        visuals.reductionDb.store(std::min(-kSilent, -toDb(lowest)), std::memory_order_relaxed);
        show(0, std::max(kQuietDb, toDb(loudest)));
        show(1, open_ ? 1.0f : 0.0f);
    }

    dsp::Svf cutL_, cutR_, capL_, capR_;
    Control floor_, listen_, lowCut_, highCut_;
    float opens_ = 0.0f, closes_ = 0.0f, rise_ = 1.0f, fall_ = 1.0f, decay_ = 1.0f;
    float level_ = 0.0f, gain_ = 0.0f;
    int hold_ = 0, held_ = 0;
    bool open_ = false;
};

}  // namespace

void addGate(std::vector<DeviceSpec>& list) {
    DeviceSpec s = makeSpec(DeviceKind::audioEffect, kDynamics, "gate", "arrow-line-down", "Gate", "噪声门",
        "Silences the signal while it is quieter than the threshold. Use it to remove noise and bleed between notes, to shorten drum tails, or, with a sidechain, "
        "to chop a pad in the rhythm of another track.");
    s.stateHelp = "{\"sidechain\": \"t3\"}: id of the track whose audio opens the gate; leave it out to listen to the own signal.";
    using G = Gate;
    Params p(s, G::kCount);
    p[G::kThreshold] = ParamSpec::db("threshold", "Threshold", "阈值", -80, 0, -40).in("Gate", "门").tip("The gate opens when the signal is louder than this.");
    p[G::kHysteresis] = ParamSpec::db("hysteresis", "Hysteresis", "迟滞", 0, 24, 6).in("Gate", "门").tip("The gate closes this far below the threshold, which keeps it from fluttering.");
    p[G::kAttack] = ParamSpec::time("attack", "Attack", "启动", 0.05, 100, 0.5).in("Gate", "门").tip("Time to open.");
    p[G::kHold] = ParamSpec::linear("hold", "Hold", "保持", 0, 1000, 40, "ms").in("Gate", "门").tip("Stays open at least this long after the signal got quiet.");
    p[G::kHold].curve = ParamSpec::Curve::square;
    p[G::kRelease] = ParamSpec::time("release", "Release", "释放", 5, 2000, 120).in("Gate", "门").tip("Time to close completely.");
    p[G::kRange] = ParamSpec::db("range", "Range", "幅度", G::kSilent, 0, G::kSilent).in("Gate", "门").tip("How far the closed gate turns down. -80 dB is silence, 0 dB does nothing.");
    p[G::kScLowCut] = ParamSpec::freq("sc_low_cut", "SC low cut", "侧链低切", 20, 4000, 20).in("Detector", "检测").tip("Keeps low sounds from opening the gate. 20 Hz is off.");
    p[G::kScHighCut] = ParamSpec::freq("sc_high_cut", "SC high cut", "侧链高切", 200, 20000, 20000).in("Detector", "检测").tip("Keeps high sounds from opening the gate. 20 kHz is off.");
    p[G::kScListen] = ParamSpec::toggle("sc_listen", "SC listen", "监听侧链", false).in("Detector", "检测").tip("Plays what the detector hears.");

    addPreset(s, "Noise gate", "降噪", kDynamics, {});
    addPreset(s, "Vocal cleanup", "人声清理", kDynamics, {{"threshold", -45}, {"hysteresis", 8}, {"attack", 2}, {"hold", 120}, {"release", 250}, {"range", -18}, {"sc_low_cut", 100}});
    addPreset(s, "Tight kick", "紧实底鼓", kDynamics, {{"threshold", -24}, {"hysteresis", 4}, {"attack", 0.1}, {"hold", 60}, {"release", 60}, {"sc_high_cut", 400}});
    addPreset(s, "Gated snare", "门限军鼓", kDynamics, {{"threshold", -20}, {"hysteresis", 10}, {"attack", 0.1}, {"hold", 180}, {"release", 25}});
    addPreset(s, "Rhythm chop", "节奏切片", kDynamics, {{"threshold", -30}, {"hysteresis", 3}, {"attack", 1}, {"hold", 30}, {"release", 60}});
    addDevice<Gate>(list, std::move(s));
}

}  // namespace bitlody::fx
