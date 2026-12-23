// "phaser": a chain of all-pass filters whose frequency sweeps. Mixed with the dry sound it cuts moving
// notches, one per pair of stages.
//
// visuals.values[0] and [1] = frequency of the left and right channel now, Hz
#include "devices/effects/Registry.h"
#include "devices/effects/Sync.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace bitlody::fx {

namespace {

constexpr double kSweepOctaves = 2.5;      // up and down from the centre at full depth
constexpr std::array<int, 6> kStageCounts = {2, 4, 6, 8, 10, 12};

class Phaser final : public AudioEffect {
public:
    enum { kRate, kSync, kDepth, kShape, kPhase, kStages, kCentre, kFeedback, kMix, kCount };

private:
    void start() override {
        for (Control* c : {&depth_, &octave_, &phase_, &feedback_, &mix_, &dip_}) c->prepare(rate(), 25.0);
        dip_.prepare(rate(), 3.0);
        for (auto& c : channels_) c.sweep.prepare(rate(), 4.0);
    }

    void clear() noexcept override {
        for (auto& c : channels_) { c.stage.fill(0.0f); c.last = 0.0f; }
        clock_.reset();
        lfo_.reset();
        started_ = false;
    }

    void update(bool jump) noexcept override {
        depth_.set(static_cast<float>(param(kDepth) * 0.01 * kSweepOctaves), jump);
        octave_.set(std::log2(param(kCentre)), jump);
        phase_.set(param(kPhase) / 360.0f, jump);
        feedback_.set(param(kFeedback) * 0.01f, jump);
        mix_.set(param(kMix) * 0.01f, jump);
        wantedStages_ = kStageCounts[static_cast<std::size_t>(whole(kStages))];
        if (jump) { stages_ = wantedStages_; dip_.set(1.0f, true); }
    }

    // Gain of the trapezoidal one-pole at a frequency given in octaves.
    float poleAt(float octave) const noexcept {
        const double hz = std::clamp(std::exp2(static_cast<double>(octave)), 15.0, 0.45 * rate());
        const double g = std::tan(std::numbers::pi * hz / rate());
        return static_cast<float>(g / (1.0 + g));
    }

    void render(const ProcessInfo& info, float* left, float* right) noexcept override {
        lfo_.advance(info, clock_.advance(info), kFreeRateChoice.beats(whole(kSync)), param(kRate));
        const auto shape = static_cast<LfoShape>(whole(kShape));
        inChunks(info.frames,
            [&](int frame) {
                // The number of stages changes while the effect is faded out for a moment.
                if (stages_ != wantedStages_ && dip_.goal() < 1.0e-4f) stages_ = wantedStages_;
                dip_.set(stages_ == wantedStages_ ? 1.0f : 0.0f, false);
                for (Control* c : {&depth_, &octave_, &phase_, &feedback_, &mix_, &dip_}) c->tick();
                for (std::size_t c = 0; c < 2; ++c) {
                    const float lfo = lfoAt(shape, lfo_.at(frame) + static_cast<double>(phase_.goal()) * static_cast<double>(c));
                    channels_[c].sweep.set(octave_.goal() + depth_.goal() * lfo, !started_);
                    channels_[c].sweep.tick();
                    channels_[c].pole = started_ ? channels_[c].poleGoal : poleAt(channels_[c].sweep.goal());
                    channels_[c].poleGoal = poleAt(channels_[c].sweep.goal());
                    channels_[c].poleStep = (channels_[c].poleGoal - channels_[c].pole) * (1.0f / kChunk);
                }
                started_ = true;
            },
            [&](int from, int count) {
                for (int i = from; i < from + count; ++i) {
                    const float dip = dip_.next(), feedback = feedback_.next() * dip, mix = mix_.next() * dip;
                    left[i] += mix * (channels_[0].process(left[i], feedback, stages_) - left[i]);
                    right[i] += mix * (channels_[1].process(right[i], feedback, stages_) - right[i]);
                }
            });
        for (std::size_t c = 0; c < 2; ++c) show(c, std::exp2(channels_[c].sweep.goal()));
    }

    struct Channel {
        std::array<float, kStageCounts.back()> stage{};
        float last = 0.0f;
        float pole = 0.0f, poleGoal = 0.0f, poleStep = 0.0f;
        Control sweep;                      // octaves

        float process(float x, float feedback, int stages) noexcept {
            pole += poleStep;
            float y = x + bounded(feedback * last);
            for (int k = 0; k < stages; ++k) {
                float& s = stage[static_cast<std::size_t>(k)];
                const float v = (y - s) * pole, low = v + s;
                s = low + v;
                y = 2.0f * low - y;
            }
            last = y;
            return y;
        }
    };
    std::array<Channel, 2> channels_;
    Control depth_, octave_, phase_, feedback_, mix_, dip_;
    BeatClock clock_;
    LfoPhase lfo_;
    int stages_ = 6, wantedStages_ = 6;
    bool started_ = false;
};

}  // namespace

void addPhaser(std::vector<DeviceSpec>& list) {
    DeviceSpec s = makeSpec(DeviceKind::audioEffect, kModulation, "phaser", "flow-arrow", "Phaser", "移相",
        "Moving notches that make a sound swirl. Softer than a flanger. Classic on electric pianos, funk guitars, strings and pads.");
    using D = Phaser;
    Params p(s, D::kCount);
    p[D::kRate] = ParamSpec::freq("rate", "Rate", "速率", 0.01, 20, 0.35).in("Motion", "运动").tip("Speed of the sweep when it is not synced.");
    p[D::kSync] = kFreeRateChoice.param("sync", "Sync", "同步", "free").in("Motion", "运动").tip("Locks one sweep to a note length of the song. Free uses the rate.");
    p[D::kDepth] = ParamSpec::percent("depth", "Depth", "深度", 55).in("Motion", "运动").tip("How far the notches sweep around the centre.");
    p[D::kShape] = lfoShapeParam("shape", 1).in("Motion", "运动").tip("Path of the sweep.");
    p[D::kPhase] = ParamSpec::linear("phase", "Phase", "相位", 0, 180, 45, "°").in("Motion", "运动").tip("Shift between left and right, for width.");
    p[D::kStages] = ParamSpec::choice("stages", "Stages", "级数", {"2", "4", "6", "8", "10", "12"}, 2).in("Filter", "滤波").tip("Number of filters. Each pair makes one notch.");
    p[D::kCentre] = ParamSpec::freq("centre", "Centre", "中心频率", 80, 8000, 700).in("Filter", "滤波").tip("Frequency around which it sweeps.");
    p[D::kFeedback] = ParamSpec::percent("feedback", "Feedback", "反馈", 35, -95, 95).in("Filter", "滤波").tip("Makes the peaks between the notches sing.");
    p[D::kMix] = ParamSpec::percent("mix", "Mix", "混合", 50).in("Output", "输出").tip("The effect is strongest at 50 %.");

    addPreset(s, "Smooth", "平滑", kModulation, {});
    addPreset(s, "Electric piano", "电钢琴", kModulation, {{"rate", 0.6}, {"depth", 40}, {"stages", 1}, {"feedback", 15}, {"centre", 900}});
    addPreset(s, "Funk guitar", "放克吉他", kModulation, {{"rate", 1.4}, {"depth", 60}, {"stages", 1}, {"feedback", 50}, {"centre", 1100}});
    addPreset(s, "Deep space", "深空", kModulation, {{"rate", 0.05}, {"depth", 90}, {"stages", 5}, {"feedback", 70}, {"phase", 120}});
    addPreset(s, "Vowels", "元音", kModulation, {{"rate", 0.2}, {"depth", 45}, {"stages", 3}, {"feedback", 88}, {"centre", 600}});
    addPreset(s, "One-bar sweep", "一小节扫频", kModulation, {{"sync", kFreeRateChoice.at("1/1")}, {"depth", 80}, {"feedback", 55}});
    addPreset(s, "Rotor", "旋转", kModulation, {{"rate", 5.5}, {"depth", 30}, {"stages", 1}, {"phase", 90}, {"feedback", 0}});
    addDevice<Phaser>(list, std::move(s));
}

}  // namespace bitlody::fx
