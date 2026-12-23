// "chorus": up to six slightly delayed copies per channel whose delays wander, which detunes them.
//
// visuals.values[0..5] = delay of the voices of the left channel now, ms (0 = voice not used)
#include "devices/effects/CutFilter.h"
#include "devices/effects/Registry.h"
#include "devices/effects/Sync.h"
#include "dsp/DelayLine.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace bitlody::fx {

namespace {

constexpr int kVoices = 6;
constexpr double kMaxDelayMs = 40.0, kMaxSwingMs = 6.0;

class Chorus final : public AudioEffect {
public:
    enum { kRate, kDepth, kDelay, kVoiceCount, kSpread, kFeedback, kLowCut, kHighCut, kMix, kCount };

private:
    void start() override {
        for (auto& line : lines_) line.resize(framesFor(kMaxDelayMs + kMaxSwingMs) + 8);
        for (Control* c : {&swing_, &delay_, &spread_, &feedback_, &dry_, &wet_}) c->prepare(rate(), 40.0);
        for (auto& v : voices_) v.level.prepare(rate(), 30.0);
        for (auto& row : taps_)
            for (auto& tap : row) tap.prepare(rate(), 5.0);
        lowCut_.prepare(rate());
        highCut_.prepare(rate());
    }

    void clear() noexcept override {
        for (auto& line : lines_) line.clear();
        lowCut_.reset();
        highCut_.reset();
        last_ = {};
        phase_.reset();
        started_ = false;
    }

    void update(bool jump) noexcept override {
        // The depth is a depth of detuning (up to about 35 cents), so fast rates need smaller swings.
        const double swing = std::min(kMaxSwingMs, 1000.0 * 0.02 / (2.0 * std::numbers::pi * param(kRate)));
        swing_.set(static_cast<float>(param(kDepth) * 0.01 * swing * 0.001 * rate()), jump);
        delay_.set(static_cast<float>(param(kDelay) * 0.001 * rate()), jump);
        spread_.set(param(kSpread) * 0.01f, jump);
        const float angle = param(kMix) * 0.01f * 0.5f * std::numbers::pi_v<float>;
        dry_.set(std::max(0.0f, std::cos(angle)), jump);
        wet_.set(std::sin(angle), jump);
        const int count = whole(kVoiceCount);
        feedback_.set(param(kFeedback) * 0.01f / std::sqrt(static_cast<float>(count)), jump);   // the copies may add up
        for (int i = 0; i < kVoices; ++i) voices_[idx(i)].level.set(i < count ? 1.0f / std::sqrt(static_cast<float>(count)) : 0.0f, jump);
        lowCut_.set(param(kLowCut), jump);
        highCut_.set(param(kHighCut), jump);
    }

    void tick(int frame) noexcept {
        for (Control* c : {&swing_, &delay_, &spread_, &feedback_, &dry_, &wet_}) c->tick();
        lowCut_.tick();
        highCut_.tick();
        const double cycles = phase_.at(frame);
        const float swing = swing_.goal(), centre = std::max(delay_.goal(), swing + 2.0f + static_cast<float>(0.0005 * rate()));
        for (int i = 0; i < kVoices; ++i) {
            Voice& v = voices_[idx(i)];
            v.level.tick();
            v.sounds = v.level.value() > 0.0f || v.level.goal() > 0.0f;
            if (!v.sounds) continue;
            // Every voice has its own speed, so that the pattern does not repeat.
            static constexpr std::array<double, kVoices> speeds = {1.0, 0.87, 1.13, 0.94, 1.21, 0.79};
            for (int c = 0; c < 2; ++c) {
                const double at = cycles * speeds[idx(i)] + static_cast<double>(i) / kVoices + 0.25 * c * static_cast<double>(spread_.goal());
                Control& tap = taps_[idx(c)][idx(i)];
                tap.set(centre + swing * lfoAt(LfoShape::sine, at), !started_);
                tap.tick();
            }
        }
        started_ = true;
    }

    void render(const ProcessInfo& info, float* left, float* right) noexcept override {
        phase_.advance(info, 0.0, 0.0, param(kRate));
        inChunks(info.frames, [&](int frame) { tick(frame); },
            [&](int from, int count) {
                for (int i = from; i < from + count; ++i) {
                    const std::array<float, 2> in = {left[i], right[i]};
                    const float feedback = feedback_.next();
                    std::array<float, 2> wet = {0.0f, 0.0f};
                    for (std::size_t c = 0; c < 2; ++c) lines_[c].push(in[c] + bounded(feedback * last_[c]));
                    for (std::size_t v = 0; v < voices_.size(); ++v) {
                        if (!voices_[v].sounds) continue;
                        const float level = voices_[v].level.next();
                        wet[0] += level * lines_[0].read(taps_[0][v].next() + 1.0f);        // 1 is the frame that was just written
                        wet[1] += level * lines_[1].read(taps_[1][v].next() + 1.0f);
                    }
                    lowCut_.process(wet[0], wet[1]);
                    highCut_.process(wet[0], wet[1]);
                    last_ = wet;
                    const float dry = dry_.next(), mix = wet_.next();
                    left[i] = dry * in[0] + mix * wet[0];
                    right[i] = dry * in[1] + mix * wet[1];
                }
            });
        for (std::size_t v = 0; v < voices_.size(); ++v)
            show(v, voices_[v].sounds ? static_cast<float>(taps_[0][v].value() * 1000.0 / rate()) : 0.0f);
    }

    static std::size_t idx(int i) noexcept { return static_cast<std::size_t>(i); }

    struct Voice {
        Control level;
        bool sounds = false;
    };
    std::array<dsp::DelayLine, 2> lines_;
    CutFilter<Cut::lows, 1> lowCut_;
    CutFilter<Cut::highs, 1> highCut_;
    std::array<Voice, kVoices> voices_;
    std::array<std::array<Control, kVoices>, 2> taps_;      // delay in frames, by channel and voice
    std::array<float, 2> last_{};
    Control swing_, delay_, spread_, feedback_, dry_, wet_;
    LfoPhase phase_;
    bool started_ = false;
};

}  // namespace

void addChorus(std::vector<DeviceSpec>& list) {
    DeviceSpec s = makeSpec(DeviceKind::audioEffect, kModulation, "chorus", "users", "Chorus", "合唱",
        "Adds slightly detuned copies of the sound: wide and soft. Good for pads, electric pianos, clean guitars, strings and thin leads.");
    using D = Chorus;
    Params p(s, D::kCount);
    p[D::kRate] = ParamSpec::freq("rate", "Rate", "速率", 0.02, 10, 0.6).in("Motion", "运动").tip("Speed at which the copies drift.");
    p[D::kDepth] = ParamSpec::percent("depth", "Depth", "深度", 45).in("Motion", "运动").tip("How far the copies are detuned.");
    p[D::kDelay] = ParamSpec::time("delay", "Delay", "延迟", 2, kMaxDelayMs, 14).in("Voices", "声部").tip("Delay of the copies. Short is dense, long is loose.");
    p[D::kVoiceCount] = ParamSpec::whole("voices", "Voices", "声部数", 1, kVoices, 3).in("Voices", "声部").tip("Number of copies per channel.");
    p[D::kSpread] = ParamSpec::percent("spread", "Spread", "展宽", 100).in("Voices", "声部").tip("Difference between left and right.");
    p[D::kFeedback] = ParamSpec::percent("feedback", "Feedback", "反馈", 0, 0, 90).in("Voices", "声部").tip("Feeds the copies back for a denser, more metallic sound.");
    p[D::kLowCut] = ParamSpec::freq("low_cut", "Low cut", "低切", 20, 1000, 100).in("Tone", "音色").tip("Keeps the bass out of the copies, so that it stays firm. 20 Hz is off.");
    p[D::kHighCut] = ParamSpec::freq("high_cut", "High cut", "高切", 1000, 20000, 14000).in("Tone", "音色").tip("Softens the copies. 20 kHz is off.");
    p[D::kMix] = ParamSpec::percent("mix", "Mix", "混合", 50).in("Output", "输出").tip("Balance between the original and the copies.");

    addPreset(s, "Classic", "经典", kModulation, {});
    addPreset(s, "Wide pad", "宽阔铺底", kModulation, {{"rate", 0.25}, {"depth", 60}, {"voices", 4}, {"delay", 20}, {"mix", 55}});
    addPreset(s, "String ensemble", "弦乐合奏", kModulation, {{"rate", 0.9}, {"depth", 80}, {"voices", 6}, {"delay", 9}, {"mix", 70}, {"high_cut", 9000}});
    addPreset(s, "Clean guitar", "清音吉他", kModulation, {{"rate", 0.8}, {"depth", 35}, {"voices", 2}, {"delay", 10}, {"mix", 45}});
    addPreset(s, "Vibrato", "揉弦", kModulation, {{"rate", 5}, {"depth", 70}, {"voices", 1}, {"delay", 4}, {"spread", 0}, {"low_cut", 20}, {"high_cut", 20000}, {"mix", 100}});
    addPreset(s, "Toy keyboard", "玩具键盘", kModulation, {{"rate", 3.2}, {"depth", 60}, {"voices", 1}, {"delay", 6}, {"feedback", 35}, {"high_cut", 6000}});
    addPreset(s, "Doubler", "叠音", kModulation, {{"rate", 0.1}, {"depth", 25}, {"voices", 2}, {"delay", 28}, {"mix", 40}, {"low_cut", 150}});
    addDevice<Chorus>(list, std::move(s));
}

}  // namespace bitlody::fx
