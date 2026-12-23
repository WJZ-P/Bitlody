// "filter": resonant filter that an LFO and the level of the input can move. Two trapezoidal state
// variable filters in series; their response is filterResponseDb() in EffectCurves.h.
//
// visuals.values[0] and [1] = cutoff of the left and right channel now, Hz
// visuals.values[2] = LFO of the left channel, -1..1
// visuals.values[3] = envelope of the input, 0..1
#include "devices/effects/Oversampler.h"
#include "devices/effects/Registry.h"
#include "devices/effects/Sync.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace bitlody::fx {

namespace {

class Filter final : public AudioEffect {
public:
    enum { kMode, kSlope, kCutoff, kResonance, kDrive, kRate, kSync, kShape, kLfoDepth, kPhase, kEnvelope, kAttack, kRelease, kMix, kOutput, kCount };

private:
    void start() override {
        for (Control* c : {&octave_, &damping1_, &damping2_, &heat_, &steep_, &direct_, &band_, &low_, &lfoDepth_, &phase_, &envelopeDepth_, &mix_, &output_, &driveGain_, &driveLevel_, &driveAmount_})
            c->prepare(rate(), 15.0);
        for (auto& c : channels_) c.cutoff.prepare(rate(), 2.0);
        setLatency(CleanCurve::kLatency);
    }

    void clear() noexcept override {
        for (auto& c : channels_) {
            c.curve.reset();
            c.delay.reset();
            c.section = {};
        }
        clock_.reset();
        lfo_.reset();
        envelope_ = 0.0f;
        driving_ = started_ = false;
    }

    void update(bool jump) noexcept override {
        const auto mode = static_cast<FilterMode>(whole(kMode));
        const bool steep = on(kSlope), flank = mode == FilterMode::lowpass || mode == FilterMode::highpass;
        const double q = filterQ(param(kResonance));
        octave_.set(std::log2(param(kCutoff)), jump);
        // The same sections as in filterResponseDb().
        damping1_.set(static_cast<float>(1.0 / (steep && flank ? q * 1.8477590650225735 : q)), jump);
        damping2_.set(static_cast<float>(1.0 / (flank ? 0.5411961001461970 : q)), jump);
        heat_.set(param(kResonance) * param(kResonance) * 2.5e-5f, jump);
        steep_.set(steep ? 1.0f : 0.0f, jump);
        // Output = direct * input + band * bandpass + low * lowpass
        direct_.set(mode == FilterMode::highpass || mode == FilterMode::notch ? 1.0f : 0.0f, jump);
        band_.set(mode == FilterMode::bandpass ? 1.0f : mode == FilterMode::lowpass ? 0.0f : -1.0f, jump);
        low_.set(mode == FilterMode::lowpass ? 1.0f : mode == FilterMode::highpass ? -1.0f : 0.0f, jump);
        lfoDepth_.set(param(kLfoDepth) / 12.0f, jump);
        phase_.set(param(kPhase) / 360.0f, jump);
        envelopeDepth_.set(param(kEnvelope) / 12.0f, jump);
        attack_ = coefficient(param(kAttack));
        release_ = coefficient(param(kRelease));
        mix_.set(param(kMix) * 0.01f, jump);
        output_.set(toGain(param(kOutput)), jump);
        const SaturatorCurve drive = saturatorCurve(SaturatorType::tape, param(kDrive));
        driveGain_.set(drive.gain, jump);
        driveLevel_.set(drive.level, jump);
        driveAmount_.set(drive.amount, jump);
    }

    struct Section {
        float s1 = 0.0f, s2 = 0.0f;
    };
    struct Channel {
        CleanCurve curve;
        FixedDelay<CleanCurve::kLatency> delay;
        std::array<Section, 2> section;
        Control cutoff;                     // octaves
        float g = 0.0f, step = 0.0f, goal = 0.0f;
    };
    struct Settings {
        float damping, heat, direct, band, low;
    };

    static float pass(Section& s, float x, float g, const Settings& c) noexcept {
        // A loud resonance is damped more, like in an analog filter that saturates.
        const float k = c.damping + c.heat * s.s1 * s.s1;
        const float a1 = 1.0f / (1.0f + g * (g + k)), a2 = g * a1, a3 = g * a2;
        const float v3 = x - s.s2, v1 = a1 * s.s1 + a2 * v3, v2 = s.s2 + a2 * s.s1 + a3 * v3;
        s.s1 = 2.0f * v1 - s.s1;
        s.s2 = 2.0f * v2 - s.s2;
        return c.direct * x + c.band * k * v1 + c.low * v2;
    }

    void tick(int frame) noexcept {
        for (Control* c : {&octave_, &damping1_, &damping2_, &heat_, &steep_, &direct_, &band_, &low_, &lfoDepth_, &phase_, &envelopeDepth_, &mix_, &output_, &driveGain_, &driveLevel_, &driveAmount_}) c->tick();
        const auto shape = static_cast<LfoShape>(whole(kShape));
        const float highest = static_cast<float>(std::log2(0.49 * rate()));
        for (std::size_t c = 0; c < 2; ++c) {
            Channel& channel = channels_[c];
            const float lfo = lfoAt(shape, lfo_.at(frame) + static_cast<double>(phase_.goal()) * static_cast<double>(c));
            const float octave = octave_.goal() + lfoDepth_.goal() * lfo + envelopeDepth_.goal() * std::sqrt(envelope_);
            channel.cutoff.set(std::clamp(octave, 4.0f, highest), !started_);
            channel.cutoff.tick();
            const auto tangent = [&] { return static_cast<float>(std::tan(std::numbers::pi * std::exp2(static_cast<double>(channel.cutoff.goal())) / rate())); };
            channel.g = started_ ? channel.goal : tangent();
            channel.goal = tangent();
            channel.step = (channel.goal - channel.g) * (1.0f / kChunk);
            if (c == 0) lfoNow_ = lfo;
        }
        started_ = true;
        const bool driving = driveAmount_.value() > 0.0f || driveAmount_.goal() > 0.0f;
        if (driving && !driving_)
            for (auto& c : channels_) c.curve.reset();      // what it remembers is old
        driving_ = driving;
    }

    void render(const ProcessInfo& info, float* left, float* right) noexcept override {
        lfo_.advance(info, clock_.advance(info), kFreeRateChoice.beats(whole(kSync)), param(kRate));
        inChunks(info.frames, [&](int frame) { tick(frame); },
            [&](int from, int count) {
                const std::array<float*, 2> io = {left + from, right + from};
                for (int i = 0; i < count; ++i) {
                    const float x = std::max(std::abs(io[0][i]), std::abs(io[1][i]));
                    envelope_ += (std::min(x, 1.0f) - envelope_) * (x > envelope_ ? attack_ : release_);
                }
                std::array<std::array<float, kChunk>, 2> dry, wet;
                for (std::size_t c = 0; c < 2; ++c) {
                    channels_[c].delay.process(io[c], count, dry[c].data());
                    wet[c] = dry[c];
                    if (driving_) {
                        const SaturatorCurve now{SaturatorType::tape, driveGain_.value(), driveLevel_.value(), driveAmount_.value()};
                        const float gainStep = driveGain_.step() * 0.25f, levelStep = driveLevel_.step() * 0.25f, amountStep = driveAmount_.step() * 0.25f;
                        std::array<float, kChunk> change;
                        channels_[c].curve.process(io[c], count, change.data(), [=](float x, int k) {
                            const float t = static_cast<float>(k);
                            return x + (now.amount + amountStep * t) * (saturatorShape(SaturatorType::tape, x * (now.gain + gainStep * t)) * (now.level + levelStep * t) - x);
                        });
                        for (std::size_t i = 0; i < static_cast<std::size_t>(count); ++i) wet[c][i] += change[i];
                    }
                }
                for (int i = 0; i < count; ++i) {
                    Settings first{damping1_.next(), heat_.next(), direct_.next(), band_.next(), low_.next()}, second = first;
                    second.damping = damping2_.next();
                    driveGain_.next();
                    driveLevel_.next();
                    driveAmount_.next();
                    const float steep = steep_.next(), mix = mix_.next(), output = output_.next();
                    for (std::size_t c = 0; c < 2; ++c) {
                        Channel& channel = channels_[c];
                        channel.g += channel.step;
                        const float one = pass(channel.section[0], wet[c][static_cast<std::size_t>(i)], channel.g, first);
                        const float two = pass(channel.section[1], one, channel.g, second);
                        const float x = dry[c][static_cast<std::size_t>(i)];
                        io[c][i] = output * (x + mix * (one + steep * (two - one) - x));
                    }
                }
            });
        for (std::size_t c = 0; c < 2; ++c) show(c, std::exp2(channels_[c].cutoff.goal()));
        show(2, lfoNow_);
        show(3, envelope_);
    }

    std::array<Channel, 2> channels_;
    Control octave_, damping1_, damping2_, heat_, steep_, direct_, band_, low_, lfoDepth_, phase_, envelopeDepth_, mix_, output_;
    Control driveGain_, driveLevel_, driveAmount_;
    BeatClock clock_;
    LfoPhase lfo_;
    float attack_ = 1.0f, release_ = 1.0f, envelope_ = 0.0f, lfoNow_ = 0.0f;
    bool driving_ = false, started_ = false;
};

}  // namespace

void addFilter(std::vector<DeviceSpec>& list) {
    DeviceSpec s = makeSpec(DeviceKind::audioEffect, kEqAndFilter, "filter", "funnel", "Filter", "滤波器",
        "A resonant filter that can move by itself: with an LFO, in time with the song, or with the loudness of the sound (auto-wah). Use it for sweeps, build-ups, "
        "wobbles and for taking the highs or lows out of a sound.");
    using D = Filter;
    Params p(s, D::kCount);
    p[D::kMode] = ParamSpec::choice("mode", "Mode", "模式", {"low-pass", "high-pass", "band-pass", "notch"}, 0, {"低通", "高通", "带通", "陷波"}).in("Filter", "滤波").tip("What the filter keeps: lows, highs, a band around the cutoff, or everything but that band.");
    p[D::kSlope] = ParamSpec::choice("slope", "Slope", "斜率", {"12 dB", "24 dB"}, 1).in("Filter", "滤波").tip("Steepness per octave.");
    p[D::kCutoff] = ParamSpec::freq("cutoff", "Cutoff", "截止", 20, 20000, 2000).in("Filter", "滤波").tip("Frequency at which the filter begins to work.");
    p[D::kResonance] = ParamSpec::percent("resonance", "Resonance", "共振", 15).in("Filter", "滤波").tip("Emphasises the cutoff frequency; near 100 % it almost whistles.");
    p[D::kDrive] = ParamSpec::db("drive", "Drive", "驱动", 0, 36, 0).in("Filter", "滤波").tip("Saturates the signal before the filter. 0 dB is clean.");
    p[D::kRate] = ParamSpec::freq("rate", "Rate", "速率", 0.02, 30, 1).in("LFO", "低频振荡").tip("Speed of the LFO when it is not synced.");
    p[D::kSync] = kFreeRateChoice.param("sync", "Sync", "同步", "free").in("LFO", "低频振荡").tip("Locks one cycle of the LFO to a note length of the song. Free uses the rate.");
    p[D::kShape] = lfoShapeParam("shape", 0).in("LFO", "低频振荡").tip("Path of the LFO.");
    p[D::kLfoDepth] = ParamSpec::linear("lfo_depth", "Depth", "深度", 0, 48, 0, "st").in("LFO", "低频振荡").tip("How far the LFO moves the cutoff up and down, in semitones.");
    p[D::kPhase] = ParamSpec::linear("phase", "Phase", "相位", 0, 180, 0, "°").in("LFO", "低频振荡").tip("Shift of the LFO between left and right.");
    p[D::kEnvelope] = ParamSpec::linear("envelope", "Envelope", "包络", -60, 60, 0, "st").in("Envelope", "包络").tip("How far a full-scale input moves the cutoff, in semitones. Negative closes the filter on loud sounds.");
    p[D::kAttack] = ParamSpec::time("attack", "Attack", "启动", 0.1, 300, 5).in("Envelope", "包络").tip("How quickly the envelope follows a louder sound.");
    p[D::kRelease] = ParamSpec::time("release", "Release", "释放", 5, 3000, 150).in("Envelope", "包络").tip("How quickly the envelope falls back.");
    p[D::kMix] = ParamSpec::percent("mix", "Mix", "混合", 100).in("Output", "输出").tip("Balance between the original and the filtered sound.");
    p[D::kOutput] = ParamSpec::db("output", "Output", "输出", -24, 24, 0).in("Output", "输出").tip("Level after the filter.");

    addPreset(s, "Low-pass", "低通", kEqAndFilter, {});
    addPreset(s, "High-pass sweep", "高通扫频", kEqAndFilter, {{"mode", 1}, {"cutoff", 300}, {"resonance", 25}});
    addPreset(s, "Auto-wah", "自动哇音", kEqAndFilter, {{"mode", 2}, {"slope", 0}, {"cutoff", 350}, {"resonance", 45}, {"envelope", 42}, {"attack", 8}, {"release", 180}, {"output", 6}});
    addPreset(s, "Eighth wobble", "八分摇摆", kEqAndFilter, {{"cutoff", 500}, {"resonance", 50}, {"drive", 9}, {"sync", kFreeRateChoice.at("1/8")}, {"lfo_depth", 26}});
    addPreset(s, "Acid", "酸性", kEqAndFilter, {{"cutoff", 420}, {"resonance", 78}, {"drive", 14}, {"envelope", 38}, {"attack", 1}, {"release", 130}, {"output", -3}});
    addPreset(s, "Slow opening", "缓慢打开", kEqAndFilter, {{"cutoff", 900}, {"resonance", 20}, {"sync", kFreeRateChoice.at("8/1")}, {"shape", 2}, {"lfo_depth", 36}});
    addPreset(s, "Random steps", "随机步进", kEqAndFilter, {{"cutoff", 900}, {"resonance", 60}, {"sync", kFreeRateChoice.at("1/16")}, {"shape", 5}, {"lfo_depth", 24}});
    addPreset(s, "Wide notch", "宽幅陷波", kEqAndFilter, {{"mode", 3}, {"slope", 0}, {"cutoff", 900}, {"resonance", 5}, {"rate", 0.2}, {"lfo_depth", 18}, {"phase", 120}});
    addDevice<Filter>(list, std::move(s));
}

}  // namespace bitlody::fx
