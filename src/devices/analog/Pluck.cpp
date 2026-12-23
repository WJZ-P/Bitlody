// "pluck": plucked strings, computed instead of recorded. A string is a delay line that holds one period of
// the vibration; what comes out of it goes back in after losing a little, high frequencies more than low
// ones (Karplus and Strong, extended by Jaffe and Smith). Everything that players and builders decide -
// where and how hard the string is picked, what it is made of, how it is damped - changes the pulse that
// starts the vibration or the loss per period. The body is a set of resonances behind all strings.
//
// DeviceVisuals::values: how strongly the first 16 voices vibrate, 0..1.
#include "devices/analog/Common.h"
#include "devices/analog/Instruments.h"
#include "devices/analog/Simd.h"
#include "devices/analog/VoiceFilter.h"
#include "dsp/Filters.h"
#include "dsp/Oscillator.h"
#include "dsp/Voices.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::analog {

namespace {

enum class P : int {
    position, hardness, noise, pickup,
    decay, decayKey, damping, stiffness, tension, buzz, chime, strings, detune,
    mute, muteVelocity, release,
    body, bodyAmount, tone,
    mode, voices, glide, bendRange, wheelVibrato, velocity,
    spread, width, gain,
    count
};

constexpr int kMaxVoices = 32;
constexpr double kPi = std::numbers::pi;
constexpr double kLowestHz = 7.5;           // a little below MIDI note 0
constexpr double kLn1000 = 6.907755;        // 60 dB
constexpr float kNoteLevel = 0.3f;
constexpr float kInaudible = 2.0e-5f;       // -94 dB: the end of a note
constexpr std::uint32_t kSeed = 0x51AB3E9u;

// ------------------------------------------------------------------------------------------ string
class StringLoop {
public:
    // What a string is like. glideTo() changes it without interrupting the sound.
    struct Shape {
        double period = 100.0;      // frames
        double seconds = 1.0;       // until the fundamental has fallen by 60 dB
        double loss = 0.0;          // how much faster high partials fall, in proportion to the square of their frequency
        double stiffness = 0.0;     // share of the period by which the highest partials overtake the lowest
        float buzz = 0.0f;          // 0..1
        friend bool operator==(const Shape&, const Shape&) = default;
    };

    void prepare(double sampleRate) {
        sampleRate_ = sampleRate;
        std::size_t size = 64;
        while (static_cast<double>(size - 2 * kGuard) < sampleRate / kLowestHz) size *= 2;
        line_.assign(size + kGuard, 0.0f);
        mask_ = size - 1;
        peakFall_ = static_cast<float>(std::exp(-1.0 / (0.08 * sampleRate)));
        meanSpeed_ = static_cast<float>(1.0 - std::exp(-2.0 * kPi * 12.0 / sampleRate));
    }
    // A string at rest.
    void start(const Shape& shape) noexcept {
        std::fill(line_.begin(), line_.end(), 0.0f);
        allpass_.fill(0.0f);
        write_ = 0;
        low_ = peak_ = mean_ = 0.0f;
        shape_ = shape;
        now_ = goal_ = settle(shape);
        stages_ = goal_.stages;
        step_ = {0.0, 0.0f, 0.0f, 0.0f, 0};
        measureBuzz();
    }
    // Called every `frames` frames with what the string is like at the end of the next ones.
    void glideTo(const Shape& shape, int frames) noexcept {
        now_ = goal_;               // without the rounding errors of the steps
        step_ = {0.0, 0.0f, 0.0f, 0.0f, 0};
        if (!(shape == shape_)) {
            shape_ = shape;
            goal_ = settle(shape);
            changeStages(goal_.stages);
            const float part = 1.0f / static_cast<float>(frames);
            step_ = {(goal_.delay - now_.delay) / frames, (goal_.in - now_.in) * part, (goal_.back - now_.back) * part, (goal_.bend - now_.bend) * part, 0};
        }
        measureBuzz();
        low_ = dsp::flush(low_);
        for (float& z : allpass_) z = dsp::flush(z);
    }

    // Adds `push` to the string and writes what arrives at the bridge.
    void run(const float* push, float* out, int n) noexcept {
        const bool moving = step_.delay != 0.0 || shape_.buzz > 0.0f;
        if (moving) stages_ > 0 ? loop<true, true>(push, out, n) : loop<true, false>(push, out, n);
        else stages_ > 0 ? loop<false, true>(push, out, n) : loop<false, false>(push, out, n);
    }
    // What was written `frames` ago; 1 is the newest frame.
    float past(double frames) const noexcept {
        const auto whole = static_cast<std::size_t>(frames);
        const auto part = static_cast<float>(frames - static_cast<double>(whole));
        const std::size_t at = write_ + mask_ + 1 - whole;
        return line_[at & mask_] + part * (line_[(at - 1) & mask_] - line_[at & mask_]);
    }

private:
    static constexpr std::size_t kGuard = 8;        // so many frames are repeated behind the end, reads never have to wrap
    static constexpr int kStages = 4;

    struct Coefficients {
        double delay = 100.0;                       // frames in the delay line
        float in = 1.0f, back = 0.0f;               // low pass
        float bend = 0.0f;                          // dispersion: all-pass filters that delay low partials more than high ones
        int stages = 0;
    };

    // Coefficients that give the string exactly the wanted period: what the filters delay is taken from the line.
    Coefficients settle(const Shape& s) const noexcept {
        Coefficients c;
        const double period = std::clamp(s.period, 2.5, static_cast<double>(mask_ + 1 - 2 * kGuard)), w = 2.0 * kPi / period;
        // A low pass with this pole loses as much as asked for wherever its slope is still shallow.
        const double x = 2.0 * s.loss * period * sampleRate_;
        const double pole = x > 1.0e-6 ? (2.0 * x + 1.0 - std::sqrt(4.0 * x + 1.0)) / (2.0 * x) : 0.0;
        const double re = 1.0 - pole * std::cos(w), im = pole * std::sin(w);
        // What the fundamental loses in the low pass is made up for, but the loop has to stay stable below it too.
        const double keep = -kLn1000 * period / (sampleRate_ * s.seconds);
        const double boost = std::min(std::exp(keep) * std::sqrt(re * re + im * im) / (1.0 - pole), std::exp(0.5 * keep));
        c.in = static_cast<float>(boost * (1.0 - pole));
        c.back = static_cast<float>(pole);
        c.delay = period - std::atan2(im, re) / w;
        const double lead = s.stiffness * period, slow = lead / kStages;                                // frames that each stage delays low partials
        if (slow > 1.0 && c.delay - lead > 4.0) {
            const double bend = (1.0 - slow) / (1.0 + slow);
            c.stages = kStages;
            c.bend = static_cast<float>(bend);
            c.delay -= kStages * (1.0 - 2.0 / w * std::atan2(bend * std::sin(w), 1.0 + bend * std::cos(w)));
        }
        c.delay = std::max(1.0, c.delay);
        return c;
    }

    // On a wide, flat bridge a string gets shorter while it swings towards it, and rattles: by so many frames.
    void measureBuzz() noexcept {
        const auto length = static_cast<float>(now_.delay);
        reach_ = shape_.buzz * length * std::min(0.003f, 1.3e-4f * std::sqrt(length));
    }

    // Puts the dispersion into the loop or takes it out. Stages without dispersion are plain delays of one
    // frame: they take over the frames that the shorter line no longer holds.
    void changeStages(int stages) noexcept {
        if (stages == stages_) return;
        stages_ = stages;
        if (stages == 0) {
            now_.delay += kStages;
            return;
        }
        now_.delay = std::max(1.0, now_.delay - kStages);
        now_.bend = 0.0f;
        for (std::size_t i = 0; i < allpass_.size(); ++i) allpass_[i] = past(now_.delay + static_cast<double>(i + 1));
    }

    // Weights for reading between frames: a Lagrange polynomial through six of them, or four or two for the
    // highest notes, where there are no more. Weight 0 belongs to the oldest frame, `whole` + 3 frames ago.
    struct Taps {
        std::size_t whole = 1;
        float w0 = 0.0f, w1 = 0.0f, w2 = 0.0f, w3 = 0.0f, w4 = 0.0f, w5 = 0.0f;

        explicit Taps(double delay) noexcept : whole(static_cast<std::size_t>(delay)) {
            const auto f = static_cast<float>(delay - static_cast<double>(whole));
            if (whole >= 3) {
                const float p0 = 3.0f - f, p1 = 2.0f - f, p2 = 1.0f - f, p3 = -f, p4 = -1.0f - f, p5 = -2.0f - f;
                const float a2 = p0 * p1, a3 = a2 * p2, a4 = a3 * p3, b3 = p5 * p4, b2 = b3 * p3, b1 = b2 * p2;
                w0 = p1 * b1 * (-1.0f / 120.0f);
                w1 = p0 * b1 * (1.0f / 24.0f);
                w2 = a2 * b2 * (-1.0f / 12.0f);
                w3 = a3 * b3 * (1.0f / 12.0f);
                w4 = a4 * p5 * (-1.0f / 24.0f);
                w5 = a4 * p4 * (1.0f / 120.0f);
            } else if (whole == 2) {
                w1 = f * (1.0f - f) * (1.0f + f) * (-1.0f / 6.0f);
                w2 = f * (1.0f + f) * (2.0f - f) * 0.5f;
                w3 = (1.0f - f) * (1.0f + f) * (2.0f - f) * 0.5f;
                w4 = f * (1.0f - f) * (2.0f - f) * (-1.0f / 6.0f);
            } else {
                w2 = f;
                w3 = 1.0f - f;
            }
        }
    };

    template <bool Moving, bool Stiff>
    void loop(const float* push, float* out, int n) noexcept {
        float* const line = line_.data();
        const std::size_t size = mask_ + 1;
        Taps taps(now_.delay);
        for (int i = 0; i < n; ++i) {
            if constexpr (Moving) {
                now_.delay += step_.delay;
                double delay = now_.delay;
                if (reach_ > 0.0f) {
                    const float before = line[(write_ + size - 8) & mask_];     // the newest frame would keep the processor waiting
                    peak_ = std::max(std::abs(before), peak_ * peakFall_) + 1.0e-9f;
                    const float swing = std::max(0.0f, before) / peak_;
                    mean_ += meanSpeed_ * (swing - mean_);
                    delay -= static_cast<double>(reach_ * (swing - mean_));
                }
                taps = Taps(std::max(1.0, delay));
            }
            const float* from = line + ((write_ + size - taps.whole - 3) & mask_);
            float x = (from[0] * taps.w0 + from[1] * taps.w1) + (from[2] * taps.w2 + from[3] * taps.w3) + (from[4] * taps.w4 + from[5] * taps.w5);
            if constexpr (Stiff) {
                now_.bend += step_.bend;
                for (float& z : allpass_) {
                    const float y = now_.bend * x + z;
                    z = x - now_.bend * y;
                    x = y;
                }
            }
            now_.in += step_.in;
            now_.back += step_.back;
            low_ = now_.in * x + now_.back * low_;
            float y = low_ + push[i];
            if constexpr (Moving) y = std::clamp(y, -4.0f, 4.0f);       // moving taps can add a little energy
            line[write_] = y;
            if (write_ < kGuard) line[size + write_] = y;
            write_ = (write_ + 1) & mask_;
            out[i] = y;
        }
    }

    double sampleRate_ = 48000.0;
    std::vector<float> line_;
    std::size_t mask_ = 0, write_ = 0;
    std::array<float, kStages> allpass_{};
    float low_ = 0.0f;
    float reach_ = 0.0f, peak_ = 0.0f, peakFall_ = 1.0f, mean_ = 0.0f, meanSpeed_ = 0.0f;       // of the rattling
    int stages_ = 0;
    Shape shape_;
    Coefficients now_, goal_, step_;
};

// ------------------------------------------------------------------------------------------ picking
// The pulse that a plucked string sends to its bridge: the string is pulled aside at one point and falls into
// a short and a long part. The softer the finger, the rounder the edges of the pulse. Noise takes its place
// for the sound of the original Karplus-Strong algorithm.
class Pick {
public:
    void start(double wait, double period, double position, double edge, float level, float noise, dsp::Random random) noexcept {
        period_ = period;
        turn_ = position * period;
        length_ = period + edge;
        slope_ = 1.0 / edge;
        share_ = static_cast<float>(position);
        pulse_ = level * (1.0f - noise * noise) * 0.5f / std::pow(share_ * (1.0f - share_), 0.35f);     // a pulse from near the bridge has less energy
        noise_ = level * noise * 1.6f;
        noiseSpeed_ = static_cast<float>(1.0 - std::exp(-2.5 / edge));
        noiseMean_ = 0.0f;
        if (noise_ != 0.0f) {       // the string would keep a constant part for a long time, so find out how much to take away
            noiseLow_ = 0.0f;
            random_ = random;
            double sum = 0.0, weight = 0.0;
            for (time_ = 0.0; !done(); time_ += 1.0) {
                const float open = rise() - fall();
                sum += open * hiss();
                weight += open;
            }
            noiseMean_ = static_cast<float>(sum / weight);
        }
        noiseLow_ = 0.0f;
        random_ = random;
        time_ = -wait;
    }
    void stop() noexcept { time_ = length_ = 0.0; }
    bool done() const noexcept { return time_ >= length_; }

    // Adds the next n frames.
    void render(float* out, int n) noexcept {
        for (int i = 0; i < n && !done(); ++i, time_ += 1.0) {
            if (time_ < 0.0) continue;
            out[i] += pulse_ * ((1.0f - share_) * rise() - edge(time_ - turn_) + share_ * fall());
            if (noise_ != 0.0f) out[i] += noise_ * (rise() - fall()) * hiss();
        }
    }

private:
    float edge(double t) const noexcept {
        const auto x = static_cast<float>(std::clamp(t * slope_, 0.0, 1.0));
        return x * x * x * (10.0f + x * (6.0f * x - 15.0f));
    }
    float rise() const noexcept { return edge(time_); }
    float fall() const noexcept { return edge(time_ - period_); }
    float hiss() noexcept {
        noiseLow_ += noiseSpeed_ * (random_.bipolar() - noiseLow_);
        return noiseLow_ - noiseMean_;
    }

    double time_ = 0.0, period_ = 0.0, turn_ = 0.0, length_ = 0.0, slope_ = 1.0;
    float share_ = 0.5f, pulse_ = 0.0f, noise_ = 0.0f, noiseSpeed_ = 1.0f, noiseLow_ = 0.0f, noiseMean_ = 0.0f;
    dsp::Random random_;
};

// The bell-like overtones of a metal tongue, far away from the harmonics of a string.
class Chime {
public:
    void start(float level) noexcept {
        x_ = {level, 0.4f * level};
        y_ = {0.0f, 0.0f};
    }
    void stop() noexcept { x_ = y_ = {0.0f, 0.0f}; }
    // Called every tick.
    void tune(double period, double seconds, double sampleRate) noexcept {
        constexpr std::array<double, 2> kRatio = {6.267, 17.55}, kLength = {0.3, 0.1};     // a bar that is held at one end
        for (std::size_t i = 0; i < 2; ++i) {
            if (std::abs(x_[i]) + std::abs(y_[i]) < 1.0e-7f) x_[i] = y_[i] = 0.0f;
            if (x_[i] == 0.0f && y_[i] == 0.0f) continue;
            const double turn = 2.0 * kPi * kRatio[i] / period, fade = std::exp(-kLn1000 / (sampleRate * std::min(0.8, seconds * kLength[i])));
            if (turn > 0.85 * kPi) x_[i] = y_[i] = 0.0f;            // too high for the sample rate
            cos_[i] = static_cast<float>(fade * std::cos(turn));
            sin_[i] = static_cast<float>(fade * std::sin(turn));
        }
    }
    void render(float* out, int n) noexcept {
        for (std::size_t i = 0; i < 2; ++i) {
            float x = x_[i], y = y_[i];
            if (x == 0.0f && y == 0.0f) continue;
            for (int k = 0; k < n; ++k) {
                const float turned = x * cos_[i] - y * sin_[i];
                y = x * sin_[i] + y * cos_[i];
                x = turned;
                out[k] += y;
            }
            x_[i] = x;
            y_[i] = y;
        }
    }

private:
    std::array<float, 2> x_{}, y_{}, cos_{}, sin_{};
};

// ------------------------------------------------------------------------------------------- notes
struct Shared {
    explicit Shared(const std::vector<ParamSpec>& specs) : params(specs) {}

    ParamBank<P> params;
    Controllers controllers;
    dsp::Random random{kSeed};
    double sampleRate = 48000.0;
    float msPerTick = 0.333f, lastPitch = -1.0f, shift = 0.0f;      // shift: semitones that all notes are moved by
    float stroke = 1.0f;                                            // 1 down, -1 up: they take turns, also within a chord
};

// One string or a pair of them, plucked once. The functions up to loudness() are what Layered asks for.
class PluckNote {
public:
    void prepare(Shared& shared) {
        s_ = &shared;
        for (auto& l : loop_) l.prepare(shared.sampleRate);
        stop();
    }

    void begin(int pitch, float velocity) noexcept {
        const auto& p = s_->params;
        const bool glides = p[P::glide] > 0.0f && s_->lastPitch >= 0.0f && static_cast<PlayMode>(p.whole(P::mode)) != PlayMode::legato;
        pitch_ = static_cast<float>(pitch);
        slide_ = glides ? s_->lastPitch - pitch_ : 0.0f;
        glideTicks_ = glides ? std::max(1, static_cast<int>(p[P::glide] / s_->msPerTick)) : 0;
        s_->lastPitch = pitch_;
        random_ = dsp::Random(s_->random.next());
        velocity_ = velocity;
        strain_ = velocity * velocity;
        damp_ = level_ = heard_ = 0.0f;
        released_ = false;
        playing_ = true;
        fade_.reset();

        strings_ = p.whole(P::strings) == 0 ? 1 : 2;
        octaves_ = p.whole(P::strings) == 2;
        measure();
        for (int i = 0; i < strings_; ++i) {
            loop_[static_cast<std::size_t>(i)].start(shape(i));
            place(i, 0);
            listen(i, 0);
        }
        strike(1.0f, 0.0025);
        const float chime = p.percent(P::chime);
        chime_.start(chime * chime * (0.3f + 0.7f * velocity) * kNoteLevel * velocityGain(velocity, p.percent(P::velocity)));
        chime_.tune(period_[0], seconds_, s_->sampleRate);
    }
    // Another finger comes down on the sounding string: a new pitch, but less energy than a stroke.
    void slideTo(int pitch) noexcept {
        const float glide = s_->params[P::glide];
        slide_ += pitch_ - static_cast<float>(pitch);
        pitch_ = static_cast<float>(pitch);
        s_->lastPitch = pitch_;
        glideTicks_ = std::max(1, static_cast<int>(std::max(3.0f, glide) / s_->msPerTick));
        released_ = false;
        strike(glide > 0.0f ? 0.3f : 0.5f, 0.0);
    }
    void release() noexcept { released_ = true; }
    void fadeOut() noexcept { fade_.start(); }
    void stop() noexcept {
        playing_ = false;
        for (Pick& k : pick_) k.stop();
        chime_.stop();
    }
    bool active() const noexcept { return playing_; }
    float loudness() const noexcept { return playing_ ? std::max(level_, heard_) * fade_.level() : 0.0f; }

    void tick() noexcept {
        level_ = std::max(heard_, 0.6f * level_);
        heard_ = 0.0f;
        if (level_ < kInaudible && pick_[0].done() && pick_[1].done()) {
            stop();
            return;
        }
        if (glideTicks_ > 0) slide_ -= slide_ / static_cast<float>(glideTicks_--);
        else slide_ = 0.0f;
        strain_ = strain_ > 1.0e-3f ? strain_ * (1.0f - s_->msPerTick / 70.0f) : 0.0f;
        damp_ = std::clamp(damp_ + (released_ ? 1.0f : -1.0f) * s_->msPerTick / 12.0f, 0.0f, 1.0f);
        measure();
        for (int i = 0; i < strings_; ++i) {
            loop_[static_cast<std::size_t>(i)].glideTo(shape(i), kTick);
            place(i, kTick);
            listen(i, kTick);
        }
        chime_.tune(period_[0], seconds_, s_->sampleRate);
    }

    // Adds n frames.
    void render(float* left, float* right, int n) noexcept {
        std::array<float, kTick> level;
        level.fill(1.0f);
        const bool leaving = fade_.running();
        if (leaving)
            for (int i = 0; i < n; ++i) level[static_cast<std::size_t>(i)] = fade_.running() ? fade_.next() : 0.0f;

        for (int s = 0; s < strings_; ++s) {
            const auto k = static_cast<std::size_t>(s);
            std::array<float, kTick> push{}, sound;
            pick_[k].render(push.data(), n);
            loop_[k].run(push.data(), sound.data(), n);
            if (Echo& echo = echo_[k]; !echo.level.silent())
                for (int i = 0; i < n; ++i, echo.delay += echo.step) sound[static_cast<std::size_t>(i)] -= echo.level.next() * loop_[k].past(n - i + echo.delay);
            if (s == 0) chime_.render(sound.data(), n);
            for (int i = 0; i < n; ++i) {
                const float x = sound[static_cast<std::size_t>(i)] * level[static_cast<std::size_t>(i)];
                heard_ = std::max(heard_, std::abs(x));
                left[i] += pan_[k][0].next() * x;
                right[i] += pan_[k][1].next() * x;
            }
        }
        if (leaving && !fade_.running()) stop();
    }

private:
    // A pickup under the string hears every wave a second time, upside down, after its reflection at the bridge.
    struct Echo {
        double delay = 0.0, step = 0.0;                 // frames, and how they change per frame
        Ramp level;
    };

    // 0 = open string, 1 = the palm lies on it.
    float muting() const noexcept {
        const auto& p = s_->params;
        return std::clamp(p.percent(P::mute) + p.percent(P::muteVelocity) * std::clamp((0.8f - velocity_) / 0.4f, 0.0f, 1.0f), 0.0f, 1.0f);
    }
    // Works out the pitch of the strings and how long they sound, all things considered.
    void measure() noexcept {
        const auto& p = s_->params;
        const float pitch = pitch_ + slide_ + s_->shift + 0.6f * p.percent(P::tension) * strain_;
        if (strings_ == 1) period_[0] = s_->sampleRate / dsp::pitchToHz(pitch);
        else {
            const float apart = 0.005f * p[P::detune];
            period_ = {s_->sampleRate / dsp::pitchToHz(pitch - apart), s_->sampleRate / dsp::pitchToHz(pitch + apart + (octaves_ ? 12.0f : 0.0f))};
        }
        const double open = std::log(0.001 * p[P::decay]) - std::log(2.0) * p.percent(P::decayKey) * (pitch_ - 60.0) / 12.0;
        const double muted = std::log(0.16) - std::log(2.0) * (pitch_ - 48.0) / 36.0;
        const double held = open + muting() * std::min(0.0, muted - open);
        seconds_ = std::clamp(std::exp(held + damp_ * std::min(0.0, std::log(0.001 * p[P::release]) - held)), 0.01, 60.0);
    }
    StringLoop::Shape shape(int string) const noexcept {
        const auto& p = s_->params;
        StringLoop::Shape s;
        s.period = period_[static_cast<std::size_t>(string)];
        s.seconds = seconds_ * (string == 0 ? 1.0 : 0.8);
        s.loss = std::pow(10.0, -9.0 + 3.3 * p.percent(P::damping) + 1.8 * muting() + 0.8 * damp_);
        s.stiffness = 0.35 * p.percent(P::stiffness) * p.percent(P::stiffness);
        s.buzz = p.percent(P::buzz);
        return s;
    }
    void strike(float force, double secondsBetween) noexcept {
        const auto& p = s_->params;
        // No two strokes of a hand are the same.
        const double position = std::clamp(0.01 * p[P::position] * (1.0 + 0.05 * random_.bipolar()), 0.01, 0.5);
        const double hardness = p.percent(P::hardness) + 0.03 * random_.bipolar() + 0.5 * p.percent(P::velocity) * (velocity_ - 0.75) - 0.25 * muting();
        const float level = s_->stroke * force * kNoteLevel * velocityGain(velocity_, p.percent(P::velocity));
        s_->stroke = -s_->stroke;
        for (int i = 0; i < strings_; ++i) {
            const double length = period_[static_cast<std::size_t>(i)], edge = std::clamp(0.0016 * std::pow(0.02, hardness) * s_->sampleRate, 2.0, std::max(2.0, 0.6 * length));
            pick_[static_cast<std::size_t>(i)].start(i * secondsBetween * s_->sampleRate, length, position, edge, level, p.percent(P::noise), dsp::Random(random_.next()));
        }
    }
    // Low strings to the left, high ones to the right, pairs apart.
    void place(int string, int frames) noexcept {
        const float spread = s_->params.percent(P::spread);
        const float side = strings_ == 2 ? (string == 0 ? -0.35f : 0.35f) : 0.0f;
        const float angle = (std::clamp(spread * (0.8f * std::clamp((pitch_ - 60.0f) / 36.0f, -1.0f, 1.0f) + side), -1.0f, 1.0f) + 1.0f) * 0.25f * std::numbers::pi_v<float>;
        const std::array<float, 2> goal = {std::numbers::sqrt2_v<float> * std::cos(angle), std::numbers::sqrt2_v<float> * std::sin(angle)};
        for (std::size_t c = 0; c < 2; ++c) {
            Ramp& r = pan_[static_cast<std::size_t>(string)][c];
            if (frames == 0) r.snap(goal[c]);
            else r.to(goal[c], frames);
        }
    }
    void listen(int string, int frames) noexcept {
        const double pickup = 0.01 * s_->params[P::pickup], later = pickup * period_[static_cast<std::size_t>(string)];
        const auto level = static_cast<float>(std::min(1.0, pickup / 0.04));
        Echo& echo = echo_[static_cast<std::size_t>(string)];
        if (frames == 0) {
            echo.delay = later;
            echo.step = 0.0;
            echo.level.snap(level);
        } else {
            echo.step = (later - echo.delay) / frames;
            echo.level.to(level, frames);
        }
    }

    Shared* s_ = nullptr;
    dsp::Random random_{kSeed};
    std::array<StringLoop, 2> loop_;
    std::array<Pick, 2> pick_;
    Chime chime_;
    std::array<double, 2> period_{100.0, 100.0};        // of each string, in frames
    double seconds_ = 1.0;                              // until a string has faded by 60 dB
    std::array<std::array<Ramp, 2>, 2> pan_;            // per string: left and right
    std::array<Echo, 2> echo_;
    FadeOut fade_;
    int strings_ = 1, glideTicks_ = 0;
    bool octaves_ = false;                              // the second string sounds an octave higher
    bool playing_ = false, released_ = false;
    float pitch_ = 60.0f, slide_ = 0.0f, velocity_ = 1.0f;
    float strain_ = 0.0f;                               // how much tighter the string still is than at rest, 0..1
    float damp_ = 0.0f;                                 // 1 = the damper lies on the string
    float level_ = 0.0f, heard_ = 0.0f;                 // peak of the last ticks and of the current one
};

// ------------------------------------------------------------------------------------------- body
struct Resonance { float hz, q, level, pan; };
struct BodyShape {
    float lowCut, highCut;              // Hz: what the strings themselves radiate
    float direct, level;                // how much of that is heard next to the resonances, and what makes all bodies equally loud
    std::array<Resonance, 12> resonances;
};
// The air inside, then the plates or the skin. Pitches and widths are typical for measured instruments.
constexpr std::array<BodyShape, 6> kBodies = {{
    // Guitar
    {60.0f, 6000.0f, 0.7f, 1.04f, {{{98, 18, 1.6f, 0.0f}, {196, 22, 1.44f, -0.1f}, {236, 25, 0.96f, 0.15f}, {290, 22, 0.8f, -0.3f}, {385, 24, 0.88f, 0.3f}, {434, 24, 0.64f, -0.2f},
                                   {560, 24, 0.64f, 0.35f}, {690, 24, 0.56f, -0.35f}, {870, 22, 0.56f, 0.3f}, {1130, 20, 0.48f, -0.3f}, {1500, 18, 0.48f, 0.25f}, {2250, 14, 0.48f, -0.2f}}}},
    // Harp
    {40.0f, 9000.0f, 0.8f, 0.93f, {{{75, 12, 0.7f, 0.0f}, {142, 14, 1.26f, -0.2f}, {175, 16, 0.98f, 0.2f}, {262, 18, 0.98f, -0.3f}, {340, 18, 0.84f, 0.3f}, {450, 20, 0.7f, -0.4f},
                                   {600, 20, 0.63f, 0.4f}, {780, 20, 0.56f, -0.4f}, {1020, 18, 0.56f, 0.4f}, {1400, 16, 0.49f, -0.4f}, {1900, 14, 0.42f, 0.4f}, {2700, 12, 0.35f, -0.4f}}}},
    // Koto
    {90.0f, 10000.0f, 0.6f, 0.99f, {{{110, 14, 0.84f, 0.0f}, {165, 16, 1.12f, -0.15f}, {220, 16, 1.12f, 0.15f}, {310, 18, 1.26f, -0.25f}, {415, 18, 0.98f, 0.25f}, {560, 18, 0.98f, -0.3f},
                                    {720, 16, 0.98f, 0.3f}, {950, 16, 1.12f, -0.3f}, {1250, 14, 1.12f, 0.3f}, {1700, 12, 0.98f, -0.3f}, {2300, 10, 0.84f, 0.3f}, {3200, 8, 0.56f, -0.2f}}}},
    // Shamisen: a stretched skin, as on a banjo
    {180.0f, 9000.0f, 0.45f, 0.81f, {{{190, 8, 0.65f, 0.0f}, {310, 9, 1.3f, -0.1f}, {440, 9, 1.3f, 0.1f}, {590, 9, 1.3f, -0.2f}, {760, 9, 1.17f, 0.2f}, {980, 8, 1.3f, -0.2f},
                                     {1300, 8, 1.3f, 0.2f}, {1700, 7, 1.17f, -0.2f}, {2200, 7, 1.04f, 0.2f}, {2900, 6, 0.91f, -0.2f}, {3800, 5, 0.65f, 0.2f}, {5200, 5, 0.45f, 0.0f}}}},
    // Double bass
    {30.0f, 3500.0f, 0.75f, 0.92f, {{{58, 10, 1.2f, 0.0f}, {98, 12, 1.5f, 0.0f}, {112, 14, 1.05f, 0.1f}, {160, 14, 0.9f, -0.15f}, {205, 16, 0.9f, 0.15f}, {260, 16, 0.75f, -0.2f},
                                    {340, 16, 0.68f, 0.2f}, {460, 16, 0.6f, -0.25f}, {640, 14, 0.52f, 0.25f}, {900, 14, 0.45f, -0.25f}, {1300, 12, 0.38f, 0.2f}, {1900, 10, 0.3f, 0.0f}}}},
    // Music box
    {250.0f, 15000.0f, 0.6f, 1.22f, {{{380, 16, 0.56f, 0.0f}, {560, 22, 0.98f, -0.2f}, {820, 26, 1.12f, 0.2f}, {1150, 28, 1.12f, -0.3f}, {1600, 30, 1.12f, 0.3f}, {2150, 30, 0.98f, -0.4f},
                                     {2900, 28, 0.84f, 0.4f}, {3800, 26, 0.7f, -0.4f}, {4900, 24, 0.56f, 0.4f}, {6300, 20, 0.42f, -0.4f}, {8000, 16, 0.35f, 0.4f}, {10000, 14, 0.28f, 0.0f}}}},
}};

class Body {
public:
    void prepare(double sampleRate) noexcept {
        sampleRate_ = sampleRate;
        select(selected_);
    }
    // 0 = none. Forgets what still rings.
    void select(int body) noexcept {
        selected_ = body;
        const BodyShape& b = kBodies[static_cast<std::size_t>(std::max(0, body - 1))];
        direct_ = b.level * b.direct;
        for (std::size_t c = 0; c < 2; ++c) {
            lowCut_[c].setLowpass(b.lowCut, sampleRate_);
            highCut_[c].setLowpass(b.highCut, sampleRate_);
        }
        for (std::size_t i = 0; i < kResonances; ++i) {
            const Resonance& r = b.resonances[i];
            const double w = 2.0 * kPi * r.hz / sampleRate_, radius = std::exp(-0.5 * w / r.q), angle = (r.pan + 1.0) * 0.25 * kPi;
            in_[i] = r.hz < 0.45 * sampleRate_ ? static_cast<float>(0.5 * (1.0 - radius * radius)) : 0.0f;
            back1_[i] = static_cast<float>(2.0 * radius * std::cos(w));
            back2_[i] = static_cast<float>(-radius * radius);
            left_[i] = static_cast<float>(b.level * r.level * std::numbers::sqrt2 * std::cos(angle));
            right_[i] = static_cast<float>(b.level * r.level * std::numbers::sqrt2 * std::sin(angle));
        }
        reset();
    }
    void reset() noexcept {
        for (std::size_t c = 0; c < 2; ++c) {
            lowCut_[c].reset();
            highCut_[c].reset();
        }
        y1_.fill(0.0f);
        y2_.fill(0.0f);
        x1_ = x2_ = 0.0f;
    }
    int selected() const noexcept { return selected_; }

    void tick(float amount, bool silent) noexcept {
        const float goal = selected_ == 0 ? 0.0f : amount;
        if (silent) amount_.snap(goal);
        else amount_.to(goal, kTick);
        ringing_ = false;
        for (std::size_t i = 0; i < kResonances; ++i) {
            if (std::abs(y1_[i]) + std::abs(y2_[i]) > 1.0e-6f) ringing_ = true;
            else y1_[i] = y2_[i] = 0.0f;
        }
    }
    bool ringing() const noexcept { return ringing_; }

    void process(float* left, float* right, int n) noexcept {
        if (amount_.silent()) return;
        for (int i = 0; i < n; ++i) {
            const float x = 0.5f * (left[i] + right[i]);
            const F4 change = F4::all(x - x2_);
            x2_ = x1_;
            x1_ = x;
            F4 l = F4::all(0.0f), r = l;
            for (std::size_t k = 0; k < kResonances; k += 4) {
                const F4 y1 = F4::load(y1_.data() + k);
                const F4 y = mulAdd(F4::load(back1_.data() + k), y1, mulAdd(F4::load(back2_.data() + k), F4::load(y2_.data() + k), F4::load(in_.data() + k) * change));
                y1.store(y2_.data() + k);
                y.store(y1_.data() + k);
                l = mulAdd(F4::load(left_.data() + k), y, l);
                r = mulAdd(F4::load(right_.data() + k), y, r);
            }
            const float amount = amount_.next();
            left[i] += amount * (direct_ * highCut_[0].low(lowCut_[0].high(left[i])) + l.sum() - left[i]);
            right[i] += amount * (direct_ * highCut_[1].low(lowCut_[1].high(right[i])) + r.sum() - right[i]);
        }
    }

private:
    static constexpr std::size_t kResonances = 12;
    double sampleRate_ = 48000.0;
    int selected_ = 0;
    bool ringing_ = false;
    float direct_ = 1.0f, x1_ = 0.0f, x2_ = 0.0f;
    Ramp amount_;
    std::array<dsp::OnePole, 2> lowCut_, highCut_;
    std::array<float, kResonances> in_{}, back1_{}, back2_{}, left_{}, right_{}, y1_{}, y2_{};
};

// ------------------------------------------------------------------------------------------ device
const std::vector<ParamSpec>& paramSpecs();

class PluckDevice final : public DeviceProcessor {
    using Voice = Layered<PluckNote>;
    using Pool = dsp::VoicePool<Voice, kMaxVoices>;

public:
    PluckDevice() : shared_(paramSpecs()) { prepare(48000.0, 512); }

    void prepare(double sampleRate, int) override {
        shared_.sampleRate = sampleRate;
        shared_.msPerTick = static_cast<float>(1000.0 * kTick / sampleRate);
        shared_.params.prepare(sampleRate);
        shared_.controllers.prepare(sampleRate);
        for (Voice& v : pool_.voices)
            for (PluckNote& n : v.cores) n.prepare(shared_);
        body_.prepare(sampleRate);
        for (auto& dc : dc_) dc.prepare(sampleRate);
        reset();
    }

    void setParam(int index, float value) override {
        shared_.params.set(index, value);
        if (index == static_cast<int>(P::release)) tail_.store(0.001 * value, std::memory_order_relaxed);
    }

    void reset() noexcept override {
        pool_.killAll();
        for (Voice& v : pool_.voices) v.reset();
        shared_.controllers.reset();
        shared_.random = dsp::Random(kSeed);
        shared_.lastPitch = -1.0f;
        shared_.stroke = 1.0f;
        body_.select(shared_.params.whole(P::body));
        for (auto& dc : dc_) dc.reset();
        dip_.reset();
        clock_.reset();
        sounding_ = hush_ = false;
    }

    void process(const ProcessInfo& info, EventBuffer& events, float* left, float* right) noexcept override {
        clock_.run(
            events, info.frames, [&] { return !sounding_; }, [&](int) { tick(); },
            [&](const Event& e) {
                shared_.controllers.handle(e);
                pool_.handle(e);
                if (e.type == Event::Type::noteOn) sounding_ = true;
                if (e.type == Event::Type::allSoundOff) hush_ = true;       // the body would ring on
            },
            [&](int at, int n) { render(left + at, right + at, n); });
        for (std::size_t i = 0; i < visuals.values.size(); ++i) visuals.values[i].store(std::min(1.0f, pool_.voices[i].loudness() / kNoteLevel), std::memory_order_relaxed);
        publishVisuals(visuals, left, right, info.frames, pool_.activeCount());
    }

    double tailSeconds() const noexcept override { return tail_.load(std::memory_order_relaxed); }

private:
    void tick() noexcept {
        auto& p = shared_.params;
        p.tick();
        if (!sounding_) p.snap();
        shared_.controllers.tick(!sounding_);
        shared_.shift = shared_.controllers.bend() * p[P::bendRange] + shared_.controllers.vibrato() * p[P::wheelVibrato] * 0.01f;
        pool_.setMode(static_cast<Pool::Mode>(p.whole(P::mode)));
        pool_.setPolyphony(p.whole(P::voices));
        bool playing = false;
        for (Voice& v : pool_.voices)
            for (PluckNote& n : v.cores)
                if (n.active()) {
                    n.tick();
                    playing = playing || n.active();
                }
        body_.tick(p.percent(P::bodyAmount), !sounding_);
        sounding_ = playing || body_.ringing();
        if (dip_.tick(hush_ || p.whole(P::body) != body_.selected(), !sounding_)) {
            hush_ = false;
            body_.select(p.whole(P::body));
            body_.tick(p.percent(P::bodyAmount), true);
            for (auto& dc : dc_) dc.reset();
        }
        tone_.tick(p[P::tone], static_cast<float>(shared_.sampleRate), !sounding_);
        output_.tick(p[P::gain], p.percent(P::width), shared_.controllers, dip_.level(), !sounding_);
    }

    void render(float* left, float* right, int n) noexcept {
        std::fill_n(left, n, 0.0f);
        std::fill_n(right, n, 0.0f);
        if (!sounding_) return;
        for (Voice& v : pool_.voices)
            for (PluckNote& note : v.cores)
                if (note.active()) note.render(left, right, n);
        body_.process(left, right, n);
        tone_.process(left, right, n);
        for (int i = 0; i < n; ++i) {
            left[i] = dc_[0].process(left[i]);
            right[i] = dc_[1].process(right[i]);
        }
        output_.process(left, right, n);
    }

    Shared shared_;
    Pool pool_;
    TickClock clock_;
    Dip dip_;
    Body body_;
    ToneControl tone_;
    std::array<dsp::DcBlocker, 2> dc_;
    OutputStage output_;
    bool sounding_ = false;                             // strings or body
    bool hush_ = false;                                 // "all sound off" waits for the dip
    std::atomic<double> tail_{0.0};
};

const std::vector<ParamSpec>& paramSpecs() {
    static const std::vector<ParamSpec> specs = [] {
        std::vector<ParamSpec> list(static_cast<std::size_t>(P::count));
        const auto add = [&](P p, ParamSpec spec) { list[static_cast<std::size_t>(p)] = std::move(spec); };
        const auto percent = [](const char* id, const char* name, const char* zh, double def) { return ParamSpec::percent(id, name, zh, def); };
        add(P::position, ParamSpec::percent("position", "Position", "拨弦位置", 20, 2, 50).in("Pick", "拨弦").tip("Where the string is picked: near the bridge (2%) thin and sharp, in the middle (50%) round and hollow."));
        add(P::hardness, percent("hardness", "Hardness", "硬度", 45).in("Pick", "拨弦").tip("From the soft side of a thumb to a hard plectrum; hard picks bring out the high overtones."));
        add(P::noise, percent("noise", "Noise", "拨弦噪声", 6).in("Pick", "拨弦").tip("Scratching of the pick; at 100% the string is excited by noise only, the classic digital pluck."));
        add(P::pickup, ParamSpec::percent("pickup", "Pickup", "拾音器", 0, 0, 50).in("Pick", "拨弦").tip("Position of a magnetic pickup under the string as on electric guitars; 0% listens at the bridge."));
        add(P::decay, ParamSpec::time("decay", "Decay", "衰减", 50, 30000, 4000).in("String", "琴弦").tip("How long a held middle C takes to fade by 60 dB."));
        add(P::decayKey, percent("decay_key", "Decay Key", "衰减键跟踪", 45).in("String", "琴弦").tip("How much shorter high strings sound than low ones; 100% halves the time with every octave."));
        add(P::damping, percent("damping", "Damping", "高频阻尼", 35).in("String", "琴弦").tip("How fast the high overtones fade: low for steel, medium for nylon, high for gut and rubber."));
        add(P::stiffness, percent("stiffness", "Stiffness", "刚度", 0).in("String", "琴弦").tip("Stretches the overtones as in thick or metal strings, up to the sound of bars and bells."));
        add(P::tension, percent("tension", "Tension", "张力变化", 5).in("String", "琴弦").tip("How much hard notes begin sharp and settle, as loose strings do."));
        add(P::buzz, percent("buzz", "Buzz", "蜂鸣", 0).in("String", "琴弦").tip("Rattling of the string on a wide bridge, as on sitar and shamisen."));
        add(P::chime, percent("chime", "Chime", "金属泛音", 0).in("String", "琴弦").tip("Adds the bell-like overtone of a metal tongue, as in music boxes and kalimbas."));
        add(P::strings, ParamSpec::choice("strings", "Strings", "弦数", {"single", "double", "octave"}, 0, {"单弦", "双弦", "八度双弦"}).in("String", "琴弦").tip("One string per note, a detuned pair as on a mandolin, or a pair in octaves as on a 12-string guitar; affects new notes."));
        add(P::detune, ParamSpec::linear("detune", "Detune", "失谐", 0, 50, 4, "ct").in("String", "琴弦").tip("Tuning difference between the two strings of a pair."));
        add(P::mute, percent("mute", "Palm Mute", "手掌闷音", 0).in("Damping", "止音").tip("Lays the palm on the strings: short, dark notes."));
        add(P::muteVelocity, percent("mute_velocity", "Soft Mute", "力度闷音", 0).in("Damping", "止音").tip("Mutes softly played notes, so that velocity switches between muted and ringing strings."));
        add(P::release, ParamSpec::time("release", "Release", "释音", 20, 20000, 180).in("Damping", "止音").tip("Time to fade by 60 dB after the key is released; long values let the strings ring on."));
        add(P::body, ParamSpec::choice("body", "Body", "琴体", {"none", "guitar", "harp", "koto", "shamisen", "bass", "music box"}, 1, {"无", "吉他", "竖琴", "日本筝", "三味线", "低音提琴", "八音盒"}).in("Body", "琴体").tip("Resonances of the instrument the strings are mounted on."));
        add(P::bodyAmount, percent("body_amount", "Amount", "共鸣量", 60).in("Body", "琴体").tip("How much of the body is heard; 0% is the bare string."));
        add(P::tone, ParamSpec::freq("tone", "Tone", "音色明暗", 200, 20000, 20000).in("Body", "琴体").tip("Low pass over everything, like the tone knob of an electric guitar; 20 kHz is off."));
        add(P::mode, ParamSpec::choice("mode", "Mode", "模式", {"poly", "mono", "legato"}, 0, {"复音", "单音", "连音"}).in("Voice", "演奏").tip("Poly plays chords; mono one note at a time; legato hammers on: overlapping notes change the pitch of the sounding string."));
        add(P::voices, ParamSpec::whole("voices", "Voices", "复音数", 1, kMaxVoices, 16).in("Voice", "演奏").tip("Most strings that sound at the same time in poly mode."));
        add(P::glide, [] {
            auto t = ParamSpec::linear("glide", "Glide", "滑音", 0, 2000, 0, "ms");
            t.curve = ParamSpec::Curve::square;
            return t;
        }().in("Voice", "演奏").tip("Time to slide from the previous note to the new one."));
        add(P::bendRange, ParamSpec::whole("bend_range", "Bend", "弯音范围", 0, 24, 2, "st").in("Voice", "演奏").tip("Range of the pitch wheel in both directions."));
        add(P::wheelVibrato, ParamSpec::linear("wheel_vibrato", "Vibrato", "调制轮颤音", 0, 100, 35, "ct").in("Voice", "演奏").tip("Depth of the vibrato that the modulation wheel adds."));
        add(P::velocity, percent("velocity", "Velocity", "力度", 70).in("Voice", "演奏").tip("How much the force of a key changes loudness and brightness."));
        add(P::spread, percent("spread", "Spread", "声像展开", 30).in("Output", "输出").tip("Places low strings to the left and high strings to the right, and pairs apart."));
        add(P::width, ParamSpec::percent("width", "Width", "立体声宽度", 100, 0, 200).in("Output", "输出").tip("Stereo width: 0% mono, 200% extra wide."));
        add(P::gain, ParamSpec::db("gain", "Gain", "增益", -36, 24, 0).in("Output", "输出").tip("Output level of the instrument."));
        return list;
    }();
    return specs;
}

}  // namespace

DeviceSpec pluckSpec() {
    DeviceSpec d;
    d.type = "pluck";
    d.name = "Pluck";
    d.nameZh = "拨弦";
    d.kind = DeviceKind::instrument;
    d.category = "Synth";
    d.categoryZh = "合成器";
    d.icon = "guitar";
    d.help = "Physical model of plucked strings: guitars, basses, harp, koto, shamisen, harpsichord, music box and digital plucks. "
             "Lively and expressive without samples; velocity changes loudness and brightness, high notes fade faster.";
    d.params = paramSpecs();
    d.presets = pluckPresets();
    d.create = [] { return std::make_unique<PluckDevice>(); };
    return d;
}

}  // namespace bitlody::analog
