#pragma once
// Runs effects outside the engine: a Rig owns one device and feeds it blocks as the engine would.
#include "devices/Device.h"
#include "dsp/Oscillator.h"
#include "support/NoAlloc.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace bitlody {
void addAudioEffects(std::vector<DeviceSpec>&);
void addNoteEffects(std::vector<DeviceSpec>&);
}  // namespace bitlody

namespace bitlody::testing {

inline const std::vector<DeviceSpec>& allEffects() {
    static const std::vector<DeviceSpec> list = [] {
        std::vector<DeviceSpec> l;
        addNoteEffects(l);
        addAudioEffects(l);
        return l;
    }();
    return list;
}
inline const DeviceSpec& specOf(const std::string& type) {
    for (const auto& s : allEffects())
        if (s.type == type) return s;
    throw std::runtime_error("no effect called " + type);
}

struct Stereo {
    std::vector<float> l, r;
    Stereo() = default;
    explicit Stereo(std::size_t frames) : l(frames, 0.0f), r(frames, 0.0f) {}
    Stereo(std::vector<float> left, std::vector<float> right) : l(std::move(left)), r(std::move(right)) {}
    std::size_t size() const { return l.size(); }
};

using ParamValues = std::map<std::string, double>;

class Rig {
public:
    explicit Rig(const std::string& type, const ParamValues& values = {}, double sampleRate = 48000.0, const Json& state = nullptr) : spec(specOf(type)), device(spec.create()) {
        info.sampleRate = sampleRate;
        info.bpm = 120.0;
        device->prepare(sampleRate, 4096);
        if (!state.is_null()) device->setState(state, {});
        for (const auto& p : spec.params) set(p.id, p.def);
        for (const auto& [id, value] : values) set(id, value);
    }

    void set(const std::string& id, double value) {
        const int i = spec.paramIndex(id);
        if (i < 0) throw std::runtime_error(spec.type + " has no parameter " + id);
        device->setParam(i, static_cast<float>(value));
    }

    // Processes in place. Advances the song position while info.playing is set.
    void run(float* left, float* right, int frames, int block = 256, const Stereo* sidechain = nullptr) {
        for (int at = 0; at < frames;) {
            info.frames = std::min(block, frames - at);
            info.sidechainL = sidechain ? sidechain->l.data() + at : nullptr;
            info.sidechainR = sidechain ? sidechain->r.data() + at : nullptr;
            events.clear();
            device->process(info, events, left + at, right + at);
            if (info.playing) info.beat += info.frames * info.bpm / (60.0 * info.sampleRate);
            at += info.frames;
        }
    }
    Stereo run(Stereo signal, int block = 256, const Stereo* sidechain = nullptr) {
        run(signal.l.data(), signal.r.data(), static_cast<int>(signal.size()), block, sidechain);
        return signal;
    }

    const DeviceSpec& spec;
    std::unique_ptr<DeviceProcessor> device;
    ProcessInfo info;
    EventBuffer events;
};

// ----------------------------------------------------------------------------------------- signals
inline std::vector<float> sine(double hz, double amplitude, std::size_t frames, double sampleRate = 48000.0, double phase = 0.0) {
    std::vector<float> x(frames);
    for (std::size_t i = 0; i < frames; ++i) x[i] = static_cast<float>(amplitude * std::sin(2.0 * std::numbers::pi * (hz * static_cast<double>(i) / sampleRate + phase)));
    return x;
}
inline Stereo stereoSine(double hz, double amplitude, std::size_t frames, double sampleRate = 48000.0) {
    const auto x = sine(hz, amplitude, frames, sampleRate);
    return {x, x};
}
inline std::vector<float> noise(double amplitude, std::size_t frames, std::uint32_t seed = 1) {
    std::vector<float> x(frames);
    std::uint32_t s = seed * 2654435761u + 1u;
    for (auto& v : x) {
        s ^= s << 13; s ^= s >> 17; s ^= s << 5;
        v = static_cast<float>(amplitude * (static_cast<double>(s) / 2147483648.0 - 1.0));
    }
    return x;
}
inline Stereo stereoNoise(double amplitude, std::size_t frames, std::uint32_t seed = 1) { return {noise(amplitude, frames, seed), noise(amplitude, frames, seed + 77)}; }
inline Stereo impulse(std::size_t frames, std::size_t at = 0, float amplitude = 1.0f) {
    Stereo s(frames);
    s.l[at] = s.r[at] = amplitude;
    return s;
}

// ------------------------------------------------------------------------------------ measurements
inline double toDecibel(double x) { return 20.0 * std::log10(std::max(1.0e-12, std::abs(x))); }
inline double peak(const std::vector<float>& x, std::size_t from = 0, std::size_t to = SIZE_MAX) {
    double p = 0.0;
    for (std::size_t i = from; i < std::min(to, x.size()); ++i) p = std::max(p, static_cast<double>(std::abs(x[i])));
    return p;
}
inline double rms(const std::vector<float>& x, std::size_t from = 0, std::size_t to = SIZE_MAX) {
    double sum = 0.0;
    to = std::min(to, x.size());
    for (std::size_t i = from; i < to; ++i) sum += static_cast<double>(x[i]) * x[i];
    return std::sqrt(sum / static_cast<double>(std::max<std::size_t>(1, to - from)));
}
// Largest difference between a signal and a reference that is delayed by `delay` frames.
inline double difference(const std::vector<float>& out, const std::vector<float>& reference, std::size_t delay = 0) {
    double d = 0.0;
    for (std::size_t i = delay; i < out.size(); ++i) d = std::max(d, std::abs(static_cast<double>(out[i]) - reference[i - delay]));
    return d;
}
// Complex amplitude of a frequency in a stretch of a signal (Hann window). |tone| of a sine is its amplitude.
inline std::complex<double> tone(const std::vector<float>& x, double hz, double sampleRate, std::size_t from = 0, std::size_t to = SIZE_MAX) {
    to = std::min(to, x.size());
    const double n = static_cast<double>(to - from), w = 2.0 * std::numbers::pi * hz / sampleRate;
    std::complex<double> sum = 0.0;
    double weight = 0.0;
    for (std::size_t i = from; i < to; ++i) {
        const double window = 0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * (static_cast<double>(i - from) + 0.5) / n);
        sum += window * x[i] * std::polar(1.0, -w * static_cast<double>(i));
        weight += window;
    }
    return 2.0 * sum / weight;
}
inline bool allFinite(const std::vector<float>& x) {
    return std::all_of(x.begin(), x.end(), [](float v) { return std::isfinite(v); });
}
// Response of a linear device in dB at a frequency, from its impulse response.
inline double responseDb(const std::vector<float>& impulseResponse, double hz, double sampleRate) {
    std::complex<double> sum = 0.0;
    for (std::size_t i = 0; i < impulseResponse.size(); ++i) sum += static_cast<double>(impulseResponse[i]) * std::polar(1.0, -2.0 * std::numbers::pi * hz * static_cast<double>(i) / sampleRate);
    return toDecibel(std::abs(sum));
}

}  // namespace bitlody::testing
