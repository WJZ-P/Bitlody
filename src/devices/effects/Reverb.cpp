// "reverb": algorithmic reverb for everything from a small room to an endless pad.
//
//   input -> predelay -> low cut, high cut -> four diffusers in a row -> network of sixteen delay lines
//                                                  |                            |
//                                           early reflections              late reverb
//
// A diffuser delays eight channels by different times and mixes them, so that each one multiplies the
// number of echoes by eight. The network feeds its lines back through a matrix that keeps the energy.
// All losses are in the gains, and every path is attenuated by what the decay asks for the time that
// the path takes. So the decay is right with any size, and exactly endless while frozen.
//
// visuals.values[0] = level of the late reverb, linear
// visuals.values[1] = level of the early reflections, linear
#include "devices/effects/CutFilter.h"
#include "devices/effects/DelayBank.h"
#include "devices/effects/EffectCurves.h"
#include "devices/effects/Registry.h"
#include "devices/effects/Sync.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace bitlody::fx {

namespace {

constexpr int kSteps = 4, kChannels = 8, kLines = 16;
constexpr double kSmallestRoomMs = 20.0, kLargestRoomMs = 200.0;
constexpr double kShortestLine = 0.5, kLongestLine = 1.0;           // of the network, in rooms. The diffusers spread the sound over nearly one room
constexpr std::array<float, kSteps> kEarlyShare = {0.35f, 0.5f, 0.6f, 0.8f};    // of the diffusers: from single echoes to a dense cloud
constexpr double kLongestPredelayMs = 250.0, kMaxSwingMs = 1.5;

// Mixes all channels with each other. With the factor 1 / sqrt(N) behind it, the energy stays the same.
template <std::size_t N>
void hadamard(std::array<float, N>& x) noexcept {
    for (std::size_t half = N / 2; half > 0; half /= 2)
        for (std::size_t i = 0; i < N; i += 2 * half)
            for (std::size_t k = i; k < i + half; ++k) {
                const float a = x[k], b = x[k + half];
                x[k] = a + b;
                x[k + half] = a - b;
            }
}

// Many controls whose values lie side by side, so that a loop over them becomes SIMD code.
template <std::size_t N>
struct Controls {
    std::array<float, N> value{};

    void prepare(double sampleRate) noexcept { for (auto& c : control_) c.prepare(sampleRate, 30.0); }
    void set(std::size_t i, float target, bool jump) noexcept { control_[i].set(target, jump); }
    bool tick() noexcept {                  // returns whether any of them moves
        bool moving = false;
        for (std::size_t i = 0; i < N; ++i) {
            control_[i].tick();
            value[i] = control_[i].value();
            step_[i] = control_[i].step();
            moving = moving || !control_[i].still();
        }
        return moving;
    }
    void next() noexcept { for (std::size_t i = 0; i < N; ++i) value[i] += step_[i]; }

private:
    std::array<Control, N> control_;
    std::array<float, N> step_{};
};

class Reverb final : public AudioEffect {
public:
    enum { kPredelay, kSize, kDecay, kDamping, kLowCut, kHighCut, kModRate, kModDepth, kEarly, kWidth, kFreeze, kMix, kCount };

private:
    // All delays in frames.
    struct Layout {
        int predelay = 0;
        std::array<std::array<int, kChannels>, kSteps> tap{};
        std::array<int, kLines> line{};
        bool operator==(const Layout&) const = default;
    };

    void start() override {
        input_.resize(2, framesFor(kLongestPredelayMs) + 2);
        diffusers_.resize(kSteps * kChannels, framesFor(0.5 * kLargestRoomMs) + 2);
        lines_.resize(kLines, framesFor(kLongestLine * kLargestRoomMs + kMaxSwingMs) + 4);
        for (auto& g : tapGain_) g.prepare(rate());
        lineGain_.prepare(rate());
        linePole_.prepare(rate());
        for (Control* c : {&open_, &early_, &late_, &swing_, &width_, &dry_, &wet_}) c->prepare(rate(), 20.0);
        lowCut_.prepare(rate());
        highCut_.prepare(rate());
        fadeStep_ = static_cast<float>(1.0 / (0.05 * rate()));
    }

    void clear() noexcept override {
        input_.clear();
        diffusers_.clear();
        lines_.clear();
        lowCut_.reset();
        highCut_.reset();
        lfo_.reset();
        damped_.fill(0.0f);
        sway_.fill(0.0f);
        fade_ = 1.0f;
        started_ = false;
    }

    // The gain that belongs to a path of this many frames.
    double lossOver(double frames, double seconds) const noexcept { return std::exp(-6.907755278982137 * frames / (seconds * rate())); }

    // Fixed "random" numbers: they spread the echoes evenly without a pattern that could be heard as a pitch.
    static double scatter(int a, int b) noexcept { return static_cast<double>(hashUnit(static_cast<std::uint64_t>(a), static_cast<std::uint64_t>(b) + 40)); }
    static float flip(int a, int b) noexcept { return scatter(a + 100, b) < 0.5 ? -1.0f : 1.0f; }

    void update(bool jump) noexcept override {
        const double room = kSmallestRoomMs * std::pow(kLargestRoomMs / kSmallestRoomMs, param(kSize) * 0.01) * 0.001 * rate();
        wanted_.predelay = framesFor(param(kPredelay));
        for (int s = 0; s < kSteps; ++s)
            for (int c = 0; c < kChannels; ++c) wanted_.tap[idx(s)][idx(c)] = static_cast<int>(std::lround(std::ldexp(room, -s - 1) * (c + scatter(c, s)) / kChannels));
        for (int i = 0; i < kLines; ++i) wanted_.line[idx(i)] = static_cast<int>(std::lround(room * kShortestLine * std::pow(kLongestLine / kShortestLine, (i + scatter(i, 9)) / kLines)));
        if (jump) now_ = wanted_;

        const bool frozen = on(kFreeze);
        const double decay = param(kDecay), highs = decay * std::pow(10.0, -0.012 * param(kDamping));        // decay time near the top of the spectrum
        for (int s = 0; s < kSteps; ++s)
            for (int c = 0; c < kChannels; ++c) tapGain_[idx(s)].set(idx(c), flip(c, s) * static_cast<float>(lossOver(wanted_.tap[idx(s)][idx(c)], decay) / std::sqrt(8.0)), jump);
        double kept = 0.0;
        for (int i = 0; i < kLines; ++i) {
            // One-pole low-pass (Jot): the right gain at 0 Hz and at half the sample rate.
            const double gain = lossOver(wanted_.line[idx(i)], decay), ratio = lossOver(wanted_.line[idx(i)], highs) / gain, pole = (1.0 - ratio) / (1.0 + ratio);
            lineGain_.set(idx(i), flip(i, 9) * static_cast<float>(frozen ? 1.0 : gain * (1.0 - pole)), jump);
            linePole_.set(idx(i), static_cast<float>(frozen ? 0.0 : pole), jump);
            kept += gain * gain / kLines;
        }
        moving_ = true;

        open_.set(frozen ? 0.0f : 1.0f, jump);
        lowCut_.set(param(kLowCut), jump);
        highCut_.set(param(kHighCut), jump);
        // Left alone, a reverb gets louder in proportion to its decay. This keeps some of that and takes out the rest.
        late_.set(static_cast<float>(kLateLevel * std::pow(1.0 - kept, 0.35)), jump);
        early_.set(static_cast<float>(kEarlyLevel * param(kEarly) * 0.01), jump);
        const double swing = std::min(kMaxSwingMs, 1000.0 * 0.006 / (2.0 * std::numbers::pi * param(kModRate)));      // at most 10 cents each time around
        swing_.set(frozen ? 0.0f : static_cast<float>(param(kModDepth) * 0.01 * swing * 0.001 * rate()), jump);
        width_.set(param(kWidth) * 0.01f, jump);
        dry_.set(dryOf(param(kMix) * 0.01f), jump);
        wet_.set(wetOf(param(kMix) * 0.01f), jump);
        setTail(frozen ? 1.0e6 : param(kPredelay) * 0.001 + decay);
    }

    void tick(int frame) noexcept {
        for (Control* c : {&open_, &early_, &late_, &swing_, &width_, &dry_, &wet_}) c->tick();
        lowCut_.tick();
        highCut_.tick();
        if (moving_) {
            moving_ = false;
            for (auto& g : tapGain_) moving_ = g.tick() || moving_;
            moving_ = lineGain_.tick() || moving_;
            moving_ = linePole_.tick() || moving_;
        }
        if (fade_ >= 1.0f && !(now_ == wanted_)) {      // delays do not glide, that would bend the pitch with every round
            before_ = now_;
            now_ = wanted_;
            fade_ = 0.0f;
        }
        const double cycles = lfo_.at(frame);
        for (int i = 0; i < kLines; ++i) {
            const double at = cycles * (0.7 + 0.6 * scatter(i, 10)) + 0.6180339887 * i;
            const float goal = swing_.goal() * detail::cheapSine(static_cast<float>(2.0 * std::numbers::pi * (at - std::floor(at))));
            if (!started_) sway_[idx(i)] = goal;
            swayStep_[idx(i)] = (goal - sway_[idx(i)]) * (1.0f / kChunk);
        }
        started_ = true;
    }

    template <bool Fading>
    void run(float* left, float* right, int count) noexcept {
        for (int n = 0; n < count; ++n) {
            if constexpr (Fading) fade_ = std::min(1.0f, fade_ + fadeStep_);
            // Reads a line, blending from the old delay to the new one while they change.
            const auto read = [&](const DelayBank& bank, int channel, int now, int before) {
                const float y = bank.at(channel, now);
                if constexpr (Fading) {
                    const float old = bank.at(channel, before);
                    return old + fade_ * (y - old);
                } else {
                    return y;
                }
            };

            input_.write(0, left[n]);
            input_.write(1, right[n]);
            float l = read(input_, 0, now_.predelay, before_.predelay), r = read(input_, 1, now_.predelay, before_.predelay);
            input_.advance();
            lowCut_.process(l, r);
            highCut_.process(l, r);

            const float open = 0.5f * open_.next();
            std::array<float, kChannels> x;
            for (std::size_t c = 0; c < kChannels; c += 2) {
                x[c] = open * l;
                x[c + 1] = open * r;
            }
            float earlyMid = 0.0f, earlySide = 0.0f;
            for (std::size_t s = 0; s < kSteps; ++s) {
                for (std::size_t c = 0; c < kChannels; ++c) {
                    const int channel = static_cast<int>(s * kChannels + c);
                    diffusers_.write(channel, x[c]);
                    x[c] = read(diffusers_, channel, now_.tap[s][c], before_.tap[s][c]);
                }
                tapGain_[s].next();
                for (std::size_t c = 0; c < kChannels; ++c) x[c] *= tapGain_[s].value[c];
                hadamard(x);
                for (std::size_t c = 0; c < kChannels; c += 2) {
                    earlyMid += kEarlyShare[s] * x[c];
                    earlySide += kEarlyShare[s] * x[c + 1];
                }
            }
            diffusers_.advance();

            std::array<float, kLines> z;
            float lateMid = 0.0f, lateSide = 0.0f;
            for (std::size_t i = 0; i < kLines; ++i) sway_[i] += swayStep_[i];
            for (std::size_t i = 0; i < kLines; ++i) {
                const int whole = static_cast<int>(sway_[i] + 1024.0f) - 1024;      // rounds down, faster than std::floor
                const float fraction = sway_[i] - static_cast<float>(whole);
                z[i] = lines_.cubic(static_cast<int>(i), now_.line[i] + whole, fraction);
                if constexpr (Fading) {
                    const float old = lines_.cubic(static_cast<int>(i), before_.line[i] + whole, fraction);
                    z[i] = old + fade_ * (z[i] - old);
                }
            }
            lineGain_.next();
            linePole_.next();
            for (std::size_t i = 0; i < kLines; ++i) damped_[i] = lineGain_.value[i] * z[i] + linePole_.value[i] * damped_[i];
            z = damped_;
            for (std::size_t i = 0; i < kLines; i += 2) {
                lateMid += z[i];
                lateSide += z[i + 1];
            }
            hadamard(z);
            for (std::size_t i = 0; i < kLines; ++i) lines_.write(static_cast<int>(i), 0.25f * z[i] + std::numbers::sqrt2_v<float> * 0.5f * x[i % kChannels]);
            lines_.advance();

            const float late = late_.next(), early = early_.next(), width = width_.next();
            lateMid *= late;
            earlyMid *= early;
            loudestLate_ = std::max(loudestLate_, std::abs(lateMid));
            loudestEarly_ = std::max(loudestEarly_, std::abs(earlyMid));
            const float mid = lateMid + earlyMid, side = width * (late * lateSide + early * earlySide), dry = dry_.next(), wet = wet_.next();
            left[n] = dry * left[n] + wet * (mid + side);
            right[n] = dry * right[n] + wet * (mid - side);
        }
    }

    void render(const ProcessInfo& info, float* left, float* right) noexcept override {
        lfo_.advance(info, 0.0, 0.0, param(kModRate));
        loudestLate_ = loudestEarly_ = 0.0f;
        inChunks(info.frames, [&](int frame) { tick(frame); },
            [&](int from, int count) {
                if (fade_ < 1.0f) run<true>(left + from, right + from, count);
                else run<false>(left + from, right + from, count);
            });
        show(0, loudestLate_);
        show(1, loudestEarly_);
    }

    static std::size_t idx(int i) noexcept { return static_cast<std::size_t>(i); }

    static constexpr double kLateLevel = 1.0, kEarlyLevel = 0.7;

    DelayBank input_, diffusers_, lines_;
    CutFilter<Cut::lows, 2> lowCut_;
    CutFilter<Cut::highs, 2> highCut_;
    Layout now_, before_, wanted_;
    float fade_ = 1.0f, fadeStep_ = 0.0f;                   // from before_ to now_
    std::array<Controls<kChannels>, kSteps> tapGain_;
    Controls<kLines> lineGain_, linePole_;
    std::array<float, kLines> damped_{}, sway_{}, swayStep_{};     // state of the damping, modulation of the lines in frames
    Control open_, early_, late_, swing_, width_, dry_, wet_;
    LfoPhase lfo_;
    float loudestLate_ = 0.0f, loudestEarly_ = 0.0f;
    bool moving_ = true, started_ = false;
};

}  // namespace

void addReverb(std::vector<DeviceSpec>& list) {
    DeviceSpec s = makeSpec(DeviceKind::audioEffect, kDelayAndReverb, "reverb", "waves", "Reverb", "混响",
        "Puts a sound into a space: small rooms, halls, or pads that never end. Use a short one to glue drums, a hall on vocals and leads, and freeze to hold a chord. "
        "Best on a send track with 100 % mix when several tracks share the space.");
    using D = Reverb;
    Params p(s, D::kCount);
    p[D::kPredelay] = ParamSpec::linear("predelay", "Predelay", "预延迟", 0, kLongestPredelayMs, 12, "ms").in("Space", "空间").tip("Time before the reverb starts. Longer keeps the original clear and in front.");
    p[D::kSize] = ParamSpec::percent("size", "Size", "大小", 50).in("Space", "空间").tip("Size of the room: small is dense and close, large builds up slowly.");
    p[D::kDecay] = ParamSpec::linear("decay", "Decay", "衰减", 0.1, 60, 2, "s").in("Space", "空间").tip("Time until the reverb has faded by 60 dB.");
    p[D::kDecay].curve = ParamSpec::Curve::log;
    p[D::kDamping] = ParamSpec::percent("damping", "Damping", "阻尼", 45).in("Tone", "音色").tip("The highs fade faster, as in rooms with curtains and people. 0 % is hard tiles.");
    p[D::kLowCut] = ParamSpec::freq("low_cut", "Low cut", "低切", 20, 1000, 120).in("Tone", "音色").tip("Keeps the bass out of the reverb, against mud. 20 Hz is off.");
    p[D::kHighCut] = ParamSpec::freq("high_cut", "High cut", "高切", 1000, 20000, 11000).in("Tone", "音色").tip("Makes the whole reverb darker. 20 kHz is off.");
    p[D::kModRate] = ParamSpec::freq("mod_rate", "Mod rate", "调制速率", 0.05, 5, 0.6).in("Motion", "运动").tip("Speed at which the echoes drift.");
    p[D::kModDepth] = ParamSpec::percent("mod_depth", "Mod depth", "调制深度", 35).in("Motion", "运动").tip("Drift inside the reverb: a little removes ringing, a lot sounds like a choir.");
    p[D::kEarly] = ParamSpec::percent("early", "Early", "早期反射", 50).in("Space", "空间").tip("Level of the first reflections, which tell how close the walls are.");
    p[D::kWidth] = ParamSpec::percent("width", "Width", "宽度", 100).in("Output", "输出").tip("0 % is mono.");
    p[D::kFreeze] = ParamSpec::toggle("freeze", "Freeze", "冻结", false).in("Motion", "运动").tip("Holds what is in the reverb for ever and lets nothing new in.");
    p[D::kMix] = ParamSpec::percent("mix", "Mix", "混合", 25).in("Output", "输出").tip("Up to 50 % reverb is added to the full original, above that the original fades out. Use 100 % on send tracks.");

    addPreset(s, "Hall", "大厅", kDelayAndReverb, {});
    addPreset(s, "Small room", "小房间", kDelayAndReverb, {{"size", 8}, {"decay", 0.4}, {"predelay", 0}, {"damping", 40}, {"early", 80}, {"mod_depth", 15}, {"mix", 22}});
    addPreset(s, "Drum room", "鼓房", kDelayAndReverb, {{"size", 22}, {"decay", 0.7}, {"predelay", 2}, {"damping", 30}, {"early", 90}, {"low_cut", 180}, {"mod_depth", 20}, {"mix", 24}});
    addPreset(s, "Plate", "板式", kDelayAndReverb, {{"size", 28}, {"decay", 1.8}, {"predelay", 0}, {"damping", 12}, {"early", 20}, {"low_cut", 250}, {"high_cut", 16000}, {"mod_rate", 1.1}, {"mod_depth", 45}});
    addPreset(s, "Vocal hall", "人声大厅", kDelayAndReverb, {{"size", 55}, {"decay", 2.4}, {"predelay", 45}, {"damping", 50}, {"low_cut", 220}, {"high_cut", 9000}, {"mix", 22}});
    addPreset(s, "Cathedral", "大教堂", kDelayAndReverb, {{"size", 90}, {"decay", 6.5}, {"predelay", 30}, {"damping", 55}, {"early", 30}, {"mix", 32}});
    addPreset(s, "8-bit cave", "8 比特洞穴", kDelayAndReverb, {{"size", 35}, {"decay", 1.5}, {"predelay", 8}, {"damping", 25}, {"high_cut", 5000}, {"width", 60}, {"mod_depth", 10}, {"mix", 28}});
    addPreset(s, "Dream wash", "梦幻弥漫", kDelayAndReverb, {{"size", 80}, {"decay", 12}, {"predelay", 20}, {"damping", 40}, {"early", 10}, {"low_cut", 250}, {"mod_rate", 0.4}, {"mod_depth", 80}, {"mix", 42}});
    addPreset(s, "Infinite pad", "无尽铺底", kDelayAndReverb, {{"size", 100}, {"decay", 60}, {"predelay", 0}, {"damping", 18}, {"early", 0}, {"low_cut", 300}, {"high_cut", 8000}, {"mod_rate", 0.3}, {"mod_depth", 90}, {"mix", 55}});
    addPreset(s, "Send: hall", "发送：大厅", kDelayAndReverb, {{"mix", 100}, {"decay", 2.2}});
    addDevice<Reverb>(list, std::move(s));
}

}  // namespace bitlody::fx
