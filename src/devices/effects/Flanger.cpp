// "flanger": mixes the sound with a copy whose very short delay sweeps up and down, like two tape
// machines that drift against each other.
//
// visuals.values[0] and [1] = delay of the left and right channel now, ms
#include "devices/effects/Registry.h"
#include "devices/effects/Sync.h"
#include "dsp/DelayLine.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace bitlody::fx {

namespace {

constexpr double kMaxDelayMs = 10.0;
constexpr double kSweepOctaves = 2.0;      // up and down from the set delay at full depth

class Flanger final : public AudioEffect {
public:
    enum { kRate, kSync, kDepth, kShape, kPhase, kDelay, kFeedback, kMix, kCount };

private:
    void start() override {
        for (auto& line : lines_) line.resize(framesFor(kMaxDelayMs * std::exp2(kSweepOctaves)) + 8);
        for (Control* c : {&depth_, &octave_, &phase_, &feedback_, &mix_}) c->prepare(rate(), 30.0);
        for (auto& s : sweep_) s.prepare(rate(), 4.0);
    }

    void clear() noexcept override {
        for (auto& line : lines_) line.clear();
        clock_.reset();
        lfo_.reset();
        started_ = false;
    }

    void update(bool jump) noexcept override {
        depth_.set(static_cast<float>(param(kDepth) * 0.01 * kSweepOctaves), jump);
        octave_.set(static_cast<float>(std::log2(param(kDelay) * 0.001 * rate())), jump);
        phase_.set(param(kPhase) / 360.0f, jump);
        feedback_.set(param(kFeedback) * 0.01f, jump);
        mix_.set(param(kMix) * 0.01f, jump);
    }

    void render(const ProcessInfo& info, float* left, float* right) noexcept override {
        lfo_.advance(info, clock_.advance(info), kFreeRateChoice.beats(whole(kSync)), param(kRate));
        const auto shape = static_cast<LfoShape>(whole(kShape));
        inChunks(info.frames,
            [&](int frame) {
                for (Control* c : {&depth_, &octave_, &phase_, &feedback_, &mix_}) c->tick();
                for (std::size_t c = 0; c < 2; ++c) {
                    const float lfo = lfoAt(shape, lfo_.at(frame) + static_cast<double>(phase_.goal()) * static_cast<double>(c));
                    sweep_[c].set(std::max(1.0f, std::exp2(octave_.goal() + depth_.goal() * lfo)), !started_);
                    sweep_[c].tick();
                }
                started_ = true;
            },
            [&](int from, int count) {
                for (int i = from; i < from + count; ++i) {
                    const float feedback = feedback_.next(), mix = mix_.next();
                    const float wetL = lines_[0].read(sweep_[0].next()), wetR = lines_[1].read(sweep_[1].next());
                    lines_[0].push(left[i] + bounded(feedback * wetL));
                    lines_[1].push(right[i] + bounded(feedback * wetR));
                    left[i] += mix * (wetL - left[i]);
                    right[i] += mix * (wetR - right[i]);
                }
            });
        for (std::size_t c = 0; c < 2; ++c) show(c, static_cast<float>(sweep_[c].value() * 1000.0 / rate()));
    }

    std::array<dsp::DelayLine, 2> lines_;
    std::array<Control, 2> sweep_;          // delay in frames
    Control depth_, octave_, phase_, feedback_, mix_;
    BeatClock clock_;
    LfoPhase lfo_;
    bool started_ = false;
};

}  // namespace

void addFlanger(std::vector<DeviceSpec>& list) {
    DeviceSpec s = makeSpec(DeviceKind::audioEffect, kModulation, "flanger", "wind", "Flanger", "镶边",
        "A sweeping comb filter: jet planes, metallic shimmer, robotic voices. Works best on sounds with many overtones such as noise, drums, distorted guitars and saws.");
    using D = Flanger;
    Params p(s, D::kCount);
    p[D::kRate] = ParamSpec::freq("rate", "Rate", "速率", 0.01, 20, 0.2).in("Motion", "运动").tip("Speed of the sweep when it is not synced.");
    p[D::kSync] = kFreeRateChoice.param("sync", "Sync", "同步", "free").in("Motion", "运动").tip("Locks one sweep to a note length of the song. Free uses the rate.");
    p[D::kDepth] = ParamSpec::percent("depth", "Depth", "深度", 65).in("Motion", "运动").tip("How far the delay sweeps around its setting: two octaves up and down at 100 %.");
    p[D::kShape] = lfoShapeParam("shape", 1).in("Motion", "运动").tip("Path of the sweep.");
    p[D::kPhase] = ParamSpec::linear("phase", "Phase", "相位", 0, 180, 60, "°").in("Motion", "运动").tip("Shift between left and right, for width.");
    p[D::kDelay] = ParamSpec::time("delay", "Delay", "延迟", 0.1, kMaxDelayMs, 1.6).in("Comb", "梳状").tip("Delay around which it sweeps. Short sounds hollow and high, long sounds like a chorus.");
    p[D::kFeedback] = ParamSpec::percent("feedback", "Feedback", "反馈", 45, -95, 95).in("Comb", "梳状").tip("Sharpens the comb. Negative values change its colour.");
    p[D::kMix] = ParamSpec::percent("mix", "Mix", "混合", 50).in("Output", "输出").tip("The effect is strongest at 50 %.");

    addPreset(s, "Slow jet", "慢速喷气机", kModulation, {});
    addPreset(s, "Subtle shimmer", "微光", kModulation, {{"rate", 0.12}, {"depth", 40}, {"feedback", 15}, {"mix", 30}});
    addPreset(s, "Metal tube", "金属管", kModulation, {{"rate", 0.08}, {"depth", 25}, {"delay", 3.5}, {"feedback", 88}, {"mix", 45}});
    addPreset(s, "Hollow", "空洞", kModulation, {{"rate", 0.25}, {"feedback", -70}, {"delay", 0.9}});
    addPreset(s, "Two-bar sweep", "两小节扫频", kModulation, {{"sync", kFreeRateChoice.at("2/1")}, {"depth", 90}, {"feedback", 60}});
    addPreset(s, "Robot", "机器人", kModulation, {{"rate", 0.01}, {"depth", 0}, {"delay", 8}, {"feedback", 85}, {"phase", 0}});
    addPreset(s, "Random steps", "随机步进", kModulation, {{"sync", kFreeRateChoice.at("1/8")}, {"shape", 5}, {"depth", 80}, {"feedback", 70}});
    addDevice<Flanger>(list, std::move(s));
}

}  // namespace bitlody::fx
