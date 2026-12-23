// "crusher": the sound of old converters. The input is sampled at a low rate, rounded to a few levels
// and played back the way the hardware did it. Steps are band-limited (polyBLEP) at their exact
// position between two frames, so a low rate sounds like a low rate and not like a badly timed one.
//
// visuals.values[0] = sample rate now, Hz
// visuals.values[1] = resolution now, bits
#include "devices/effects/CutFilter.h"
#include "devices/effects/Registry.h"
#include "dsp/Oscillator.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace bitlody::fx {

namespace {

enum class Converter { linear, companded, delta, oneBit };
enum class Playback { hold, line, smooth };

class Crusher final : public AudioEffect {
public:
    enum { kConverter, kBits, kRate, kJitter, kPlayback, kDrive, kTone, kMix, kOutput, kCount };
    static constexpr double kFullRate = 48000.0, kFullBits = 16.0;      // the highest settings mean "off"
    static constexpr float kDeltaBits = 7.0f;   // steps any finer could not follow the sound

private:
    static constexpr int kLatencyFrames = 1;    // band-limiting a step also changes the frame before it

    void start() override {
        for (Control* c : {&bits_, &octave_, &jitter_, &drive_, &mix_, &output_}) c->prepare(rate(), 12.0);
        tone_.prepare(rate());
        follow_ = 1.0f - coefficient(25.0);
        setLatency(kLatencyFrames);
    }

    void clear() noexcept override {
        for (auto& c : channels_) c = {};
        tone_.reset();
        phase_ = 0.0;
        speed_ = 1.0f;
        random_ = dsp::Random(0x51DEu);
    }

    void update(bool jump) noexcept override {
        converter_ = static_cast<Converter>(whole(kConverter));
        playback_ = static_cast<Playback>(whole(kPlayback));
        bits_.set(param(kBits), jump);
        octave_.set(std::log2(param(kRate)), jump);
        jitter_.set(param(kJitter) * 0.01f, jump);
        drive_.set(toGain(param(kDrive)), jump);
        tone_.set(param(kTone), jump);
        mix_.set(param(kMix) * 0.01f, jump);
        output_.set(toGain(param(kOutput)), jump);
    }

    struct Channel {
        float before = 0.0f;                    // previous input
        std::array<float, 4> held{};            // the last converted samples, newest last
        float ready = 0.0f;                     // output of the previous frame, still open to correction
        float level = 0.0f;                     // integrator of the delta converter, or loudness for one bit
    };

    // One sample through the converter.
    float convert(Channel& c, float x, float steps, bool exact) const noexcept {
        switch (converter_) {
            case Converter::linear:
                return exact ? x : std::round(std::clamp(x, -1.0f, 1.0f) * steps) / steps;
            case Converter::companded: {        // finer steps for quiet signals, as in telephones and early samplers
                if (exact) return x;
                constexpr float mu = 255.0f, scale = 0.18033688f;                                       // 1 / ln(1 + mu)
                const float y = std::log(1.0f + mu * std::min(1.0f, std::abs(x))) * scale;
                return std::copysign((std::exp(std::round(y * steps) / (steps * scale)) - 1.0f) / mu, x);
            }
            case Converter::delta: {            // one bit per sample says "up" or "down"
                const float step = 1.0f / steps, target = std::clamp(x, -1.0f, 1.0f), gap = target - c.level;
                if (std::abs(gap) >= 0.5f * step) c.level += std::copysign(step, gap);
                return c.level;
            }
            case Converter::oneBit: return x >= 0.0f ? c.level : -c.level;     // follows the loudness, so silence stays silent
        }
        return x;
    }

    float playBack(const Channel& c, float t) const noexcept {
        const auto& h = c.held;
        switch (playback_) {
            case Playback::hold: return h[3];
            case Playback::line: return h[2] + (h[3] - h[2]) * t;
            case Playback::smooth: {            // cubic B-spline, close to the Gaussian interpolation of 16-bit consoles
                const float u = 1.0f - t, t2 = t * t;
                return (u * u * u * h[0] + (3.0f * t2 * t - 6.0f * t2 + 4.0f) * h[1] + (-3.0f * t2 * t + 3.0f * t2 + 3.0f * t + 1.0f) * h[2] + t2 * t * h[3]) * (1.0f / 6.0f);
            }
        }
        return h[3];
    }

    void render(const ProcessInfo& info, float* left, float* right) noexcept override {
        const std::array<float*, 2> io = {left, right};
        inChunks(info.frames,
            [&](int) {
                for (Control* c : {&bits_, &octave_, &jitter_, &drive_, &mix_, &output_}) c->tick();
                tone_.tick();
                resolution_ = converter_ == Converter::oneBit ? 1.0f : converter_ == Converter::delta ? std::min(bits_.goal(), kDeltaBits) : bits_.goal();
                steps_ = std::exp2(resolution_ - 1.0f);
                exact_ = resolution_ >= static_cast<float>(kFullBits) - 0.001f;
                const double hz = std::exp2(static_cast<double>(octave_.goal()));
                step_ = hz / rate();
                through_ = hz >= kFullRate - 1.0 || step_ >= 1.0;
            },
            [&](int from, int count) {
                for (int i = from; i < from + count; ++i) {
                    const float drive = drive_.next(), mix = mix_.next(), output = output_.next(), jitter = jitter_.next();
                    phase_ += step_ * speed_;
                    const bool sample = phase_ >= 1.0;
                    float late = 0.0f;                          // how long ago in this frame the sample was taken, 0..1
                    if (sample) {
                        phase_ -= std::floor(phase_);
                        late = static_cast<float>(std::min(1.0, phase_ / (step_ * speed_)));
                        speed_ = 1.0f + 0.8f * jitter * random_.bipolar();
                    }
                    std::array<float, 2> dry, wet;
                    for (std::size_t c = 0; c < 2; ++c) {
                        Channel& ch = channels_[c];
                        dry[c] = ch.before;
                        const float x = io[c][i] * drive;
                        if (converter_ == Converter::oneBit) ch.level = std::max(std::abs(x), ch.level * follow_);
                        float now;
                        if (through_) {
                            now = convert(ch, x, steps_, exact_);
                            ch.held = {now, now, now, now};
                        } else {
                            if (sample) {
                                const float at = x + late * (dry[c] * drive - x), old = ch.held[3];
                                ch.held = {ch.held[1], ch.held[2], old, convert(ch, at, steps_, exact_)};
                                const float jump = ch.held[3] - old;
                                now = playBack(ch, static_cast<float>(phase_));
                                if (playback_ == Playback::hold) {
                                    ch.ready += 0.5f * late * late * jump;
                                    now -= 0.5f * (1.0f - late) * (1.0f - late) * jump;
                                }
                            } else {
                                now = playBack(ch, static_cast<float>(phase_));
                            }
                        }
                        wet[c] = ch.ready;
                        ch.ready = now;
                        ch.before = io[c][i];
                    }
                    tone_.process(wet[0], wet[1]);
                    for (std::size_t c = 0; c < 2; ++c) io[c][i] = output * (dry[c] + mix * (wet[c] - dry[c]));
                }
            });
        show(0, static_cast<float>(through_ ? rate() : step_ * rate()));
        show(1, resolution_);
    }

    std::array<Channel, 2> channels_;
    Control bits_, octave_, jitter_, drive_, mix_, output_;
    CutFilter<Cut::highs, 2> tone_;
    Converter converter_ = Converter::linear;
    Playback playback_ = Playback::hold;
    dsp::Random random_{0x51DEu};
    double phase_ = 0.0, step_ = 1.0;
    float speed_ = 1.0f, resolution_ = 16.0f, steps_ = 32768.0f, follow_ = 1.0f;
    bool exact_ = true, through_ = true;
};

}  // namespace

void addCrusher(std::vector<DeviceSpec>& list) {
    DeviceSpec s = makeSpec(DeviceKind::audioEffect, kDistortion, "crusher", "grid-nine", "Bit crusher", "比特粉碎",
        "Makes everything sound like an old console, sampler or toy: fewer bits, a lower sample rate and the converters of the time. "
        "Great on drums, voices and pads in chiptune and lo-fi music.");
    using D = Crusher;
    Params p(s, D::kCount);
    p[D::kConverter] = ParamSpec::choice("converter", "Converter", "转换器", {"linear", "companded", "delta", "1-bit"}, 0, {"线性", "压扩", "增量", "1 比特"}).in("Converter", "转换器")
                           .tip("Linear has even steps, companded finer ones for quiet parts, delta only knows up and down (NES samples), 1-bit only on and off (PC speaker).");
    p[D::kBits] = ParamSpec::linear("bits", "Bits", "位数", 1, D::kFullBits, D::kFullBits).in("Converter", "转换器").tip("Resolution. 16 is off, 8 is grainy, 4 is a Game Boy. Delta uses at most 7, 1-bit ignores it.");
    p[D::kRate] = ParamSpec::freq("rate", "Rate", "采样率", 500, D::kFullRate, D::kFullRate).in("Converter", "转换器").tip("Sample rate. 48 kHz is off; lower adds ringing overtones.");
    p[D::kJitter] = ParamSpec::percent("jitter", "Jitter", "抖动", 0).in("Converter", "转换器").tip("Makes the clock unsteady, which turns the overtones into noise.");
    p[D::kPlayback] = ParamSpec::choice("playback", "Playback", "回放", {"steps", "lines", "smooth"}, 0, {"阶梯", "直线", "平滑"}).in("Converter", "转换器")
                          .tip("How the samples are joined: steps are bright, lines softer, smooth is as muffled as a Super Nintendo.");
    p[D::kDrive] = ParamSpec::db("drive", "Drive", "驱动", -12, 36, 0).in("Tone", "音色").tip("Level into the converter. Quiet sounds need more to use all the steps; too much clips.");
    p[D::kTone] = ParamSpec::freq("tone", "Tone", "音色", 500, 20000, 20000).in("Tone", "音色").tip("Low-pass behind the converter. 20 kHz is off.");
    p[D::kMix] = ParamSpec::percent("mix", "Mix", "混合", 100).in("Output", "输出").tip("Balance between the clean and the crushed sound.");
    p[D::kOutput] = ParamSpec::db("output", "Output", "输出", -36, 12, 0).in("Output", "输出").tip("Level after everything.");

    addPreset(s, "8-bit", "8 比特", kDistortion, {{"bits", 8}, {"rate", 22050}});
    addPreset(s, "Game Boy", "Game Boy 掌机", kDistortion, {{"bits", 4}, {"rate", 8192}, {"drive", 4}, {"output", -3}});
    addPreset(s, "NES sample", "红白机采样", kDistortion, {{"converter", 2}, {"bits", 6}, {"rate", 33144}, {"drive", 6}, {"tone", 12000}, {"output", -5}});
    addPreset(s, "SNES", "超级任天堂", kDistortion, {{"bits", 10}, {"rate", 16000}, {"playback", 2}});
    addPreset(s, "Amiga", "Amiga 电脑", kDistortion, {{"bits", 8}, {"rate", 16726}, {"tone", 6500}, {"drive", 3}, {"output", -3}});
    addPreset(s, "1-bit speaker", "1 比特喇叭", kDistortion, {{"converter", 3}, {"rate", 20000}, {"tone", 7000}, {"output", -8}});
    addPreset(s, "Talking toy", "会说话的玩具", kDistortion, {{"converter", 1}, {"bits", 5}, {"rate", 6000}, {"playback", 1}, {"tone", 3500}, {"drive", 6}, {"output", -4}});
    addPreset(s, "Broken clock", "坏掉的时钟", kDistortion, {{"bits", 7}, {"rate", 5000}, {"jitter", 65}});
    addPreset(s, "Grit underneath", "底层颗粒", kDistortion, {{"bits", 5}, {"rate", 11025}, {"mix", 35}});
    addPreset(s, "Off", "关闭", kDistortion, {});
    addDevice<Crusher>(list, std::move(s));
}

}  // namespace bitlody::fx
