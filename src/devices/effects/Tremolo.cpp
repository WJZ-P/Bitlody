// "tremolo": periodic volume changes. With the phase at 180 degrees the sound moves from side to side
// (auto-pan), with the square shape it becomes a rhythmic gate. The shape is tremoloGain() in EffectCurves.h.
//
// visuals.values[0] and [1] = gain of the left and right channel now, linear
// visuals.values[2] = position in the cycle, 0..1
#include "devices/effects/Registry.h"
#include "devices/effects/Sync.h"

#include <algorithm>
#include <cmath>

namespace bitlody::fx {

namespace {

class Tremolo final : public AudioEffect {
public:
    enum { kRate, kSync, kDepth, kShape, kWidth, kPhase, kSmooth, kCount };

private:
    void start() override {
        for (Control* c : {&depth_, &width_, &phase_}) c->prepare(rate(), 15.0);
    }

    void clear() noexcept override {
        clock_.reset();
        lfo_.reset();
        gainL_ = gainR_ = -1.0;     // unknown: take over the first value instead of sliding to it
        show(0, 1.0f);
        show(1, 1.0f);
    }

    void update(bool jump) noexcept override {
        depth_.set(param(kDepth) * 0.01f, jump);
        width_.set(param(kWidth) * 0.01f, jump);
        phase_.set(param(kPhase) / 360.0f, jump);
        smooth_ = coefficient(param(kSmooth) * 0.4);    // the knob is the time for a step to settle
    }

    static double approach(double gain, double target, float amount) noexcept {
        return gain < 0.0 || std::abs(target - gain) < 1.0e-6 ? target : gain + (target - gain) * amount;
    }

    void render(const ProcessInfo& info, float* left, float* right) noexcept override {
        lfo_.advance(info, clock_.advance(info), kFreeRateChoice.beats(whole(kSync)), param(kRate));
        const auto shape = static_cast<LfoShape>(whole(kShape));
        inChunks(info.frames,
            [&](int) { for (Control* c : {&depth_, &width_, &phase_}) c->tick(); },
            [&](int from, int count) {
                for (int i = from; i < from + count; ++i) {
                    const float depth = depth_.next(), width = width_.next();
                    const auto target = [&](double cycles) {
                        const double whole = std::floor(cycles);
                        return 1.0f - depth * (1.0f - tremoloGain(shape, width, cycles - whole, static_cast<std::int64_t>(whole)));
                    };
                    gainL_ = approach(gainL_, target(lfo_.at(i)), smooth_);
                    gainR_ = approach(gainR_, target(lfo_.at(i) + phase_.next()), smooth_);
                    left[i] *= static_cast<float>(gainL_);
                    right[i] *= static_cast<float>(gainR_);
                }
            });
        const double cycles = lfo_.at(info.frames);
        show(0, static_cast<float>(gainL_));
        show(1, static_cast<float>(gainR_));
        show(2, static_cast<float>(cycles - std::floor(cycles)));
    }

    BeatClock clock_;
    LfoPhase lfo_;
    Control depth_, width_, phase_;
    double gainL_ = -1.0, gainR_ = -1.0;    // in double, as slow smoothing would not arrive exactly in float
    float smooth_ = 1.0f;
};

}  // namespace

void addTremolo(std::vector<DeviceSpec>& list) {
    DeviceSpec s = makeSpec(DeviceKind::audioEffect, kModulation, "tremolo", "wave-sine", "Tremolo & auto-pan", "颤音与自动声像",
        "Changes the volume periodically: a gentle tremolo for electric pianos, a chopping gate for pads, or, with a phase of 180 degrees, a sound that wanders from "
        "side to side. Can lock to the song.");
    using D = Tremolo;
    Params p(s, D::kCount);
    p[D::kRate] = ParamSpec::freq("rate", "Rate", "速率", 0.05, 40, 5).in("Motion", "运动").tip("Speed when it is not synced.");
    p[D::kSync] = kFreeRateChoice.param("sync", "Sync", "同步", "free").in("Motion", "运动").tip("Locks one cycle to a note length of the song. Free uses the rate.");
    p[D::kDepth] = ParamSpec::percent("depth", "Depth", "深度", 50).in("Motion", "运动").tip("How far the volume goes down. 0 % does nothing.");
    p[D::kShape] = lfoShapeParam("shape", 0).in("Shape", "形状").tip("Sine is soft, square is a gate, the ramps swell or fade in every cycle.");
    p[D::kWidth] = ParamSpec::percent("width", "Width", "占空", 50, 5, 95).in("Shape", "形状").tip("Part of the cycle in which the square is open; leans the other shapes to one side.");
    p[D::kPhase] = ParamSpec::linear("phase", "Phase", "相位", 0, 180, 0, "°").in("Shape", "形状").tip("Shift between left and right: 0 moves both together, 180 moves the sound from side to side.");
    p[D::kSmooth] = ParamSpec::time("smooth", "Smooth", "平滑", 0.5, 100, 4).in("Shape", "形状").tip("Rounds off hard edges.");

    addPreset(s, "Electric piano", "电钢琴", kModulation, {});
    addPreset(s, "Auto-pan", "自动声像", kModulation, {{"sync", kFreeRateChoice.at("1/2")}, {"depth", 80}, {"phase", 180}});
    addPreset(s, "Slow drift", "缓慢漂移", kModulation, {{"rate", 0.15}, {"depth", 45}, {"phase", 180}});
    addPreset(s, "Trance gate", "节奏门", kModulation, {{"sync", kFreeRateChoice.at("1/16")}, {"depth", 100}, {"shape", 4}, {"width", 55}, {"smooth", 3}});
    addPreset(s, "Eighth chop", "八分切片", kModulation, {{"sync", kFreeRateChoice.at("1/8")}, {"depth", 90}, {"shape", 4}, {"width", 40}, {"smooth", 5}});
    addPreset(s, "Swell", "渐强", kModulation, {{"sync", kFreeRateChoice.at("1/4")}, {"depth", 95}, {"shape", 2}, {"smooth", 8}});
    addPreset(s, "Radio flutter", "信号闪烁", kModulation, {{"rate", 11}, {"depth", 60}, {"shape", 5}, {"smooth", 12}, {"phase", 60}});
    addDevice<Tremolo>(list, std::move(s));
}

}  // namespace bitlody::fx
