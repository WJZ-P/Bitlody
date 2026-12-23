#pragma once
// Base classes of the built-in effects.
//
// AudioEffect owns the parameter values and does what every effect needs: protection from denormal
// numbers and from broken input, level meters, and telling the effect when its parameters changed.
// An effect implements start(), clear(), update() and render().
//
// NoteEffect (see NoteEffect.h) is the counterpart for effects that rewrite notes.
#include "devices/Device.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::fx {

// ------------------------------------------------------------------------------------- parameters
struct ParamRange {
    float min = 0.0f, max = 1.0f, def = 0.0f;
    bool whole = false;
};
using ParamRanges = std::vector<ParamRange>;

// Holds the parameter values of a device, always inside the range that its spec declares.
class ParamDevice : public DeviceProcessor {
public:
    void bind(std::shared_ptr<const ParamRanges> ranges);   // once, by addDevice()
    void setParam(int index, float value) final;

protected:
    float param(int index) const noexcept { return values_[static_cast<std::size_t>(index)]; }
    bool on(int index) const noexcept { return param(index) >= 0.5f; }
    int whole(int index) const noexcept { return static_cast<int>(std::lround(param(index))); }   // choices and whole numbers
    bool takeChanges() noexcept { return std::exchange(changed_, false); }
    // One of the numbers for the displays; what they mean is said at the top of each source file.
    void show(std::size_t index, float value) noexcept { visuals.values[index].store(value, std::memory_order_relaxed); }

private:
    std::shared_ptr<const ParamRanges> ranges_;
    std::vector<float> values_;
    bool changed_ = true;
};

// Finishes a spec whose processor is a T and adds it to the list.
template <class T>
void addDevice(std::vector<DeviceSpec>& list, DeviceSpec spec) {
    auto ranges = std::make_shared<ParamRanges>();
    for (const auto& p : spec.params)
        ranges->push_back({static_cast<float>(p.min), static_cast<float>(p.max), static_cast<float>(p.def), p.integer || p.isChoice()});
    spec.create = [ranges]() -> std::unique_ptr<DeviceProcessor> {
        auto device = std::make_unique<T>();
        device->bind(ranges);
        return device;
    };
    list.push_back(std::move(spec));
}

// ---------------------------------------------------------------------------------- control values
// Effects compute their coefficients once per chunk. Chunks are counted from the last reset and not
// from the start of the block, so the sound does not depend on the block size.
inline constexpr int kChunk = 16;

// A parameter that glides to its target: one-pole smoothing per chunk, straight lines in between.
// It arrives exactly, so a neutral setting is exactly neutral.
class Control {
public:
    void prepare(double sampleRate, double milliseconds) noexcept {
        k_ = static_cast<float>(1.0 - std::exp(-1000.0 * kChunk / (milliseconds * sampleRate)));
        near_ = std::max(1.0e-5f, 1.0e-7f / k_);   // closer than this, slow glides would get stuck on rounding
    }
    void set(float target, bool jump) noexcept {
        target_ = target;
        if (jump) { value_ = goal_ = target; step_ = 0.0f; }
    }
    // Once at the start of each chunk.
    void tick() noexcept {
        value_ = goal_;
        if (goal_ == target_) { step_ = 0.0f; return; }
        goal_ += (target_ - goal_) * k_;
        if (std::abs(target_ - goal_) <= near_ * (1.0e-3f + std::abs(target_))) goal_ = target_;
        step_ = (goal_ - value_) * (1.0f / kChunk);
    }
    // Once per frame.
    float next() noexcept { value_ += step_; return value_; }
    float value() const noexcept { return value_; }         // the value now
    float goal() const noexcept { return goal_; }           // the value at the end of this chunk
    float target() const noexcept { return target_; }
    float step() const noexcept { return step_; }           // change per frame
    bool still() const noexcept { return step_ == 0.0f && goal_ == target_; }

private:
    float k_ = 1.0f, near_ = 1.0e-5f, value_ = 0.0f, goal_ = 0.0f, target_ = 0.0f, step_ = 0.0f;
};

// ---------------------------------------------------------------------------------- audio effects
class AudioEffect : public ParamDevice {
public:
    void prepare(double sampleRate, int maxFrames) final;
    void reset() noexcept final;
    void process(const ProcessInfo& info, EventBuffer& events, float* left, float* right) noexcept final;
    int latency() const noexcept final { return latency_.load(std::memory_order_relaxed); }
    double tailSeconds() const noexcept final { return tail_.load(std::memory_order_relaxed); }

protected:
    virtual void start() = 0;                      // rate() is known: allocate, setLatency()
    virtual void clear() noexcept = 0;             // forget all history. The displays are at zero then: show() what else means "at rest"
    virtual void update(bool jump) noexcept = 0;   // parameters changed. jump: nothing was heard since clear(), take them over at once
    virtual void render(const ProcessInfo& info, float* left, float* right) noexcept = 0;

    double rate() const noexcept { return rate_; }
    int framesFor(double milliseconds) const noexcept { return static_cast<int>(std::lround(milliseconds * 0.001 * rate_)); }
    // One-pole coefficient that covers 63 % of the way in the given time.
    float coefficient(double milliseconds) const noexcept { return static_cast<float>(1.0 - std::exp(-1000.0 / (std::max(1.0e-3, milliseconds) * rate_))); }
    void setLatency(int frames) noexcept { latency_.store(frames, std::memory_order_relaxed); }
    void setTail(double seconds) noexcept { tail_.store(seconds, std::memory_order_relaxed); }

    // Calls tick(frame) at the start of each chunk and run(frame, count) for the frames in between.
    template <class Tick, class Run>
    void inChunks(int frames, Tick&& tick, Run&& run) noexcept {
        for (int done = 0; done < frames;) {
            if (chunkPos_ == 0) tick(done);
            const int count = std::min(frames - done, kChunk - chunkPos_);
            run(done, count);
            done += count;
            chunkPos_ = (chunkPos_ + count) % kChunk;
        }
    }

private:
    double rate_ = 48000.0;
    int chunkPos_ = 0;
    bool fresh_ = true;
    std::atomic<int> latency_{0};
    std::atomic<double> tail_{0.0};
};

inline constexpr float kQuietDb = -96.0f;       // where displays of a level in dB end

inline float toGain(float db) noexcept { return std::exp(db * 0.11512925464970229f); }
inline float toDb(float gain) noexcept { return 8.685889638065037f * std::log(std::max(gain, 1.0e-10f)); }

// Balance for effects that add something to the sound (delay, reverb): up to 50 % the effect is added
// to the full dry signal, above that the dry signal fades out.
inline float dryOf(float mix) noexcept { return mix <= 0.5f ? 1.0f : 2.0f - 2.0f * mix; }
inline float wetOf(float mix) noexcept { return mix >= 0.5f ? 1.0f : 2.0f * mix; }

// Unchanged up to full scale, above that it bends towards 2. Applied to the signal that is fed back, it
// keeps loops from growing without end and does not touch what comes in.
inline float bounded(float x) noexcept {
    const float a = std::abs(x);
    return a <= 1.0f ? x : std::copysign(2.0f - 1.0f / a, x);
}

}  // namespace bitlody::fx
