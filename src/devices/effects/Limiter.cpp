// "limiter": brickwall limiter. The gain is worked out in advance: the smallest gain that any peak in
// the lookahead window needs, smoothed by a filter that is as long as the window. The smoothed gain
// therefore reaches the needed value before the peak does, without a corner in between.
//
// visuals.reductionDb = strongest reduction in the block
// visuals.values[0] = level going into the limiter, dB, after the gain knob
// visuals.values[1] = level coming out, dB
#include "devices/effects/Oversampler.h"
#include "devices/effects/Registry.h"
#include "dsp/DelayLine.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace bitlody::fx {

namespace {

// Smallest of the last `length` values, in constant time on average.
class SlidingMinimum {
public:
    void resize(int length) {
        items_.assign(static_cast<std::size_t>(length), {});
        reset();
    }
    void reset() noexcept { first_ = 0; count_ = 0; now_ = 0; }
    float push(float x) noexcept {
        const int length = static_cast<int>(items_.size());
        if (count_ > 0 && items_[at(0)].time <= now_ - length) { first_ = at(1); --count_; }
        while (count_ > 0 && items_[at(count_ - 1)].value >= x) --count_;   // can never be the smallest again
        items_[at(count_)] = {x, now_};
        ++count_;
        ++now_;
        return items_[at(0)].value;
    }

private:
    struct Item { float value = 0.0f; std::int64_t time = 0; };
    std::size_t at(int i) const noexcept {          // place of the i-th item; i is at most the length
        const std::size_t place = first_ + static_cast<std::size_t>(i);
        return place < items_.size() ? place : place - items_.size();
    }
    std::vector<Item> items_;
    std::size_t first_ = 0;
    int count_ = 0;
    std::int64_t now_ = 0;
};

// Mean of the last `length` values. The values are rounded to a grid on which the running sum is
// exact, so it never drifts and a mean of ones is exactly one.
class RunningMean {
public:
    void resize(int length) { ring_.assign(static_cast<std::size_t>(length), 1.0); reset(); }
    void reset() noexcept {
        std::fill(ring_.begin(), ring_.end(), 1.0);
        sum_ = static_cast<double>(ring_.size());
        position_ = 0;
    }
    double push(double x) noexcept {
        constexpr double grid = 1073741824.0;
        x = std::floor(x * grid) / grid;
        sum_ += x - ring_[position_];
        ring_[position_] = x;
        position_ = position_ + 1 == ring_.size() ? 0 : position_ + 1;
        return sum_ / static_cast<double>(ring_.size());
    }

private:
    std::vector<double> ring_;
    double sum_ = 0.0;
    std::size_t position_ = 0;
};

// Finds peaks between the samples. What lies there depends on the filter that reconstructs the signal, and
// converters, encoders and meters use different ones, which disagree about everything close to half the
// sample rate. So three of them listen, from one as steep as in good converters to one as flat as in simple
// meters, and the highest value counts. Other filters are somewhere in between, and so is what they find.
class PeakFinder {
public:
    static constexpr int kReach = 63;                               // half the length of the steepest filter, at twice the sample rate
    static constexpr int kDelay = (kReach + 5) / 2;                 // frames until a peak is known, rounded up
    static constexpr float kMargin = 1.012f;                        // for what is left of the differences

    void reset() noexcept {
        steep_.reset();
        medium_.reset();
        flat_.reset();
        a_ = b_ = 0.0f;
    }
    // peaks[i] is the highest value around frame i - kDelay. For up to kChunk frames.
    void process(const float* in, int frames, float* peaks) noexcept {
        std::array<float, kPoints * kChunk> highest{};
        steep_.listen(in, frames, highest.data());
        medium_.listen(in, frames, highest.data());
        flat_.listen(in, frames, highest.data());
        for (int i = 0; i < frames; ++i) {
            float peak = 0.0f;
            for (int k = 0; k < kPoints; ++k) {
                // The real peak is the top of a parabola through the highest point and its neighbours.
                const float c = highest[static_cast<std::size_t>(kPoints * i + k)];
                float top = b_;
                if (b_ >= a_ && b_ >= c) {
                    const float bend = 2.0f * b_ - a_ - c;
                    if (bend > 1.0e-9f) top += (c - a_) * (c - a_) / (8.0f * bend);
                }
                peak = std::max(peak, top);
                a_ = b_;
                b_ = c;
            }
            peaks[i] = kMargin * peak;
        }
    }

private:
    static constexpr int kPoints = Upsampler<kReach>::kFactor;      // per frame

    template <int M>
    class Listener {
    public:
        void reset() noexcept { wait_.reset(); up_.reset(); }
        void listen(const float* in, int frames, float* highest) noexcept {
            std::array<float, kChunk> later;
            std::array<float, kPoints * kChunk> x;
            wait_.process(in, frames, later.data());
            up_.process(later.data(), frames, x.data());
            for (std::size_t k = 0; k < static_cast<std::size_t>(kPoints * frames); ++k) highest[k] = std::max(highest[k], std::abs(x[k]));
        }

    private:
        FixedDelay<(kReach - M) / 2> wait_;                         // a shorter filter would be earlier
        Upsampler<M> up_;
    };

    Listener<kReach> steep_;
    Listener<31> medium_;
    Listener<15> flat_;
    float a_ = 0.0f, b_ = 0.0f;                                     // the last two points
};

class Limiter final : public AudioEffect {
public:
    enum { kGain, kCeiling, kRelease, kAutoRelease, kTruePeak, kCount };

private:
    static constexpr double kLookaheadMs = 2.5;

    void start() override {
        const int ahead = std::max(16, framesFor(kLookaheadMs));
        delay_ = ahead + PeakFinder::kDelay + 2;
        left_.resize(delay_ + 2);
        right_.resize(delay_ + 2);
        lowest_.resize(ahead + 6);                  // the window of the means plus the uncertainty of the detector
        first_.resize(ahead / 2 + 1);
        second_.resize(ahead + 1 - ahead / 2);
        drive_.prepare(rate(), 10.0);
        ceiling_.prepare(rate(), 10.0);
        charge_ = coefficient(90.0);
        setLatency(delay_);
    }

    void clear() noexcept override {
        left_.clear();
        right_.clear();
        lowest_.reset();
        first_.reset();
        second_.reset();
        peakL_.reset();
        peakR_.reset();
        fast_ = slow_ = 0.0f;
        show(0, kQuietDb);
        show(1, kQuietDb);
    }

    void update(bool jump) noexcept override {
        const bool between = on(kTruePeak);
        if (between && !between_) {                 // what they remember is old
            peakL_.reset();
            peakR_.reset();
        }
        between_ = between;
        // Inside, the ceiling is 1.
        ceiling_.set(toGain(param(kCeiling)), jump);
        drive_.set(toGain(param(kGain) - param(kCeiling)), jump);
        fastRelease_ = coefficient(on(kAutoRelease) ? param(kRelease) * 0.3 : param(kRelease));
        slowRelease_ = coefficient(param(kRelease) * 4.0);
    }

    void render(const ProcessInfo& info, float* left, float* right) noexcept override {
        const bool automatic = on(kAutoRelease);
        float loudest = 0.0f, smallest = 1.0f, highest = 0.0f;
        inChunks(info.frames,
            [&](int) { drive_.tick(); ceiling_.tick(); },
            [&](int from, int count) {
                std::array<float, kChunk> l, r, peaksL{}, peaksR{};
                for (int i = 0; i < count; ++i) {
                    const float g = drive_.next();
                    l[idx(i)] = left[from + i] * g;
                    r[idx(i)] = right[from + i] * g;
                }
                if (between_) {
                    peakL_.process(l.data(), count, peaksL.data());
                    peakR_.process(r.data(), count, peaksR.data());
                }
                for (int i = 0; i < count; ++i) {
                    left_.push(l[idx(i)]);
                    right_.push(r[idx(i)]);
                    const float sample = std::max(std::abs(left_.at(PeakFinder::kDelay + 1)), std::abs(right_.at(PeakFinder::kDelay + 1)));
                    const float peak = std::max({sample, peaksL[idx(i)], peaksR[idx(i)]});
                    loudest = std::max(loudest, sample);

                    const float wanted = 1.0f - lowest_.push(peak > 1.0f ? 1.0f / peak : 1.0f);
                    fast_ = wanted > fast_ ? wanted : settle(fast_ + (wanted - fast_) * fastRelease_);
                    // Sustained limiting charges a slow release, so that it does not pump or distort.
                    slow_ = settle(slow_ + (fast_ - slow_) * (fast_ > slow_ ? charge_ : slowRelease_));
                    const float reduction = automatic ? std::max(fast_, slow_) : fast_;
                    const float gain = static_cast<float>(second_.push(first_.push(1.0 - static_cast<double>(reduction))));
                    smallest = std::min(smallest, gain);

                    // The clamp only catches the last bit of rounding.
                    const float top = ceiling_.next();
                    left[from + i] = std::clamp(left_.at(delay_ + 1) * gain, -1.0f, 1.0f) * top;
                    right[from + i] = std::clamp(right_.at(delay_ + 1) * gain, -1.0f, 1.0f) * top;
                    highest = std::max(highest, std::max(std::abs(left[from + i]), std::abs(right[from + i])));
                }
            });
        visuals.reductionDb.store(-toDb(smallest), std::memory_order_relaxed);
        show(0, std::max(kQuietDb, toDb(loudest * ceiling_.value())));
        show(1, std::max(kQuietDb, toDb(highest)));
    }

    static std::size_t idx(int i) noexcept { return static_cast<std::size_t>(i); }
    static float settle(float reduction) noexcept { return reduction < 1.0e-6f ? 0.0f : reduction; }

    dsp::DelayLine left_, right_;
    SlidingMinimum lowest_;
    RunningMean first_, second_;
    PeakFinder peakL_, peakR_;
    Control drive_, ceiling_;
    int delay_ = 0;
    bool between_ = false;                  // looks for peaks between the samples
    float fastRelease_ = 1.0f, slowRelease_ = 1.0f, charge_ = 1.0f;
    float fast_ = 0.0f, slow_ = 0.0f;       // reductions, 0 = none .. 1 = silence
};

}  // namespace

void addLimiter(std::vector<DeviceSpec>& list) {
    DeviceSpec s = makeSpec(DeviceKind::audioEffect, kDynamics, "limiter", "arrow-line-up", "Limiter", "限幅器",
        "Keeps the level below a ceiling, whatever comes in. Put it last on the master to avoid clipping and to make a mix louder: raise the gain until the "
        "reduction meter shows a few dB on the loudest parts.");
    using L = Limiter;
    Params p(s, L::kCount);
    p[L::kGain] = ParamSpec::db("gain", "Gain", "增益", -12, 36, 0).in("Limiter", "限幅").tip("Pushes the signal into the ceiling: louder and denser.");
    p[L::kCeiling] = ParamSpec::db("ceiling", "Ceiling", "上限", -24, 0, -0.3).in("Limiter", "限幅").tip("The output never gets louder than this.");
    p[L::kRelease] = ParamSpec::time("release", "Release", "释放", 5, 1000, 100).in("Limiter", "限幅").tip("Time to recover after a peak. Short is loud, long is clean.");
    p[L::kAutoRelease] = ParamSpec::toggle("auto_release", "Auto release", "自动释放", true).in("Limiter", "限幅").tip("Recovers quickly from single peaks and slowly from sustained loudness.");
    p[L::kTruePeak] = ParamSpec::toggle("true_peak", "True peak", "真峰值", true).in("Limiter", "限幅").tip("Also catches peaks between the samples, which would clip in converters and in MP3 files.");

    addPreset(s, "Safety", "保险", kDynamics, {});
    addPreset(s, "Streaming master", "流媒体母带", kDynamics, {{"gain", 3}, {"ceiling", -1}, {"release", 120}});
    addPreset(s, "Loud", "响亮", kDynamics, {{"gain", 7}, {"ceiling", -0.3}, {"release", 60}});
    addPreset(s, "Drum bus", "鼓组总线", kDynamics, {{"gain", 4}, {"ceiling", -0.5}, {"release", 25}, {"auto_release", 0}});
    addPreset(s, "Transparent", "通透", kDynamics, {{"gain", 2}, {"ceiling", -1}, {"release", 400}});
    addDevice<Limiter>(list, std::move(s));
}

}  // namespace bitlody::fx
