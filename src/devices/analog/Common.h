#pragma once
// What the instruments of this folder have in common: a clock that keeps the sound independent of the
// block size of the host, parameters that move smoothly, and the MIDI controllers all of them obey.
#include "core/Types.h"
#include "devices/Device.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace bitlody::analog {

// Modulation is recalculated every kTick frames and moves in straight lines in between. This grid begins
// with reset() and anew with the first note after silence, never with a block: a song renders to the same
// samples whatever the block size is.
inline constexpr int kTick = 16;

// Cuts a block into stretches of at most kTick frames that contain neither an event nor a grid point.
class TickClock {
public:
    void reset() noexcept { left_ = 0; }
    int framesToNextTick() const noexcept { return std::max(1, left_); }        // inside handle(): how long a ramp may take

    // tick(frame) runs at every grid point, handle(const Event&) at the frame of each event, and
    // render(frame, count) for the stretches between them. silent() tells whether nothing sounds.
    // The values of the events are brought into their range first: 0..1, or -1..1 for the pitch wheel.
    template <class Silent, class Tick, class Handle, class Render>
    void run(const EventBuffer& events, int frames, Silent&& silent, Tick&& tick, Handle&& handle, Render&& render) noexcept {
        int next = 0;
        for (int at = 0; at < frames;) {
            if (left_ == 0) {
                left_ = kTick;
                tick(at);
            }
            for (; next < events.size() && events[next].frame <= at; ++next) {
                if (events[next].type == Event::Type::noteOn && silent()) {
                    left_ = kTick;                              // what was set since the last tick counts from the first frame
                    tick(at);
                }
                handle(clean(events[next]));
            }
            int n = std::min(left_, frames - at);
            if (next < events.size()) n = std::min(n, events[next].frame - at);
            render(at, n);
            at += n;
            left_ -= n;
        }
        while (next < events.size()) handle(clean(events[next++]));     // beyond the block: better late than a hanging note
    }

private:
    // One broken number would poison the filters of a voice for good.
    static Event clean(Event e) noexcept {
        const float lowest = e.type == Event::Type::pitchBend ? -1.0f : 0.0f;
        e.value = e.value >= lowest ? std::min(e.value, 1.0f) : e.value < lowest ? lowest : 0.0f;       // the 0 is for NaN
        if (e.type == Event::Type::noteOn || e.type == Event::Type::noteOff) e.pitch = std::min<std::uint8_t>(e.pitch, 127);
        return e;
    }

    int left_ = 0;
};

// A value that moves in a straight line, one step per frame.
struct Ramp {
    float value = 0.0f, step = 0.0f;

    void to(float target, int frames) noexcept {
        // Rounding errors are not worth a move, and on the way to zero they would end as denormal numbers.
        if (std::abs(target - value) <= 1.0e-6f * std::abs(target) + 1.0e-12f) snap(target);
        else step = (target - value) / static_cast<float>(frames);
    }
    void snap(float v) noexcept { value = v; step = 0.0f; }
    float next() noexcept { return value += step; }
    bool silent() const noexcept { return value == 0.0f && step == 0.0f; }
};

// Values of all parameters of a device. Knobs glide to their new position within a few milliseconds
// (frequencies and times on a logarithmic scale), choices and whole numbers switch at once. P is an
// enum class with the parameters in the order of DeviceSpec::params, ending with `count`.
template <class P>
class ParamBank {
public:
    static constexpr std::size_t kCount = static_cast<std::size_t>(P::count);

    explicit ParamBank(const std::vector<ParamSpec>& specs) noexcept {
        for (std::size_t i = 0; i < kCount && i < specs.size(); ++i) {
            Item& p = items_[i];
            p.min = static_cast<float>(specs[i].min);
            p.max = static_cast<float>(specs[i].max);
            p.stepped = specs[i].integer || specs[i].isChoice();
            p.log = specs[i].curve == ParamSpec::Curve::log;
            p.target = static_cast<float>(specs[i].def);
        }
        snap();
    }
    void prepare(double sampleRate) noexcept {
        speed_ = static_cast<float>(1.0 - std::exp(-kTick / (0.006 * sampleRate)));
        snap();
    }

    void set(int index, float value) noexcept {
        if (index < 0 || static_cast<std::size_t>(index) >= kCount || !(value == value)) return;
        Item& p = items_[static_cast<std::size_t>(index)];
        p.target = std::clamp(value, p.min, p.max);
        if (p.stepped) p.value = p.target = std::round(p.target);
        else if (!p.moving && p.target != p.value) {
            p.moving = true;
            movers_[static_cast<std::size_t>(moverCount_++)] = static_cast<std::uint8_t>(index);
        }
    }

    // One grid step towards the targets.
    void tick() noexcept {
        for (int m = 0; m < moverCount_;) {
            Item& p = items_[movers_[static_cast<std::size_t>(m)]];
            const float goal = p.log ? std::log2(p.target) : p.target;
            const float now = p.log ? std::log2(p.value) : p.value;
            const float range = p.log ? std::log2(p.max / p.min) : p.max - p.min;
            const float next = now + (goal - now) * speed_;
            if (std::abs(goal - next) < 2.0e-4f * range) {
                p.value = p.target;
                p.moving = false;
                movers_[static_cast<std::size_t>(m)] = movers_[static_cast<std::size_t>(--moverCount_)];
            } else {
                p.value = p.log ? std::exp2(next) : next;
                ++m;
            }
        }
    }
    // Jumps to the targets; for moments when nothing sounds.
    void snap() noexcept {
        for (Item& p : items_) {
            p.value = p.target;
            p.moving = false;
        }
        moverCount_ = 0;
    }
    bool moving() const noexcept { return moverCount_ > 0; }

    float operator[](P p) const noexcept { return items_[static_cast<std::size_t>(p)].value; }
    float percent(P p) const noexcept { return (*this)[p] * 0.01f; }
    int whole(P p) const noexcept { return static_cast<int>(items_[static_cast<std::size_t>(p)].target); }
    bool on(P p) const noexcept { return whole(p) != 0; }

private:
    static_assert(kCount <= 256, "movers_ stores parameter numbers in one byte");
    struct Item {
        float value = 0.0f, target = 0.0f, min = 0.0f, max = 1.0f;
        bool stepped = false, log = false, moving = false;
    };
    std::array<Item, kCount> items_{};
    std::array<std::uint8_t, kCount> movers_{};
    int moverCount_ = 0;
    float speed_ = 1.0f;
};

// Pitch wheel, modulation wheel, aftertouch, volume (CC 7), pan (CC 10) and expression (CC 11), smoothed. The
// wheel also drives a built-in vibrato, so that it does something useful in every sound.
class Controllers {
public:
    void prepare(double sampleRate) noexcept {
        speed_ = static_cast<float>(1.0 - std::exp(-kTick / (0.004 * sampleRate)));
        vibratoStep_ = static_cast<float>(5.4 * kTick / sampleRate);
        reset();
    }
    void reset() noexcept {
        target_ = value_ = {};
        vibratoPhase_ = 0.0f;
    }
    void handle(const Event& e) noexcept {
        if (e.type == Event::Type::pitchBend) target_.bend = e.value;
        else if (e.type == Event::Type::pressure) target_.pressure = e.value;
        else if (e.type == Event::Type::control) {
            if (e.pitch == 1) target_.wheel = e.value;
            else if (e.pitch == 7) target_.volume = e.value;
            else if (e.pitch == 10) target_.pan = std::max(-1.0f, (e.value * 127.0f - 64.0f) / 63.0f);     // 64 is the centre
            else if (e.pitch == 11) target_.expression = e.value;
            else if (e.pitch == 121) target_ = {};      // reset all controllers
        }
    }
    // Moves everything on by one grid step, or straight to the target while nothing sounds.
    void tick(bool silent) noexcept {
        if (silent) value_ = target_;
        approach(value_.bend, target_.bend);
        approach(value_.wheel, target_.wheel);
        approach(value_.pressure, target_.pressure);
        approach(value_.volume, target_.volume);
        approach(value_.pan, target_.pan);
        approach(value_.expression, target_.expression);
        vibratoPhase_ += vibratoStep_;
        if (vibratoPhase_ >= 1.0f) vibratoPhase_ -= 1.0f;
        vibrato_ = value_.wheel > 0.0f ? value_.wheel * std::sin(6.2831853f * vibratoPhase_) : 0.0f;
    }

    float bend() const noexcept { return value_.bend; }             // -1..1
    float wheel() const noexcept { return value_.wheel; }           // 0..1
    float pressure() const noexcept { return value_.pressure; }     // 0..1
    float vibrato() const noexcept { return vibrato_; }             // -1..1, as deep as the wheel is up
    float pan() const noexcept { return value_.pan; }               // -1..1
    float gain() const noexcept {                                   // 40 log10 curve, as General MIDI asks for
        const float g = value_.volume * value_.expression;
        return g * g;
    }

private:
    struct Values { float bend = 0.0f, wheel = 0.0f, pressure = 0.0f, volume = 1.0f, pan = 0.0f, expression = 1.0f; };
    void approach(float& value, float target) const noexcept {
        value += (target - value) * speed_;
        if (std::abs(target - value) < 1.0e-5f) value = target;
    }
    Values target_, value_;
    float speed_ = 1.0f, vibratoStep_ = 0.0f, vibratoPhase_ = 0.0f, vibrato_ = 0.0f;
};

// Changes that cannot glide - another waveform, another filter type - are made while the sound is turned
// down for a moment. Call tick() at every grid point; when it returns true, make the change now.
class Dip {
public:
    void reset() noexcept { level_ = 1.0f; }
    bool tick(bool changeWaiting, bool silent) noexcept {
        if (changeWaiting && (silent || level_ <= 0.0f)) {
            if (silent) level_ = 1.0f;
            return true;
        }
        level_ = std::clamp(level_ + (changeWaiting ? -kStep : kStep), 0.0f, 1.0f);
        return false;
    }
    float level() const noexcept { return level_; }     // where the output gain should be at the next grid point

private:
    static constexpr float kStep = 0.125f;              // 8 grid steps, about 3 ms
    float level_ = 1.0f;
};

// A voice for sounds that cannot just jump to another note, like recordings and plucked strings: a note
// that has to make room fades out underneath the new one. A Core is one note:
//   void begin(int pitch, float velocity);   // from silence
//   void slideTo(int pitch);                 // legato: goes on at another pitch
//   void release();   void fadeOut();        // key up; make room within a few milliseconds
//   void stop();                             // silent at once
//   bool active() const;   float loudness() const;   // 0 as long as nothing was heard of it
template <class Core>
class Layered {
public:
    std::array<Core, 3> cores;

    void start(int pitch, float velocity, bool legato) noexcept {
        if (now().active()) {
            if (legato) {
                now().slideTo(pitch);
                return;
            }
            if (now().loudness() > 0.0f) {              // otherwise it began in this very frame and can be replaced
                now().fadeOut();
                std::size_t free = 0;
                for (std::size_t i = 1; i < cores.size(); ++i)
                    if (cores[i].loudness() < cores[free].loudness()) free = i;
                current_ = free;
            }
            now().stop();
        }
        now().begin(pitch, velocity);
    }
    void release() noexcept { now().release(); }
    void kill() noexcept {
        for (Core& c : cores)
            if (c.active()) c.fadeOut();
    }
    void reset() noexcept {
        for (Core& c : cores) c.stop();
        current_ = 0;
    }
    bool active() const noexcept {
        for (const Core& c : cores)
            if (c.active()) return true;
        return false;
    }
    float loudness() const noexcept { return cores[current_].loudness(); }

private:
    Core& now() noexcept { return cores[current_]; }
    std::size_t current_ = 0;
};

// The last moments of a note that has to go, in a straight line to zero.
class FadeOut {
public:
    void reset() noexcept { left_ = 0; }
    void start() noexcept { if (left_ == 0) left_ = kFrames; }
    bool running() const noexcept { return left_ > 0; }
    float next() noexcept { return static_cast<float>(--left_) * kStep; }       // stop the note when running() turns false
    float level() const noexcept { return left_ > 0 ? static_cast<float>(left_) * kStep : 1.0f; }

private:
    static constexpr int kFrames = 160;
    static constexpr float kStep = 1.0f / static_cast<float>(kFrames);
    int left_ = 0;
};

// The end of every instrument: level, stereo width and what the volume and pan controllers ask for.
class OutputStage {
public:
    void tick(float gainDb, float width, const Controllers& midi, float dip, bool silent) noexcept {
        const float gain = static_cast<float>(dbToGain(gainDb)) * midi.gain() * dip;
        const std::array<float, 3> goal = {gain * std::min(1.0f, 1.0f - midi.pan()), gain * std::min(1.0f, 1.0f + midi.pan()), width};
        for (std::size_t i = 0; i < goal.size(); ++i) {
            if (silent) ramps_[i].snap(goal[i]);
            else ramps_[i].to(goal[i], kTick);
        }
    }
    void process(float* left, float* right, int n) noexcept {
        for (int i = 0; i < n; ++i) {
            const float mid = 0.5f * (left[i] + right[i]), side = 0.5f * (left[i] - right[i]) * ramps_[2].next();
            left[i] = ramps_[0].next() * (mid + side);
            right[i] = ramps_[1].next() * (mid - side);
        }
    }

private:
    std::array<Ramp, 3> ramps_;     // left, right, width
};

enum class PlayMode { poly, mono, legato };         // order of the "mode" parameters and of dsp::VoicePool::Mode

// Level, voice count and scope for the panel of the device.
inline void publishVisuals(DeviceVisuals& visuals, const float* left, const float* right, int frames, int voices) noexcept {
    float l = 0.0f, r = 0.0f;
    for (int i = 0; i < frames; ++i) {
        l = std::max(l, std::abs(left[i]));
        r = std::max(r, std::abs(right[i]));
    }
    visuals.peakL.store(l, std::memory_order_relaxed);
    visuals.peakR.store(r, std::memory_order_relaxed);
    visuals.voices.store(voices, std::memory_order_relaxed);
    visuals.output.writeMono(left, right, frames);
}

// How loud a note of the given velocity (0..1) is when the device reacts to velocity by `amount` (0..1).
inline float velocityGain(float velocity, float amount) noexcept { return 1.0f - amount * (1.0f - velocity * velocity); }

}  // namespace bitlody::analog
