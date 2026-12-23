// "transient": makes the beginning and the tail of every sound louder or quieter, independent of the
// level. It compares an envelope that follows at once with one that follows slowly: they differ only
// while the sound is changing.
//
// visuals.reductionDb = how far the block was turned down at most
// visuals.values[0] = gain now, dB
// visuals.values[1] = part of it that belongs to the attack, dB
// visuals.values[2] = part of it that belongs to the sustain, dB
#include "devices/effects/Registry.h"

#include <algorithm>
#include <cmath>

namespace bitlody::fx {

namespace {

class Transient final : public AudioEffect {
public:
    enum { kAttack, kSustain, kAttackTime, kSustainTime, kOutput, kCount };

private:
    static constexpr float kFloor = 1.0e-4f;    // -80 dB: what is quieter is noise and not worth shaping
    static constexpr float kMost = 24.0f;       // dB

    void start() override {
        for (Control* c : {&attack_, &sustain_, &output_}) c->prepare(rate(), 15.0);
        fall_ = 1.0f - coefficient(35.0);       // long enough to hold the peaks of a bass note
        quick_ = coefficient(0.6);
        smooth_ = coefficient(0.4);
    }

    void clear() noexcept override { peak_ = early_ = late_ = tail_ = kFloor; gainDb_ = 0.0f; }

    void update(bool jump) noexcept override {
        attack_.set(param(kAttack) * 0.01f, jump);
        sustain_.set(param(kSustain) * 0.01f, jump);
        output_.set(toGain(param(kOutput)), jump);
        slow_ = coefficient(param(kAttackTime));
        tailFall_ = 1.0f - coefficient(param(kSustainTime));
    }

    void render(const ProcessInfo& info, float* left, float* right) noexcept override {
        float attackPart = 0.0f, sustainPart = 0.0f, lowest = 0.0f;
        inChunks(info.frames,
            [&](int) { for (Control* c : {&attack_, &sustain_, &output_}) c->tick(); },
            [&](int from, int count) {
                for (int i = from; i < from + count; ++i) {
                    const float x = std::max({std::abs(left[i]), std::abs(right[i]), kFloor});
                    peak_ = std::max(x, peak_ * fall_);
                    early_ = std::min(peak_, early_ + (peak_ - early_) * quick_);
                    late_ = std::min(peak_, late_ + (peak_ - late_) * slow_);
                    tail_ = std::max(peak_, tail_ * tailFall_);

                    const float attack = attack_.next(), sustain = sustain_.next();
                    attackPart = attack != 0.0f ? attack * std::min(kMost, toDb(early_ / late_)) : 0.0f;
                    sustainPart = sustain != 0.0f ? sustain * std::min(kMost, toDb(tail_ / peak_)) : 0.0f;
                    gainDb_ += (attackPart + sustainPart - gainDb_) * smooth_;
                    if (attack == 0.0f && sustain == 0.0f && std::abs(gainDb_) < 1.0e-5f) gainDb_ = 0.0f;
                    lowest = std::min(lowest, gainDb_);

                    const float gain = toGain(gainDb_) * output_.next();
                    left[i] *= gain;
                    right[i] *= gain;
                }
            });
        visuals.reductionDb.store(-lowest, std::memory_order_relaxed);
        show(0, gainDb_);
        show(1, attackPart);
        show(2, sustainPart);
    }

    Control attack_, sustain_, output_;
    float fall_ = 1.0f, quick_ = 1.0f, slow_ = 1.0f, tailFall_ = 1.0f, smooth_ = 1.0f;
    float peak_ = kFloor;       // envelope that both comparisons start from
    float early_ = kFloor, late_ = kFloor, tail_ = kFloor;
    float gainDb_ = 0.0f;
};

}  // namespace

void addTransient(std::vector<DeviceSpec>& list) {
    DeviceSpec s = makeSpec(DeviceKind::audioEffect, kDynamics, "transient", "lightning", "Transient shaper", "瞬态塑形",
        "Turns the hit and the tail of every sound up or down, whatever its level. Use it to make drums snappier or softer and to shorten or lengthen their ring.");
    using D = Transient;
    Params p(s, D::kCount);
    p[D::kAttack] = ParamSpec::percent("attack", "Attack", "起音", 0, -100, 100).in("Shape", "塑形").tip("More or less of the hit at the beginning of each sound.");
    p[D::kSustain] = ParamSpec::percent("sustain", "Sustain", "延音", 0, -100, 100).in("Shape", "塑形").tip("More or less of the tail of each sound.");
    p[D::kAttackTime] = ParamSpec::time("attack_time", "Attack time", "起音时长", 3, 80, 20).in("Shape", "塑形").tip("How long the hit is taken to last.");
    p[D::kSustainTime] = ParamSpec::time("sustain_time", "Sustain time", "延音时长", 60, 1500, 350).in("Shape", "塑形").tip("How long the tail is held up or pulled down.");
    p[D::kOutput] = ParamSpec::db("output", "Output", "输出", -24, 12, 0).in("Output", "输出").tip("Level after shaping.");

    addPreset(s, "Neutral", "中性", kDynamics, {});
    addPreset(s, "Snappy drums", "干脆鼓组", kDynamics, {{"attack", 45}, {"sustain", -25}, {"output", -2}});
    addPreset(s, "Soft hits", "柔化击打", kDynamics, {{"attack", -50}, {"attack_time", 30}, {"output", 1}});
    addPreset(s, "Dry room", "去除房间", kDynamics, {{"sustain", -60}, {"sustain_time", 500}});
    addPreset(s, "Long ring", "延长余韵", kDynamics, {{"sustain", 55}, {"sustain_time", 700}, {"output", -3}});
    addPreset(s, "Click", "敲击感", kDynamics, {{"attack", 90}, {"attack_time", 6}, {"output", -4}});
    addDevice<Transient>(list, std::move(s));
}

}  // namespace bitlody::fx
