// "lofi": worn tapes and dusty records. Speed variations (wow and flutter), saturation, a narrower
// frequency range, hiss, crackle and drop-outs; "age" adds some of everything.
//
// The playback head sits kHeadMs behind the input so that it can run ahead as well as fall behind; the
// dry signal is delayed by the same time. Noise stops shortly after both the song and the input have
// stopped. All random numbers start from the same seed after a reset, so that renders are repeatable.
//
// visuals.values[0] = speed deviation now, percent
// visuals.values[1] = 1 for the block in which a crackle starts
#include "devices/effects/CutFilter.h"
#include "devices/effects/EffectCurves.h"
#include "devices/effects/Registry.h"
#include "dsp/DelayLine.h"
#include "dsp/Filters.h"
#include "dsp/Oscillator.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace bitlody::fx {

namespace {

constexpr double kHeadMs = 6.0;
constexpr double kWowMs = 4.4, kFlutterMs = 0.24;       // largest distances from there, together less than kHeadMs
constexpr double kQuietSeconds = 1.0;                   // noise goes on this long after the last sound

class LoFi final : public AudioEffect {
public:
    enum { kAge, kWow, kFlutter, kDrive, kLowCut, kHighCut, kNoise, kCrackle, kMix, kOutput, kCount };

private:
    void start() override {
        head_ = framesFor(kHeadMs);
        for (auto& c : channels_) c.line.resize(2 * head_ + 8);
        for (Control* c : {&wow_, &flutter_, &driveGain_, &driveLevel_, &driveAmount_, &width_, &hiss_, &mix_, &output_}) c->prepare(rate(), 30.0);
        lowCut_.prepare(rate());
        highCut_.prepare(rate());
        dip_.prepare(rate(), 12.0);
        awake_.prepare(rate(), 250.0);
        hissHigh_ = coefficient(1000.0 / (2.0 * std::numbers::pi * 7000.0));
        hissLow_ = coefficient(1000.0 / (2.0 * std::numbers::pi * 350.0));
        rumble_ = coefficient(1000.0 / (2.0 * std::numbers::pi * 45.0));
        setLatency(head_);
    }

    void clear() noexcept override {
        for (auto& c : channels_) {
            c.line.clear();
            c.click.reset();
            c.bright = c.dark = c.rumble = 0.0f;
        }
        lowCut_.reset();
        highCut_.reset();
        random_ = dsp::Random(0xCA55E77Eu);
        time_ = 0.0;
        position_ = goal_ = static_cast<float>(head_);
        step_ = 0.0f;
        dip_.set(1.0f, true);
        awake_.set(1.0f, true);
        quietChunks_ = dipChunks_ = 0;
        clickAt_ = -1;
        started_ = false;
    }

    void update(bool jump) noexcept override {
        const float age = param(kAge) * 0.01f;
        const auto withAge = [&](int index, float share) { return std::min(1.0f, param(index) * 0.01f + share * age); };
        wow_.set(static_cast<float>(withAge(kWow, 0.35f) * kWowMs * 0.001 * rate()), jump);
        flutter_.set(static_cast<float>(withAge(kFlutter, 0.35f) * kFlutterMs * 0.001 * rate()), jump);
        const SaturatorCurve drive = saturatorCurve(SaturatorType::tape, 20.0 * static_cast<double>(withAge(kDrive, 0.4f)));
        driveGain_.set(drive.gain, jump);
        driveLevel_.set(drive.level, jump);
        driveAmount_.set(drive.amount, jump);
        lowCut_.set(param(kLowCut) * std::exp2(2.5f * age), jump);
        highCut_.set(param(kHighCut) * std::exp2(-2.2f * age), jump);
        width_.set(1.0f - 0.6f * age, jump);
        const float noise = withAge(kNoise, 0.3f);
        hiss_.set(0.12f * noise * noise, jump);
        crackle_ = withAge(kCrackle, 0.4f);
        age_ = age;
        mix_.set(param(kMix) * 0.01f, jump);
        output_.set(toGain(param(kOutput)), jump);
        setTail(noise > 0.0f || crackle_ > 0.0f ? kQuietSeconds + 1.0 : 0.001 * kHeadMs);
    }

    // Where the head is, relative to its place of rest.
    float wobble() const noexcept {
        const auto wave = [&](double hz, double phase) { return static_cast<float>(std::sin(2.0 * std::numbers::pi * (time_ * hz + phase))); };
        const float wow = 0.72f * wave(0.55, 0.0) + 0.28f * wave(0.23, 0.3);                                        // 33 1/3 turns per minute, and a warped edge
        const float flutter = (0.6f * wave(6.3, 0.1) + 0.4f * wave(9.7, 0.6)) * (0.65f + 0.35f * wave(0.31, 0.2));   // capstan and pinch roller
        return wow_.goal() * wow + flutter_.goal() * flutter;
    }

    void tick(bool playing) noexcept {
        for (Control* c : {&wow_, &flutter_, &driveGain_, &driveLevel_, &driveAmount_, &width_, &hiss_, &mix_, &output_, &dip_, &awake_}) c->tick();
        lowCut_.tick();
        highCut_.tick();
        position_ = goal_;
        goal_ = static_cast<float>(head_) + wobble();
        if (!started_) position_ = goal_;
        started_ = true;
        step_ = (goal_ - position_) * (1.0f / kChunk);
        const double chunkSeconds = kChunk / rate();
        time_ += chunkSeconds;

        quietChunks_ = playing || loud_ ? 0 : quietChunks_ + 1;
        loud_ = false;
        awake_.set(quietChunks_ * chunkSeconds < kQuietSeconds ? 1.0f : 0.0f, false);

        // Drop-outs: the tape loses contact for a moment.
        if (dipChunks_ > 0) --dipChunks_;
        else if (dip_.target() < 1.0f) dip_.set(1.0f, false);
        if (age_ > 0.05f && dipChunks_ == 0 && random_.unit() < age_ * age_ * 0.6f * static_cast<float>(chunkSeconds)) {
            dip_.set(1.0f - (0.25f + 0.55f * random_.unit()) * age_, false);
            dipChunks_ = static_cast<int>((0.03 + 0.1 * static_cast<double>(random_.unit())) / chunkSeconds);
        }
        // Dust: at most one speck per chunk, somewhere inside it.
        clickAt_ = -1;
        if (crackle_ > 0.0f && random_.unit() < (0.5f + 32.0f * crackle_ * crackle_) * static_cast<float>(chunkSeconds)) {
            clickAt_ = static_cast<int>(random_.unit() * kChunk);
            const float big = random_.unit();
            clickLevel_ = (big > 0.96f ? 1.6f : 0.08f + 0.5f * big * big * big) * crackle_ * (random_.unit() < 0.5f ? -1.0f : 1.0f);
            clickPan_ = random_.unit();
            const double hz = big > 0.96f ? 500.0 : 1200.0 + 4200.0 * static_cast<double>(random_.unit());
            for (auto& c : channels_) c.click.set(hz, 1.1, rate());
        }
        chunkFrame_ = 0;
    }

    void render(const ProcessInfo& info, float* left, float* right) noexcept override {
        const std::array<float*, 2> io = {left, right};
        bool clicked = false;
        inChunks(info.frames, [&](int) { tick(info.playing); },
            [&](int from, int count) {
                for (int i = from; i < from + count; ++i, ++chunkFrame_) {
                    position_ += step_;
                    const float gain = driveGain_.next(), level = driveLevel_.next(), amount = driveAmount_.next();
                    const float width = width_.next(), awake = awake_.next(), hiss = hiss_.next() * awake, dip = dip_.next();
                    std::array<float, 2> wet, dry;
                    for (std::size_t c = 0; c < 2; ++c) {
                        Channel& ch = channels_[c];
                        const float x = io[c][i];
                        loud_ = loud_ || std::abs(x) > 1.0e-3f;
                        ch.line.push(x);
                        dry[c] = ch.line.at(head_ + 1);
                        float y = ch.line.read(position_ + 1.0f);
                        y += amount * (detail::rationalTanh(y * gain) * level - y);
                        wet[c] = y * dip;
                    }
                    const float middle = 0.5f * (wet[0] + wet[1]), side = 0.5f * (wet[0] - wet[1]) * width;
                    if (width != 1.0f) wet = {middle + side, middle - side};
                    for (std::size_t c = 0; c < 2; ++c) {
                        Channel& ch = channels_[c];
                        if (hiss > 0.0f) {
                            const float white = random_.bipolar();
                            ch.bright += (white - ch.bright) * hissHigh_;
                            ch.dark += (ch.bright - ch.dark) * hissLow_;
                            ch.rumble += (white - ch.rumble) * rumble_;
                            wet[c] += hiss * (ch.bright - ch.dark + 5.0f * ch.rumble);
                        }
                        if (crackle_ > 0.0f) {
                            const bool now = chunkFrame_ == clickAt_;
                            clicked = clicked || now;
                            wet[c] += awake * ch.click.process(now ? 6.0f * clickLevel_ * (c == 0 ? 1.0f - 0.6f * clickPan_ : 0.4f + 0.6f * clickPan_) : 0.0f).band;
                        }
                    }
                    lowCut_.process(wet[0], wet[1]);
                    highCut_.process(wet[0], wet[1]);
                    const float mix = mix_.next(), output = output_.next();
                    for (std::size_t c = 0; c < 2; ++c) io[c][i] = output * (dry[c] + mix * (wet[c] - dry[c]));
                }
            });
        show(0, -100.0f * step_);
        show(1, clicked ? 1.0f : 0.0f);
    }

    struct Channel {
        dsp::DelayLine line;
        dsp::Svf click;
        float bright = 0.0f, dark = 0.0f, rumble = 0.0f;
    };
    std::array<Channel, 2> channels_;
    Control wow_, flutter_, driveGain_, driveLevel_, driveAmount_, width_, hiss_, mix_, output_, dip_, awake_;
    CutFilter<Cut::lows, 2> lowCut_;
    CutFilter<Cut::highs, 2> highCut_;
    dsp::Random random_{0xCA55E77Eu};
    double time_ = 0.0;
    int head_ = 0;
    float position_ = 0.0f, step_ = 0.0f, goal_ = 0.0f;     // of the head, frames behind the input
    float crackle_ = 0.0f, age_ = 0.0f;
    float hissHigh_ = 0.0f, hissLow_ = 0.0f, rumble_ = 0.0f;
    float clickLevel_ = 0.0f, clickPan_ = 0.0f;
    int clickAt_ = -1, chunkFrame_ = 0, dipChunks_ = 0, quietChunks_ = 0;
    bool loud_ = false, started_ = false;
};

}  // namespace

void addLoFi(std::vector<DeviceSpec>& list) {
    DeviceSpec s = makeSpec(DeviceKind::audioEffect, kDistortion, "lofi", "cassette-tape", "Lo-fi", "低保真",
        "Turns clean sounds into memories: wobbling tapes, dusty records, old radios. One knob (age) does it all; the others set the details. "
        "Good on pianos, chords, vocals and whole beats.");
    using D = LoFi;
    Params p(s, D::kCount);
    p[D::kAge] = ParamSpec::percent("age", "Age", "年代", 0).in("Character", "特征").tip("Adds a little of everything: wobble, dullness, noise, crackle and drop-outs.");
    p[D::kWow] = ParamSpec::percent("wow", "Wow", "慢抖", 0).in("Speed", "转速").tip("Slow drifting of the pitch, like a warped record.");
    p[D::kFlutter] = ParamSpec::percent("flutter", "Flutter", "快抖", 0).in("Speed", "转速").tip("Fast trembling of the pitch, like a worn tape machine.");
    p[D::kDrive] = ParamSpec::percent("drive", "Drive", "驱动", 0).in("Character", "特征").tip("Tape saturation.");
    p[D::kLowCut] = ParamSpec::freq("low_cut", "Low cut", "低切", 20, 1000, 20).in("Range", "频段").tip("Removes the lows, like small speakers. 20 Hz is off.");
    p[D::kHighCut] = ParamSpec::freq("high_cut", "High cut", "高切", 800, 20000, 20000).in("Range", "频段").tip("Removes the highs, like old tapes. 20 kHz is off.");
    p[D::kNoise] = ParamSpec::percent("noise", "Noise", "底噪", 0).in("Dust", "灰尘").tip("Hiss and rumble. It pauses when the song is stopped and nothing plays.");
    p[D::kCrackle] = ParamSpec::percent("crackle", "Crackle", "爆豆", 0).in("Dust", "灰尘").tip("Dust and scratches of a record.");
    p[D::kMix] = ParamSpec::percent("mix", "Mix", "混合", 100).in("Output", "输出").tip("Balance between the clean and the worn sound.");
    p[D::kOutput] = ParamSpec::db("output", "Output", "输出", -24, 12, 0).in("Output", "输出").tip("Level after everything.");

    addPreset(s, "Old cassette", "旧磁带", kDistortion, {{"wow", 25}, {"flutter", 35}, {"drive", 30}, {"high_cut", 9000}, {"low_cut", 50}, {"noise", 30}});
    addPreset(s, "Dusty vinyl", "落灰唱片", kDistortion, {{"wow", 18}, {"flutter", 5}, {"crackle", 45}, {"noise", 22}, {"high_cut", 13000}, {"low_cut", 35}});
    addPreset(s, "Lo-fi beats", "低保真节拍", kDistortion, {{"age", 45}, {"wow", 15}, {"crackle", 15}});
    addPreset(s, "Seasick", "晕船", kDistortion, {{"wow", 85}, {"flutter", 20}, {"high_cut", 7000}});
    addPreset(s, "Radio play", "广播剧", kDistortion, {{"low_cut", 350}, {"high_cut", 3500}, {"drive", 45}, {"noise", 35}, {"flutter", 10}});
    addPreset(s, "Attic find", "阁楼旧物", kDistortion, {{"age", 100}});
    addPreset(s, "Just wobble", "只要晃动", kDistortion, {{"wow", 35}, {"flutter", 25}});
    addPreset(s, "Off", "关闭", kDistortion, {});
    addDevice<LoFi>(list, std::move(s));
}

}  // namespace bitlody::fx
