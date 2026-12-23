// "saturator": five kinds of warmth and distortion at four times the sample rate. The transfer curves
// are saturate() in EffectCurves.h.
//
// visuals.values[0] = highest input level of the block, linear: how far along the curve the signal gets
// visuals.values[1] = how much the curve changes the signal, 0..1
#include "devices/effects/CutFilter.h"
#include "devices/effects/EffectCurves.h"
#include "devices/effects/Oversampler.h"
#include "devices/effects/Registry.h"
#include "dsp/Filters.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace bitlody::fx {

namespace {

// First order shelf that lifts the highs, and its exact inverse.
class Emphasis {
public:
    struct State { float x = 0.0f, y = 0.0f; };
    void design(double from, double to, double rate) noexcept {
        const double zero = 1.0 / std::tan(std::numbers::pi * from / rate), pole = 1.0 / std::tan(std::numbers::pi * std::min(to, 0.45 * rate) / rate);
        b0_ = static_cast<float>((1.0 + zero) / (1.0 + pole));
        b1_ = static_cast<float>((1.0 - zero) / (1.0 + pole));
        a1_ = static_cast<float>((1.0 - pole) / (1.0 + pole));
    }
    float lift(float x, State& s) const noexcept {
        s.y = b0_ * x + b1_ * s.x - a1_ * s.y;
        s.x = x;
        return s.y;
    }
    float lower(float x, State& s) const noexcept {
        s.y = (x + a1_ * s.x - b1_ * s.y) / b0_;
        s.x = x;
        return s.y;
    }

private:
    float b0_ = 1.0f, b1_ = 0.0f, a1_ = 0.0f;
};

class Saturator final : public AudioEffect {
public:
    enum { kType, kDrive, kTone, kKeepLows, kMix, kOutput, kCount };

private:
    struct Channel {
        CleanCurve curve;
        FixedDelay<CleanCurve::kLatency> delay;
        dsp::DcBlocker dc;
        float tone = 0.0f;                              // state of the low-pass that splits lows and highs
        Emphasis::State before, after;
    };

    void start() override {
        for (Control* c : {&gain_, &level_, &split_, &bright_, &dark_, &mix_, &output_}) c->prepare(rate(), 15.0);
        keepLows_.prepare(rate());
        amount_.prepare(rate(), 4.0);
        emphasis_.design(1800.0, 6400.0, rate());
        for (auto& c : channels_) c.dc.prepare(rate());
        setLatency(CleanCurve::kLatency);
    }

    void clear() noexcept override {
        for (auto& c : channels_) {
            c.curve.reset();
            c.delay.reset();
            c.dc.reset();
            c.tone = 0.0f;
            c.before = c.after = {};
        }
        keepLows_.reset();
    }

    void update(bool jump) noexcept override {
        wanted_ = static_cast<SaturatorType>(whole(kType));
        if (jump) type_ = wanted_;
        const SaturatorCurve c = saturatorCurve(wanted_, param(kDrive));
        gain_.set(c.gain, jump);
        level_.set(c.level, jump);
        wantedAmount_ = c.amount;
        amount_.set(type_ == wanted_ ? wantedAmount_ : 0.0f, jump);
        // A tilt around 900 Hz by up to 8 dB each way. The split moves with it, so that both directions mirror each other.
        const float tilt = toGain(param(kTone) * 0.08f);
        const double split = std::tan(std::numbers::pi * 900.0 * static_cast<double>(tilt) / rate());
        split_.set(static_cast<float>(split / (1.0 + split)), jump);
        bright_.set(tilt - 1.0f, jump);
        dark_.set(1.0f / tilt - 1.0f, jump);
        keepLows_.set(param(kKeepLows), jump);
        mix_.set(param(kMix) * 0.01f, jump);
        output_.set(toGain(param(kOutput)), jump);
    }

    void tick() noexcept {
        // The type changes while the curve is faded out for a moment.
        if (type_ != wanted_ && amount_.goal() < 1.0e-4f) {
            type_ = wanted_;
            amount_.set(wantedAmount_, false);
            for (auto& c : channels_) c.after = {};
        }
        for (Control* c : {&gain_, &level_, &amount_, &split_, &bright_, &dark_, &mix_, &output_}) c->tick();
        keepLows_.tick();
    }

    template <SaturatorType T>
    void bend(Channel& c, const float* in, int count, float* change) const noexcept {
        constexpr float part = 1.0f / Oversampler::kFactor;
        const float gain = gain_.value(), level = level_.value(), amount = amount_.value();
        const float gainStep = gain_.step() * part, levelStep = level_.step() * part, amountStep = amount_.step() * part;
        c.curve.process(in, count, change, [=](float x, int k) {
            const float t = static_cast<float>(k);
            return x + (amount + amountStep * t) * (saturatorShape(T, x * (gain + gainStep * t)) * (level + levelStep * t) - x);
        });
    }

    // What the curve adds to the signal x, in line with the delayed input.
    void change(Channel& c, float* x, int count, float* out) noexcept {
        const bool tape = type_ == SaturatorType::tape;
        for (int i = 0; i < count; ++i) {               // always followed, so that switching to tape does not click
            const float lifted = emphasis_.lift(x[i], c.before);
            if (tape) x[i] = lifted;
        }
        switch (type_) {
            case SaturatorType::tape: bend<SaturatorType::tape>(c, x, count, out); break;
            case SaturatorType::tube: bend<SaturatorType::tube>(c, x, count, out); break;
            case SaturatorType::soft: bend<SaturatorType::soft>(c, x, count, out); break;
            case SaturatorType::hard: bend<SaturatorType::hard>(c, x, count, out); break;
            case SaturatorType::fold: bend<SaturatorType::fold>(c, x, count, out); break;
        }
        for (int i = 0; i < count; ++i) out[i] = c.dc.process(tape ? emphasis_.lower(out[i], c.after) : out[i]);
    }

    void render(const ProcessInfo& info, float* left, float* right) noexcept override {
        float loudest = 0.0f;
        double changed = 0.0, total = 1.0e-12;
        inChunks(info.frames, [&](int) { tick(); },
            [&](int from, int count) {
                const std::array<float*, 2> io = {left + from, right + from};
                std::array<std::array<float, kChunk>, 2> dry, driven, added;
                for (std::size_t i = 0; i < static_cast<std::size_t>(count); ++i) {
                    loudest = std::max({loudest, std::abs(io[0][i]), std::abs(io[1][i])});
                    driven[0][i] = io[0][i];
                    driven[1][i] = io[1][i];
                    keepLows_.process(driven[0][i], driven[1][i]);
                }
                for (std::size_t c = 0; c < 2; ++c) {
                    change(channels_[c], driven[c].data(), count, added[c].data());
                    channels_[c].delay.process(io[c], count, dry[c].data());
                }
                for (int i = 0; i < count; ++i) {
                    gain_.next();
                    level_.next();
                    amount_.next();
                    const float split = split_.next(), bright = bright_.next(), dark = dark_.next(), mix = mix_.next(), output = output_.next();
                    for (std::size_t c = 0; c < 2; ++c) {
                        const float x = dry[c][static_cast<std::size_t>(i)], extra = added[c][static_cast<std::size_t>(i)], wet = x + extra;
                        const float v = (wet - channels_[c].tone) * split, low = v + channels_[c].tone;
                        channels_[c].tone = low + v;
                        io[c][i] = output * (x + mix * (extra + bright * (wet - low) + dark * low));
                        changed += static_cast<double>(extra) * extra;
                        total += static_cast<double>(wet) * wet;
                    }
                }
            });
        show(0, loudest);
        show(1, std::min(1.0f, static_cast<float>(std::sqrt(changed / total))));
    }

    std::array<Channel, 2> channels_;
    Emphasis emphasis_;
    Control gain_, level_, amount_, split_, bright_, dark_, mix_, output_;
    CutFilter<Cut::lows, 2> keepLows_;
    SaturatorType type_ = SaturatorType::tape, wanted_ = SaturatorType::tape;
    float wantedAmount_ = 0.0f;
};

}  // namespace

void addSaturator(std::vector<DeviceSpec>& list) {
    DeviceSpec s = makeSpec(DeviceKind::audioEffect, kDistortion, "saturator", "fire", "Saturator", "饱和",
        "Adds overtones: from the warmth of tape and tubes to hard clipping and metallic wave folding. Use a little on single tracks and buses to make them denser, "
        "a lot to distort. The level stays about the same, so the effect is easy to judge.");
    using D = Saturator;
    Params p(s, D::kCount);
    p[D::kType] = ParamSpec::choice("type", "Type", "类型", {"tape", "tube", "soft", "hard", "fold"}, 0, {"磁带", "电子管", "柔和", "硬削", "折叠"}).in("Drive", "驱动")
                      .tip("Tape rounds the highs first, tube is asymmetric, soft bends gently, hard clips, fold turns the peaks around.");
    p[D::kDrive] = ParamSpec::db("drive", "Drive", "驱动", 0, 40, 10).in("Drive", "驱动").tip("How hard the signal is pushed. 0 dB is clean.");
    p[D::kKeepLows] = ParamSpec::freq("keep_lows", "Keep lows", "保留低频", 20, 500, 20).in("Drive", "驱动").tip("Frequencies below this stay clean, which keeps basses firm. 20 Hz is off.");
    p[D::kTone] = ParamSpec::percent("tone", "Tone", "音色", 0, -100, 100).in("Output", "输出").tip("Tilts the distorted sound: negative is darker, positive brighter.");
    p[D::kMix] = ParamSpec::percent("mix", "Mix", "混合", 100).in("Output", "输出").tip("Balance between the clean and the distorted sound.");
    p[D::kOutput] = ParamSpec::db("output", "Output", "输出", -24, 24, 0).in("Output", "输出").tip("Level after everything.");

    addPreset(s, "Tape warmth", "磁带温暖", kDistortion, {});
    addPreset(s, "Tube glow", "电子管暖光", kDistortion, {{"type", 1}, {"drive", 14}, {"tone", -10}});
    addPreset(s, "Bass grit", "贝斯颗粒", kDistortion, {{"type", 1}, {"drive", 22}, {"keep_lows", 120}, {"mix", 70}});
    addPreset(s, "Drum smash", "鼓组重击", kDistortion, {{"type", 2}, {"drive", 24}, {"mix", 45}});
    addPreset(s, "Clipper", "削波", kDistortion, {{"type", 3}, {"drive", 6}, {"output", -1}});
    addPreset(s, "Distorted lead", "失真主音", kDistortion, {{"type", 2}, {"drive", 34}, {"tone", -25}, {"output", -2}});
    addPreset(s, "Folded metal", "折叠金属", kDistortion, {{"type", 4}, {"drive", 20}, {"tone", -20}, {"mix", 80}});
    addPreset(s, "Mix glue", "混音胶合", kDistortion, {{"type", 0}, {"drive", 5}});
    addDevice<Saturator>(list, std::move(s));
}

}  // namespace bitlody::fx
