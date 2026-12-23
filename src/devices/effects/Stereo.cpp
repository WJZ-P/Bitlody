// "stereo": gain, balance and width. Everything except the filters is one 2 x 2 matrix whose entries
// glide, so that switches do not click.
//
// visuals.values[0] = correlation of the output, -1 (out of phase) .. 1 (mono)
// visuals.values[1] = balance of the output, -1 (left) .. 1 (right)
#include "devices/effects/CutFilter.h"
#include "devices/effects/Registry.h"
#include "dsp/Filters.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace bitlody::fx {

namespace {

class StereoTool final : public AudioEffect {
public:
    enum { kGain, kPan, kPanLaw, kWidth, kMonoBelow, kSwap, kFlipLeft, kFlipRight, kDcFilter, kCount };

private:
    void start() override {
        for (Control* c : {&ll_, &lr_, &rl_, &rr_, &dc_}) c->prepare(rate(), 6.0);
        for (auto& f : sideCut_) f.prepare(rate());
        dcL_.prepare(rate());
        dcR_.prepare(rate());
        meter_ = coefficient(150.0);
    }

    void clear() noexcept override {
        for (auto& f : sideCut_) f.reset();
        dcL_.reset();
        dcR_.reset();
        sumLL_ = sumRR_ = sumLR_ = 0.0f;
    }

    void update(bool jump) noexcept override {
        // Pan laws are relative to the centre, which therefore never changes the level.
        const float pan = param(kPan) * 0.01f, angle = std::numbers::pi_v<float> * 0.25f * (1.0f + pan);
        const float linearL = 1.0f - pan, linearR = 1.0f + pan;
        const float powerL = std::max(0.0f, std::numbers::sqrt2_v<float> * std::cos(angle)), powerR = std::max(0.0f, std::numbers::sqrt2_v<float> * std::sin(angle));
        float panL = 1.0f, panR = 1.0f;
        if (pan != 0.0f)
            switch (whole(kPanLaw)) {
                case 1: panL = powerL; panR = powerR; break;                                        // +3 dB at the side
                case 2: panL = std::sqrt(linearL * powerL); panR = std::sqrt(linearR * powerR); break;   // +4.5 dB
                case 3: panL = linearL; panR = linearR; break;                                      // +6 dB
                default: panL = std::min(1.0f, linearL); panR = std::min(1.0f, linearR); break;     // balance
            }
        const float gain = param(kGain) <= -60.0f ? 0.0f : toGain(param(kGain));
        panL *= gain * (on(kFlipLeft) ? -1.0f : 1.0f);
        panR *= gain * (on(kFlipRight) ? -1.0f : 1.0f);
        // Width: how much of the other channel is mixed in.
        const float width = param(kWidth) * 0.01f, own = 0.5f * (1.0f + width), other = 0.5f * (1.0f - width);
        const bool swap = on(kSwap);
        ll_.set(panL * (swap ? other : own), jump);
        lr_.set(panL * (swap ? own : other), jump);
        rl_.set(panR * (swap ? own : other), jump);
        rr_.set(panR * (swap ? other : own), jump);
        for (auto& f : sideCut_) f.set(param(kMonoBelow), jump);
        dc_.set(on(kDcFilter) ? 1.0f : 0.0f, jump);
    }

    void render(const ProcessInfo& info, float* left, float* right) noexcept override {
        inChunks(info.frames,
            [&](int) {
                for (Control* c : {&ll_, &lr_, &rl_, &rr_, &dc_}) c->tick();
                for (auto& f : sideCut_) f.tick();
            },
            [&](int from, int count) {
                for (int i = from; i < from + count; ++i) {
                    float l = left[i], r = right[i];
                    const float dc = dc_.next();
                    l += dc * (dcL_.process(l) - l);
                    r += dc * (dcR_.process(r) - r);
                    // Mono bass: the low part of the difference between the channels is taken away.
                    const float side = 0.5f * (l - r);
                    float kept = side, unused = 0.0f;
                    for (auto& f : sideCut_) f.process(kept, unused);
                    l -= side - kept;
                    r += side - kept;
                    const float outL = ll_.next() * l + lr_.next() * r, outR = rl_.next() * l + rr_.next() * r;
                    left[i] = outL;
                    right[i] = outR;
                    sumLL_ += (outL * outL - sumLL_) * meter_;
                    sumRR_ += (outR * outR - sumRR_) * meter_;
                    sumLR_ += (outL * outR - sumLR_) * meter_;
                }
            });
        const float power = std::sqrt(sumLL_ * sumRR_), total = sumLL_ + sumRR_;
        show(0, power > 1.0e-10f ? std::clamp(sumLR_ / power, -1.0f, 1.0f) : 0.0f);
        show(1, total > 1.0e-10f ? (sumRR_ - sumLL_) / total : 0.0f);
    }

    Control ll_, lr_, rl_, rr_;             // output from input: first letter output, second input
    Control dc_;
    std::array<CutFilter<Cut::lows, 2>, 2> sideCut_;
    dsp::DcBlocker dcL_, dcR_;
    float meter_ = 0.0f, sumLL_ = 0.0f, sumRR_ = 0.0f, sumLR_ = 0.0f;
};

}  // namespace

void addStereo(std::vector<DeviceSpec>& list) {
    DeviceSpec s = makeSpec(DeviceKind::audioEffect, kUtility, "stereo", "arrows-left-right", "Stereo tool", "立体声工具",
        "Gain, balance, width and phase in one place. Use it to turn a track down before other effects, to narrow or widen it, to keep the bass in the middle, "
        "or to repair a recording with swapped or inverted channels.");
    using D = StereoTool;
    Params p(s, D::kCount);
    p[D::kGain] = ParamSpec::db("gain", "Gain", "增益", -60, 24, 0).in("Level", "电平").tip("Level. -60 dB is silence.");
    p[D::kPan] = ParamSpec::percent("pan", "Pan", "声像", 0, -100, 100).in("Level", "电平").tip("Moves the sound to the left (negative) or right.");
    p[D::kPanLaw] = ParamSpec::choice("pan_law", "Pan law", "声像律", {"balance", "3 dB", "4.5 dB", "6 dB"}, 0, {"平衡", "3 dB", "4.5 dB", "6 dB"}).in("Level", "电平")
                        .tip("How much louder one side gets when panned hard. Balance only turns the other side down. The centre is always unchanged.");
    p[D::kWidth] = ParamSpec::percent("width", "Width", "宽度", 100, 0, 200).in("Stereo", "立体声").tip("0 % is mono, 100 % unchanged, more is wider.");
    p[D::kMonoBelow] = ParamSpec::freq("mono_below", "Mono below", "低频单声道", 20, 500, 20).in("Stereo", "立体声").tip("Everything below this frequency goes to the middle. 20 Hz is off.");
    p[D::kSwap] = ParamSpec::toggle("swap", "Swap", "左右互换", false).in("Stereo", "立体声").tip("Exchanges left and right.");
    p[D::kFlipLeft] = ParamSpec::toggle("flip_left", "Flip left", "左反相", false).in("Repair", "修正").tip("Inverts the phase of the left channel.");
    p[D::kFlipRight] = ParamSpec::toggle("flip_right", "Flip right", "右反相", false).in("Repair", "修正").tip("Inverts the phase of the right channel.");
    p[D::kDcFilter] = ParamSpec::toggle("dc_filter", "DC filter", "去直流", false).in("Repair", "修正").tip("Removes a constant offset, which wastes headroom.");

    addPreset(s, "Neutral", "中性", kUtility, {});
    addPreset(s, "Mono", "单声道", kUtility, {{"width", 0}});
    addPreset(s, "Wide", "加宽", kUtility, {{"width", 150}, {"mono_below", 120}});
    addPreset(s, "Bass in the middle", "低频居中", kUtility, {{"mono_below", 150}});
    addPreset(s, "Turn down 6 dB", "降低 6 dB", kUtility, {{"gain", -6}});
    addPreset(s, "Swap channels", "交换声道", kUtility, {{"swap", 1}});
    addDevice<StereoTool>(list, std::move(s));
}

}  // namespace bitlody::fx
