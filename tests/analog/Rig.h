#pragma once
// Drives an instrument the way the engine does: parameters and state first, then block after block with
// events at their exact frame. All times are in seconds from the first rendered frame.
#include "devices/Device.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace bitlody {
void addAnalogInstruments(std::vector<DeviceSpec>&);
}

namespace bitlody::testing {

inline const std::vector<DeviceSpec>& analogDevices() {
    static const std::vector<DeviceSpec> list = [] {
        std::vector<DeviceSpec> l;
        addAnalogInstruments(l);
        return l;
    }();
    return list;
}
inline const DeviceSpec& analogDevice(const std::string& type) {
    for (const auto& d : analogDevices())
        if (d.type == type) return d;
    throw std::runtime_error("no such device: " + type);
}

struct Audio {
    std::vector<float> left, right;
    double sampleRate = 48000.0;

    int frames() const noexcept { return static_cast<int>(left.size()); }
    std::vector<float> mono() const {
        std::vector<float> m(left.size());
        for (std::size_t i = 0; i < m.size(); ++i) m[i] = 0.5f * (left[i] + right[i]);
        return m;
    }
    double peak(double from = 0.0, double to = 1.0e9) const {
        double p = 0.0;
        for (std::size_t i = index(from); i < index(to); ++i) p = std::max({p, std::abs(static_cast<double>(left[i])), std::abs(static_cast<double>(right[i]))});
        return p;
    }
    double rms(double from = 0.0, double to = 1.0e9) const {
        double sum = 0.0;
        const std::size_t a = index(from), b = index(to);
        for (std::size_t i = a; i < b; ++i) sum += 0.5 * (static_cast<double>(left[i]) * left[i] + static_cast<double>(right[i]) * right[i]);
        return b > a ? std::sqrt(sum / static_cast<double>(b - a)) : 0.0;
    }
    // Largest difference between neighbouring samples.
    double jump(double from = 0.0, double to = 1.0e9) const {
        double j = 0.0;
        for (std::size_t i = std::max<std::size_t>(1, index(from)); i < index(to); ++i) j = std::max({j, std::abs(static_cast<double>(left[i]) - left[i - 1]), std::abs(static_cast<double>(right[i]) - right[i - 1])});
        return j;
    }
    bool finite() const {
        const auto ok = [](float x) { return std::isfinite(x); };
        return std::all_of(left.begin(), left.end(), ok) && std::all_of(right.begin(), right.end(), ok);
    }
    std::size_t index(double seconds) const { return static_cast<std::size_t>(std::clamp(seconds * sampleRate, 0.0, static_cast<double>(left.size()))); }
};

// First frame in which two renderings are not exactly the same, -1 when they are.
inline int firstDifference(const Audio& a, const Audio& b) {
    if (a.frames() != b.frames()) return 0;
    for (std::size_t i = 0; i < a.left.size(); ++i)
        if (a.left[i] != b.left[i] || a.right[i] != b.right[i]) return static_cast<int>(i);
    return -1;
}

inline double toDb(double linear) { return 20.0 * std::log10(std::max(linear, 1.0e-10)); }

class Rig {
public:
    explicit Rig(const std::string& type, const DevicePreset* preset = nullptr, double sampleRate = 48000.0)
        : spec(analogDevice(type)), device(spec.create()), sampleRate_(sampleRate) {
        info.sampleRate = sampleRate;
        device->prepare(sampleRate, 4096);
        const Device model = makeDevice(spec, preset ? preset : &defaults());
        for (const auto& [id, value] : model.params) set(id, value);
        if (!model.state->is_null()) device->setState(*model.state, host);
    }

    void set(const std::string& id, double value) {
        const int i = spec.paramIndex(id);
        if (i < 0) throw std::runtime_error("no such parameter: " + id);
        device->setParam(i, static_cast<float>(value));
    }
    void state(const Json& s) { device->setState(s, host); }
    // Forgets all sound and events and starts again at time 0.
    void restart() {
        device->reset();
        events_.clear();
        next_ = 0;
        now_ = 0;
        lastId_ = 0;
        info.beat = 0.0;
    }
    double now() const noexcept { return static_cast<double>(now_) / sampleRate_; }     // where render() goes on

    // ---- Schedule
    void event(double at, Event::Type type, int pitch = 0, double value = 0.0, std::uint32_t id = 0) {
        Event e;
        e.type = type;
        e.pitch = static_cast<std::uint8_t>(pitch);
        e.value = static_cast<float>(value);
        e.noteId = id;
        const auto frame = static_cast<std::int64_t>(std::llround(at * sampleRate_));
        const auto after = std::upper_bound(events_.begin(), events_.end(), frame, [](std::int64_t f, const auto& x) { return f < x.first; });
        events_.insert(after, {frame, e});
    }
    void on(double at, int pitch, int velocity = 100) { event(at, Event::Type::noteOn, pitch, velocity / 127.0, ++lastId_); }
    void off(double at, int pitch) { event(at, Event::Type::noteOff, pitch); }
    void note(double at, double length, int pitch, int velocity = 100) {
        event(at, Event::Type::noteOn, pitch, velocity / 127.0, ++lastId_);
        event(at + length, Event::Type::noteOff, pitch, 0.0, lastId_);
    }
    void chord(double at, double length, const std::vector<int>& pitches, int velocity = 100) {
        for (const int p : pitches) note(at, length, p, velocity);
    }
    void control(double at, int number, double value) { event(at, Event::Type::control, number, value); }
    void bend(double at, double value) { event(at, Event::Type::pitchBend, 0, value); }

    Audio render(double seconds, int block = 512) { return renderFrames(static_cast<int>(std::llround(seconds * sampleRate_)), block); }
    Audio renderFrames(int frames, int block = 512) {
        Audio out;
        out.sampleRate = sampleRate_;
        out.left.assign(static_cast<std::size_t>(frames), 123.0f);      // instruments must overwrite what is there
        out.right.assign(static_cast<std::size_t>(frames), 123.0f);
        for (int at = 0; at < frames; at += block) {
            const int n = std::min(block, frames - at);
            buffer_.clear();
            while (next_ < events_.size() && events_[next_].first < now_ + n) {
                Event e = events_[next_++].second;
                e.frame = static_cast<std::int32_t>(std::max<std::int64_t>(0, events_[next_ - 1].first - now_));
                buffer_.add(e);
            }
            info.frames = n;
            process(out.left.data() + at, out.right.data() + at);
            now_ += n;
            info.beat += n * info.bpm / (60.0 * sampleRate_);
        }
        return out;
    }

    static const DevicePreset& defaults() {
        static const DevicePreset none;
        return none;
    }

    const DeviceSpec& spec;
    std::unique_ptr<DeviceProcessor> device;
    DeviceHost host;
    ProcessInfo info;
    int allocations = 0;        // counted by process() while rendering

private:
    void process(float* left, float* right);

    double sampleRate_;
    std::vector<std::pair<std::int64_t, Event>> events_;
    std::size_t next_ = 0;
    std::int64_t now_ = 0;
    std::uint32_t lastId_ = 0;
    EventBuffer buffer_;
};

}  // namespace bitlody::testing
