// "ducker": the pumping of a sidechain compressor without a sidechain. A volume curve repeats in time
// with the song; its shape is duckerAmount() in EffectCurves.h.
//
// visuals.reductionDb = strongest reduction in the block
// visuals.values[0] = position in the cycle, 0..1
// visuals.values[1] = gain now, linear
#include "devices/effects/Registry.h"
#include "devices/effects/Sync.h"

#include <algorithm>
#include <cmath>

namespace bitlody::fx {

namespace {

class Ducker final : public AudioEffect {
public:
    enum { kRate, kDepth, kAttack, kHold, kRelease, kCurve, kOffset, kCount };

private:
    void start() override {
        for (Control* c : {&depth_, &attack_, &hold_, &release_, &curve_, &offset_}) c->prepare(rate(), 20.0);
        smooth_ = coefficient(1.0);
    }

    void clear() noexcept override {
        clock_.reset();
        gain_ = -1.0;      // unknown: take over the first value instead of sliding to it
        show(1, 1.0f);
    }

    void update(bool jump) noexcept override {
        beats_ = kRateChoice.beats(whole(kRate));
        depth_.set(param(kDepth) * 0.01f, jump);
        attack_.set(param(kAttack) * 0.01f, jump);
        hold_.set(param(kHold) * 0.01f, jump);
        release_.set(param(kRelease) * 0.01f, jump);
        curve_.set(param(kCurve) * 0.01f, jump);
        offset_.set(param(kOffset) * 0.01f, jump);
    }

    void render(const ProcessInfo& info, float* left, float* right) noexcept override {
        const double startCycle = clock_.advance(info) / beats_ + kTinyPhase, perFrame = clock_.beatsPerFrame() / beats_;
        double phase = 0.0;
        float lowest = 1.0f;
        DuckerShape shape;
        inChunks(info.frames,
            [&](int) { for (Control* c : {&depth_, &attack_, &hold_, &release_, &curve_, &offset_}) c->tick(); },
            [&](int from, int count) {
                shape = {attack_.goal(), hold_.goal(), release_.goal(), curve_.goal()};
                for (int i = from; i < from + count; ++i) {
                    const double cycles = startCycle + i * perFrame - offset_.next();
                    phase = cycles - std::floor(cycles);
                    const double target = 1.0 - static_cast<double>(depth_.next()) * duckerAmount(shape, phase);
                    gain_ = gain_ < 0.0 || std::abs(target - gain_) < 1.0e-6 ? target : gain_ + (target - gain_) * smooth_;
                    const float gain = static_cast<float>(gain_);
                    lowest = std::min(lowest, gain);
                    left[i] *= gain;
                    right[i] *= gain;
                }
            });
        visuals.reductionDb.store(std::min(-kQuietDb, -toDb(lowest)), std::memory_order_relaxed);
        show(0, static_cast<float>(phase));
        show(1, static_cast<float>(gain_));
    }

    BeatClock clock_;
    Control depth_, attack_, hold_, release_, curve_, offset_;
    double beats_ = 1.0;
    double gain_ = -1.0;        // in double, as slow smoothing would not arrive exactly in float
    float smooth_ = 1.0f;
};

}  // namespace

void addDucker(std::vector<DeviceSpec>& list) {
    DeviceSpec s = makeSpec(DeviceKind::audioEffect, kDynamics, "ducker", "arrows-down-up", "Ducker", "闪避泵感",
        "Pulls the volume down on every beat and lets it swell back: the pumping of dance music, without having to route a kick into a compressor. "
        "Put it on basses, pads and leads. It follows the song position.");
    using D = Ducker;
    Params p(s, D::kCount);
    p[D::kRate] = kRateChoice.param("rate", "Rate", "速率", "1/4").in("Duck", "闪避").tip("How often the volume ducks.");
    p[D::kDepth] = ParamSpec::percent("depth", "Depth", "深度", 80).in("Duck", "闪避").tip("How far the volume goes down. 100 % is silence, 0 % does nothing.");
    p[D::kAttack] = ParamSpec::percent("attack", "Attack", "下降", 1, 0, 50).in("Shape", "形状").tip("Time to go down, in percent of the cycle.");
    p[D::kHold] = ParamSpec::percent("hold", "Hold", "保持", 6, 0, 90).in("Shape", "形状").tip("Time to stay down, in percent of the cycle.");
    p[D::kRelease] = ParamSpec::percent("release", "Release", "恢复", 65, 1, 100).in("Shape", "形状").tip("Time to come back, in percent of the cycle.");
    p[D::kCurve] = ParamSpec::percent("curve", "Curve", "曲线", 25, -100, 100).in("Shape", "形状").tip("Positive comes back late, negative comes back early, 0 is a straight line.");
    p[D::kOffset] = ParamSpec::percent("offset", "Offset", "偏移", 0, -50, 50).in("Shape", "形状").tip("Moves the curve against the beat, in percent of the cycle.");

    addPreset(s, "Four on the floor", "四踩律动", kDynamics, {});
    addPreset(s, "Subtle breathing", "轻微呼吸", kDynamics, {{"depth", 35}, {"release", 80}, {"curve", 0}});
    addPreset(s, "Hard pump", "强力泵感", kDynamics, {{"depth", 100}, {"hold", 12}, {"release", 60}, {"curve", 50}});
    addPreset(s, "Offbeat bass", "反拍贝斯", kDynamics, {{"depth", 100}, {"hold", 42}, {"release", 10}, {"curve", 0}});
    addPreset(s, "Eighth pulse", "八分脉冲", kDynamics, {{"rate", kRateChoice.at("1/8")}, {"depth", 70}, {"release", 70}});
    addPreset(s, "Half-bar swell", "半小节渐强", kDynamics, {{"rate", kRateChoice.at("1/2")}, {"depth", 90}, {"release", 95}, {"curve", 40}});
    addDevice<Ducker>(list, std::move(s));
}

}  // namespace bitlody::fx
