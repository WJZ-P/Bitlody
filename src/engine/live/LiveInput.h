#pragma once
// Notes and controllers from keyboards, the screen and the API on their way into the audio callback. Every
// event is played a constant time after it happened (one audio block), so that playing feels steady:
// taking events as they come would shift each one by a random part of a block.
#include "engine/graph/Lockfree.h"
#include "engine/graph/Notes.h"

#include <array>
#include <cstdint>

namespace bitlody::engine {

class LiveInput {
public:
    static constexpr int kMostEvents = 256;         // per callback; more wait for the next one
    using Events = std::array<LiveEvent, kMostEvents>;

    // Any thread. `time` in seconds on the clock of juce::Time::getMillisecondCounterHiRes(), 0 = as soon as possible.
    void push(const LiveEvent& event, double time) noexcept;

    // ---- Audio thread, or any thread while no audio runs.
    // Forgets everything that waits: what was played while no audio ran must not sound all at once later.
    void restart(double sampleRate, int blockFrames) noexcept;
    // Once per callback, `now` being the time at which it began (0: there is no clock, events play at once).
    // Fills in the frames within the callback and returns the number of events.
    int take(double now, int frames, Events& out) noexcept;
    // When the last callback began, without the irregularities of its measured time.
    double began() const noexcept { return start_; }

private:
    struct Waiting { LiveEvent event; double time = 0.0; };
    void follow(double now, int frames) noexcept;

    MpscQueue<Waiting, 1024> queue_;
    std::atomic<bool> overflow_{false};
    double rate_ = 48000.0;
    int block_ = 256;                               // the delay
    double start_ = 0.0;                            // smoothed time at which this callback began
    int lastFrames_ = 0;
    bool running_ = false;
    Waiting next_;
    bool hasNext_ = false;                          // next_ belongs to a later callback
};

}  // namespace bitlody::engine
