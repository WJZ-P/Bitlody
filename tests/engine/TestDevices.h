#pragma once
// Small deterministic devices for the engine tests. Their output shows directly what the engine did, so
// most tests simply look at the rendered audio.
#include "devices/Device.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bitlody::testing {

// ------------------------------------------------------------------------------------ instruments
// One sample of height `velocity` at every note-on: shows where notes start, to the sample.
class Impulse final : public DeviceProcessor {
public:
    void prepare(double, int) override {}
    void setParam(int, float) override {}
    void reset() noexcept override {}
    void process(const ProcessInfo& info, EventBuffer& events, float* l, float* r) noexcept override {
        std::fill_n(l, info.frames, 0.0f);
        std::fill_n(r, info.frames, 0.0f);
        for (const Event& e : events)
            if (e.type == Event::Type::noteOn) l[e.frame] = r[e.frame] += e.value;
    }
};

// Plays the number of keys that are down as a constant level (1 key = 0.125): shows note lengths and
// hanging notes. Pitch bend is added on the left side only.
class Hold final : public DeviceProcessor {
public:
    void prepare(double, int) override {}
    void setParam(int, float) override {}
    void reset() noexcept override { down_ = 0; bend_ = 0.0f; }
    void process(const ProcessInfo& info, EventBuffer& events, float* l, float* r) noexcept override {
        int at = 0;
        const auto fill = [&](int to) {
            for (; at < to; ++at) {
                r[at] = 0.125f * static_cast<float>(down_);
                l[at] = r[at] + bend_;
            }
        };
        for (const Event& e : events) {
            fill(e.frame);
            if (e.type == Event::Type::noteOn) ++down_;
            else if (e.type == Event::Type::noteOff) --down_;
            else if (e.type == Event::Type::allNotesOff || e.type == Event::Type::allSoundOff) down_ = 0;
            else if (e.type == Event::Type::pitchBend) bend_ = e.value;
        }
        fill(info.frames);
    }

private:
    int down_ = 0;
    float bend_ = 0.0f;
};

// A plain polyphonic sine synth with a short envelope and one smoothed parameter: does real work and
// reacts to everything, for comparisons and for measuring.
class Tone final : public DeviceProcessor {
public:
    void prepare(double sampleRate, int) override {
        rate_ = sampleRate;
        level_.prepare(sampleRate, 10.0);
        reset();
    }
    void setParam(int index, float value) override {
        if (index == 0) level_.set(static_cast<float>(dbToGain(value)));
        else partials_ = static_cast<int>(value);
    }
    void reset() noexcept override {
        for (auto& v : voices_) v = {};
        level_.snap();
    }
    void process(const ProcessInfo& info, EventBuffer& events, float* l, float* r) noexcept override {
        int at = 0;
        for (const Event& e : events) {
            render(l, r, at, e.frame);
            at = e.frame;
            handle(e);
        }
        render(l, r, at, info.frames);
    }
    double tailSeconds() const noexcept override { return 0.1; }

private:
    struct Voice { double phase = 0, step = 0; float level = 0, target = 0; int pitch = -1; std::uint32_t id = 0; };
    void handle(const Event& e) noexcept {
        if (e.type == Event::Type::noteOn) {
            Voice* best = &voices_[0];
            for (auto& v : voices_)
                if (v.level < best->level) best = &v;
            *best = {0.0, 440.0 * std::exp2((e.pitch - 69) / 12.0) / rate_, 0.0f, 0.2f * e.value, e.pitch, e.noteId};
        } else if (e.type == Event::Type::noteOff) {
            for (auto& v : voices_)
                if (v.pitch == e.pitch && v.id == e.noteId) { v.target = 0.0f; v.pitch = -1; break; }
        } else if (e.type == Event::Type::allNotesOff || e.type == Event::Type::allSoundOff) {
            for (auto& v : voices_) { v.target = 0.0f; v.pitch = -1; }
        }
    }
    void render(float* l, float* r, int from, int to) noexcept {
        for (int i = from; i < to; ++i) {
            float sum = 0.0f;
            for (auto& v : voices_) {
                if (v.level < 1.0e-6f && v.target == 0.0f) { v.level = 0.0f; continue; }
                v.level += (v.target - v.level) * 0.005f;
                for (int p = 1; p <= partials_; ++p) sum += v.level * static_cast<float>(std::sin(2.0 * std::numbers::pi * v.phase * p)) / static_cast<float>(p);
                v.phase += v.step;
                v.phase -= std::floor(v.phase);
            }
            l[i] = r[i] = sum * level_.next();
        }
    }
    double rate_ = 48000.0;
    int partials_ = 1;
    Smoothed level_;
    std::array<Voice, 16> voices_;
};

// Counts what arrives, for stress tests: every note-on must get its note-off.
struct NoteCounts {
    std::atomic<int> ons{0}, offs{0}, wrongOffs{0};
    void reset() { ons = offs = wrongOffs = 0; }
};
inline NoteCounts& noteCounts() { static NoteCounts counts; return counts; }

class Counter final : public DeviceProcessor {
public:
    void prepare(double, int) override {}
    void setParam(int, float) override {}
    void reset() noexcept override {}
    void process(const ProcessInfo& info, EventBuffer& events, float* l, float* r) noexcept override {
        for (const Event& e : events) {
            int& down = down_[e.pitch & 127u];
            if (e.type == Event::Type::noteOn) { ++down; ++noteCounts().ons; }
            if (e.type == Event::Type::noteOff) { ++noteCounts().offs; if (--down < 0) { ++noteCounts().wrongOffs; down = 0; } }
        }
        int total = 0;
        for (const int d : down_) total += d;
        std::fill_n(l, info.frames, static_cast<float>(total) * 0.01f);
        std::fill_n(r, info.frames, static_cast<float>(total) * 0.01f);
    }
private:
    std::array<int, 128> down_{};
};

// ---------------------------------------------------------------------------------------- effects
// Gain in dB without smoothing: shows when a parameter changes, to the sample.
class Gain final : public DeviceProcessor {
public:
    void prepare(double, int) override {}
    void setParam(int, float value) override { gain_ = static_cast<float>(dbToGain(value)); }
    void reset() noexcept override {}
    void process(const ProcessInfo& info, EventBuffer&, float* l, float* r) noexcept override {
        for (int i = 0; i < info.frames; ++i) { l[i] *= gain_; r[i] *= gain_; }
    }
private:
    float gain_ = 1.0f;
};

// Delays by a number of frames and reports that as latency, like a plug-in with look-ahead.
class Latent final : public DeviceProcessor {
public:
    void prepare(double, int) override { reset(); }
    void setParam(int, float value) override { frames_ = static_cast<int>(value); }
    void reset() noexcept override { l_.fill(0.0f); r_.fill(0.0f); }
    void process(const ProcessInfo& info, EventBuffer&, float* l, float* r) noexcept override {
        const auto n = static_cast<std::size_t>(frames_.load());
        for (int i = 0; i < info.frames; ++i) {
            l_[at_] = l[i];
            r_[at_] = r[i];
            l[i] = l_[(at_ - n) & (l_.size() - 1)];
            r[i] = r_[(at_ - n) & (r_.size() - 1)];
            at_ = (at_ + 1) & (l_.size() - 1);
        }
    }
    int latency() const noexcept override { return frames_; }
private:
    std::atomic<int> frames_{0};
    std::array<float, 16384> l_{}, r_{};
    std::size_t at_ = 0;
};

// Puts the sidechain on the right side, or -1 when there is none. The input stays on the left side.
class Listen final : public DeviceProcessor {
public:
    void prepare(double, int) override {}
    void setParam(int, float) override {}
    void reset() noexcept override {}
    void process(const ProcessInfo& info, EventBuffer&, float*, float* r) noexcept override {
        for (int i = 0; i < info.frames; ++i) r[i] = info.sidechainR != nullptr ? info.sidechainR[i] : -1.0f;
    }
};

// Writes the song position into the audio: left = beats at the first frame of each call, right = bpm / 1000.
class Position final : public DeviceProcessor {
public:
    void prepare(double, int) override {}
    void setParam(int, float) override {}
    void reset() noexcept override {}
    void process(const ProcessInfo& info, EventBuffer&, float* l, float* r) noexcept override {
        for (int i = 0; i < info.frames; ++i) {
            l[i] = static_cast<float>(info.beat);
            r[i] = static_cast<float>(info.bpm / 1000.0);
        }
    }
};

// Goes wrong when told to.
class Broken final : public DeviceProcessor {
public:
    void prepare(double, int) override {}
    void setParam(int, float value) override { mode_ = static_cast<int>(value); }
    void reset() noexcept override { ++resets; }
    void process(const ProcessInfo& info, EventBuffer&, float* l, float* r) noexcept override {
        if (mode_ == 1) l[info.frames / 2] = std::numeric_limits<float>::quiet_NaN();
        if (mode_ == 2) r[0] = std::numeric_limits<float>::infinity();
        if (mode_ == 3) l[0] = 1.0e9f;
    }
    static inline std::atomic<int> resets{0};
private:
    int mode_ = 0;
};

// ----------------------------------------------------------------------------------- note effects
// Moves every note up by some semitones.
class Transpose final : public DeviceProcessor {
public:
    void prepare(double, int) override {}
    void setParam(int, float value) override { steps_ = static_cast<int>(value); }
    void reset() noexcept override {}
    void process(const ProcessInfo&, EventBuffer& events, float*, float*) noexcept override {
        for (int i = 0; i < events.size(); ++i)
            if (events[i].type == Event::Type::noteOn || events[i].type == Event::Type::noteOff) events[i].pitch = static_cast<std::uint8_t>(std::clamp(events[i].pitch + steps_, 0, 127));
    }
private:
    int steps_ = 0;
};

// Plays the pitch of each note-on as a level (pitch / 1000) until the next one.
class PitchMeter final : public DeviceProcessor {
public:
    void prepare(double, int) override {}
    void setParam(int, float) override {}
    void reset() noexcept override { level_ = 0.0f; }
    void process(const ProcessInfo& info, EventBuffer& events, float* l, float* r) noexcept override {
        int at = 0;
        for (const Event& e : events) {
            for (; at < e.frame; ++at) l[at] = r[at] = level_;
            if (e.type == Event::Type::noteOn) level_ = static_cast<float>(e.pitch) / 1000.0f;
            else if (e.type == Event::Type::noteOff || e.type == Event::Type::allNotesOff) level_ = 0.0f;
        }
        for (; at < info.frames; ++at) l[at] = r[at] = level_;
    }
private:
    float level_ = 0.0f;
};

// Remembers its state, to check loading: plays state["level"] as a constant.
class Stateful final : public DeviceProcessor {
public:
    void prepare(double, int) override {}
    void setParam(int, float) override {}
    void setState(const Json& state, const DeviceHost& host) override {
        if (state.is_object() && state.contains("sample")) {
            const auto id = MediaId::parse(state["sample"].get<std::string>());
            const auto audio = id && host.loadMedia ? host.loadMedia(*id) : nullptr;
            if (audio == nullptr && host.report) host.report("sample not found");
            level_ = audio != nullptr ? audio->channel(0)[0] : 0.0f;
        } else {
            level_ = state.is_object() && state.contains("level") ? state["level"].get<float>() : 0.0f;
        }
    }
    void reset() noexcept override {}
    void process(const ProcessInfo& info, EventBuffer&, float* l, float* r) noexcept override {
        const float v = level_;
        std::fill_n(l, info.frames, v);
        std::fill_n(r, info.frames, v);
    }
private:
    std::atomic<float> level_{0.0f};
};

template <class T>
DeviceSpec spec(std::string type, DeviceKind kind, std::vector<ParamSpec> params = {}) {
    DeviceSpec s;
    s.type = s.name = std::move(type);
    s.kind = kind;
    s.params = std::move(params);
    s.create = [] { return std::make_unique<T>(); };
    return s;
}

inline const std::vector<DeviceSpec>& testDevices() {
    static const std::vector<DeviceSpec> all = {
        spec<Impulse>("impulse", DeviceKind::instrument),
        spec<Hold>("hold", DeviceKind::instrument),
        spec<Tone>("tone", DeviceKind::instrument, {ParamSpec::db("level", "Level", "电平", -96, 12, 0), ParamSpec::whole("partials", "Partials", "谐波", 1, 32, 1)}),
        spec<Counter>("counter", DeviceKind::instrument),
        spec<PitchMeter>("pitch_meter", DeviceKind::instrument),
        spec<Stateful>("stateful", DeviceKind::instrument),
        spec<Gain>("gain", DeviceKind::audioEffect, {ParamSpec::db("gain", "Gain", "增益", -96, 24, 0)}),
        spec<Latent>("latent", DeviceKind::audioEffect, {ParamSpec::whole("frames", "Frames", "采样", 0, 16000, 0)}),
        spec<Listen>("listen", DeviceKind::audioEffect),
        spec<Position>("position", DeviceKind::audioEffect),
        spec<Broken>("broken", DeviceKind::audioEffect, {ParamSpec::whole("mode", "Mode", "模式", 0, 3, 0)}),
        spec<Transpose>("transpose", DeviceKind::noteEffect, {ParamSpec::whole("steps", "Steps", "半音", -24, 24, 0)}),
    };
    return all;
}

inline const DeviceSpec& testDevice(std::string_view type) {
    for (const auto& s : testDevices())
        if (s.type == type) return s;
    throw std::runtime_error("no test device " + std::string(type));
}

// ------------------------------------------------------------------------------------ song makers
inline Note note(double beat, double length, int pitch = 60, int velocity = 127) {
    Note n;
    n.pitch = static_cast<std::uint8_t>(pitch);
    n.velocity = static_cast<std::uint8_t>(velocity);
    n.start = beatsToTicks(beat);
    n.length = beatsToTicks(length);
    return n;
}

inline TrackId addTrack(Project& p, TrackType type = TrackType::instrument, const std::string& name = "Track") {
    Track t;
    t.id = p.makeId<TrackId>();
    t.type = type;
    t.name = name;
    p.tracks.emplace_back(std::move(t));
    return p.tracks.back()->id;
}

inline DeviceId addDevice(Project& p, TrackId track, const std::string& type, std::map<std::string, double> params = {}, Json state = {}) {
    Device d = makeDevice(testDevice(type));
    d.id = p.makeId<DeviceId>();
    for (const auto& [id, value] : params) d.params[id] = value;
    if (!state.is_null()) d.state = Cow<Json>(std::move(state));
    p.editTrack(track)->devices.emplace_back(std::move(d));
    return p.findTrack(track)->devices.back()->id;
}

inline ClipId addMidiClip(Project& p, TrackId track, double beat, double length, std::vector<Note> notes) {
    Clip c;
    c.id = p.makeId<ClipId>();
    c.start = beatsToTicks(beat);
    c.length = beatsToTicks(length);
    p.editTrack(track)->clips.emplace_back(c);
    p.editMidi(c.id, [&](MidiContent& m) { m.notes = std::move(notes); });
    return c.id;
}

// An instrument track with one clip.
inline TrackId addPart(Project& p, const std::string& instrument, std::vector<Note> notes, double clipLength = 64) {
    const TrackId t = addTrack(p, TrackType::instrument, instrument);
    addDevice(p, t, instrument);
    if (!notes.empty()) addMidiClip(p, t, 0, clipLength, std::move(notes));
    return t;
}

}  // namespace bitlody::testing
