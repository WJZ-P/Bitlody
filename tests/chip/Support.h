#pragma once
// Plays device specs without an engine and measures the result. Rendering throws when a device
// allocates memory on the audio thread, so every test checks that as well.
#include "devices/Device.h"
#include "dsp/Filters.h"
#include "support/NoAlloc.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <memory>
#include <numbers>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::testing {

inline constexpr double kRate = 48000.0;

struct Stereo {
    std::vector<float> left, right;
    std::size_t size() const { return left.size(); }
};

// Plays notes given at absolute times and keeps its position between calls of run().
class Player {
public:
    explicit Player(const DeviceSpec& spec, const DevicePreset* preset = nullptr, double sampleRate = kRate) : spec_(spec), rate_(sampleRate), device_(spec.create()) {
        host_.report = [this](const std::string& m) { reports.push_back(m); };
        for (std::size_t i = 0; i < spec.params.size(); ++i) device_->setParam(static_cast<int>(i), static_cast<float>(spec.params[i].def));
        if (preset) {
            for (const auto& [id, value] : preset->params) set(id, value);
            if (!preset->state.is_null()) state(preset->state);
        }
        device_->prepare(sampleRate, 2048);
    }
    // With some parameters changed from their defaults.
    Player(const DeviceSpec& spec, std::initializer_list<std::pair<const char*, double>> values, double sampleRate = kRate) : Player(spec, nullptr, sampleRate) {
        for (const auto& [id, value] : values) set(id, value);
        device_->reset();                       // takes them over at once
    }
    Player(const Player&) = delete;             // the host refers to this object
    Player& operator=(const Player&) = delete;

    void set(const std::string& id, double value) {
        const int i = spec_.paramIndex(id);
        if (i < 0) throw std::runtime_error("no parameter " + id);
        onAudioThread([&] { device_->setParam(i, static_cast<float>(value)); });
    }
    void state(const Json& s) { device_->setState(s, host_); }
    DeviceHost& host() { return host_; }

    // ---- Events at absolute times in seconds
    void event(Event::Type type, int number, float value, double seconds, std::uint32_t id = 0) {
        Event e;
        e.type = type;
        e.pitch = static_cast<std::uint8_t>(number);
        e.value = value;
        e.noteId = id;
        waiting_.push_back({static_cast<std::int64_t>(std::llround(seconds * rate_)), e});
    }
    void control(int number, double value, double seconds) { event(Event::Type::control, number, static_cast<float>(value), seconds); }
    void bend(double value, double seconds) { event(Event::Type::pitchBend, 0, static_cast<float>(value), seconds); }
    void note(int pitch, double start, double length, int velocity = 100) {
        const auto id = ++lastId_;
        event(Event::Type::noteOn, pitch, static_cast<float>(velocity) / 127.0f, start, id);
        event(Event::Type::noteOff, pitch, 0.0f, start + length, id);
    }
    void chord(const std::vector<int>& pitches, double start, double length, int velocity = 100) {
        for (const int p : pitches) note(p, start, length, velocity);
    }

    // Renders from the current position to `seconds` (absolute). `block` returns the length of the next block.
    Stereo run(double seconds, const std::function<int()>& block = [] { return 512; }) {
        std::stable_sort(waiting_.begin(), waiting_.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        const auto end = static_cast<std::int64_t>(std::llround(seconds * rate_));
        Stereo out;
        std::size_t next = 0;
        while (position_ < end) {
            const int frames = static_cast<int>(std::min<std::int64_t>(std::clamp(block(), 1, 2048), end - position_));
            events_->clear();
            for (; next < waiting_.size() && waiting_[next].first < position_ + frames; ++next) {
                Event e = waiting_[next].second;
                e.frame = static_cast<std::int32_t>(std::max<std::int64_t>(0, waiting_[next].first - position_));
                events_->add(e);
            }
            const auto at = out.left.size();
            out.left.resize(at + static_cast<std::size_t>(frames), 9.0f);       // must be overwritten
            out.right.resize(at + static_cast<std::size_t>(frames), 9.0f);
            ProcessInfo info;
            info.frames = frames;
            info.sampleRate = rate_;
            info.bpm = bpm;
            onAudioThread([&] { device_->process(info, *events_, out.left.data() + at, out.right.data() + at); });
            position_ += frames;
        }
        waiting_.erase(waiting_.begin(), waiting_.begin() + static_cast<std::ptrdiff_t>(next));
        return out;
    }

    DeviceProcessor& device() { return *device_; }
    double now() const { return static_cast<double>(position_) / rate_; }
    double bpm = 120.0;
    std::vector<std::string> reports;

private:
    template <class F>
    static void onAudioThread(F&& f) {
        int count = 0;
        {
            const NoAllocScope guard;
            f();
            count = guard.count();
        }
        if (count != 0) throw std::runtime_error("the device allocated or freed memory on the audio thread");
    }

    const DeviceSpec& spec_;
    double rate_;
    std::unique_ptr<DeviceProcessor> device_;
    DeviceHost host_;
    std::vector<std::pair<std::int64_t, Event>> waiting_;
    std::unique_ptr<EventBuffer> events_ = std::make_unique<EventBuffer>();
    std::int64_t position_ = 0;
    std::uint32_t lastId_ = 0;
};

// Varying block lengths, always the same series.
inline std::function<int()> irregularBlocks() {
    return [i = 0]() mutable {
        static constexpr int kSizes[] = {1, 17, 256, 64, 3, 511, 1024, 128, 33, 2048, 7, 480};
        return kSizes[i++ % 12];
    };
}

// ------------------------------------------------------------------------------------ measurements
inline std::vector<float> mono(const Stereo& s) {
    std::vector<float> m(s.size());
    for (std::size_t i = 0; i < m.size(); ++i) m[i] = 0.5f * (s.left[i] + s.right[i]);
    return m;
}
inline std::vector<float> cut(const std::vector<float>& x, double from, double to, double rate = kRate) {
    const auto a = std::min(x.size(), static_cast<std::size_t>(from * rate)), b = std::min(x.size(), static_cast<std::size_t>(to * rate));
    return {x.begin() + static_cast<std::ptrdiff_t>(a), x.begin() + static_cast<std::ptrdiff_t>(b)};
}
inline double peakOf(const std::vector<float>& x) {
    double p = 0.0;
    for (const float v : x) p = std::max(p, static_cast<double>(std::abs(v)));
    return p;
}
inline double peakOf(const Stereo& s) { return std::max(peakOf(s.left), peakOf(s.right)); }
inline double rmsOf(const std::vector<float>& x) {
    double sum = 0.0;
    for (const float v : x) sum += static_cast<double>(v) * v;
    return std::sqrt(sum / static_cast<double>(std::max<std::size_t>(1, x.size())));
}
inline double toDb(double gain) { return 20.0 * std::log10(std::max(1.0e-9, gain)); }
// Neither infinite nor NaN nor denormal: numbers near 1e-40 make CPUs slow.
inline bool allNormal(const Stereo& s) {
    const auto good = [](float v) { return v == 0.0f || std::isnormal(v); };
    return std::all_of(s.left.begin(), s.left.end(), good) && std::all_of(s.right.begin(), s.right.end(), good);
}
inline double largestDifference(const Stereo& a, const Stereo& b) {
    double d = a.size() == b.size() ? 0.0 : 1.0e9;
    for (std::size_t i = 0; i < std::min(a.size(), b.size()); ++i) d = std::max({d, static_cast<double>(std::abs(a.left[i] - b.left[i])), static_cast<double>(std::abs(a.right[i] - b.right[i]))});
    return d;
}
// Largest difference between neighbouring samples.
inline double largestJump(const std::vector<float>& x) {
    double j = 0.0;
    for (std::size_t i = 1; i < x.size(); ++i) j = std::max(j, static_cast<double>(std::abs(x[i] - x[i - 1])));
    return j;
}

// Amplitude of the partial at `hz` (Hann window).
inline double partial(const std::vector<float>& x, double hz, double rate = kRate) {
    const double w = 2.0 * std::numbers::pi * hz / rate, h = 2.0 * std::numbers::pi / static_cast<double>(x.size());
    double re = 0.0, im = 0.0;
    for (std::size_t i = 0; i < x.size(); ++i) {
        const double t = static_cast<double>(i), v = x[i] * (0.5 - 0.5 * std::cos(h * t));
        re += v * std::cos(w * t);
        im += v * std::sin(w * t);
    }
    return 4.0 * std::hypot(re, im) / static_cast<double>(x.size());
}
// Frequency of the strongest partial within `cents` of `hz`.
inline double partialNear(const std::vector<float>& x, double hz, double cents = 60.0, double rate = kRate) {
    double best = hz, step = cents;
    while (step > 0.05) {
        double bestLevel = -1.0, bestHz = best;
        for (int i = -4; i <= 4; ++i) {
            const double f = best * std::exp2(step * i / 4.0 / 1200.0), level = partial(x, f, rate);
            if (level > bestLevel) { bestLevel = level; bestHz = f; }
        }
        best = bestHz;
        step *= 0.4;
    }
    return best;
}
// Which of the frequencies is the loudest.
inline int strongestOf(const std::vector<float>& x, const std::vector<double>& hz, double rate = kRate) {
    int best = 0;
    double level = -1.0;
    for (std::size_t i = 0; i < hz.size(); ++i)
        if (const double l = partial(x, hz[i], rate); l > level) { level = l; best = static_cast<int>(i); }
    return best;
}
inline double centsBetween(double a, double b) { return 1200.0 * std::log2(a / b); }
// Loudest moment of what is left above 10 kHz: a click shows up there, a smooth sound does not.
inline double clickiness(const std::vector<float>& x, double rate = kRate) {
    dsp::Biquad a, b;
    a.design(dsp::Biquad::Type::highpass, 10000.0, 0.54, 0.0, rate);
    b.design(dsp::Biquad::Type::highpass, 10000.0, 1.31, 0.0, rate);
    double peak = 0.0;
    for (const float v : x) peak = std::max(peak, static_cast<double>(std::abs(b.process(a.process(v - x.front())))));     // the cut at the front is no click
    return peak;
}
inline double hzOf(double pitch) { return 440.0 * std::exp2((pitch - 69.0) / 12.0); }

// Energy of everything that is not a harmonic of `hz` relative to the harmonics, in dB. `x` should hold
// a whole number of periods, or the edges count as well.
inline double nonHarmonicDb(const std::vector<float>& x, double hz, double rate = kRate) {
    double harmonic = 0.0;
    std::vector<float> rest = x;
    for (int k = 1; k * hz < 0.5 * rate; ++k) {
        const double w = 2.0 * std::numbers::pi * k * hz / rate;
        double cc = 0.0, ss = 0.0;
        for (std::size_t i = 0; i < rest.size(); ++i) {
            const double t = w * static_cast<double>(i);
            cc += rest[i] * std::cos(t);
            ss += rest[i] * std::sin(t);
        }
        cc *= 2.0 / static_cast<double>(rest.size());
        ss *= 2.0 / static_cast<double>(rest.size());
        for (std::size_t i = 0; i < rest.size(); ++i) {
            const double t = w * static_cast<double>(i);
            rest[i] -= static_cast<float>(cc * std::cos(t) + ss * std::sin(t));
        }
        harmonic += 0.5 * (cc * cc + ss * ss);
    }
    const double r = rmsOf(rest);
    return 10.0 * std::log10(std::max(1.0e-18, r * r) / std::max(1.0e-18, harmonic));
}

}  // namespace bitlody::testing
