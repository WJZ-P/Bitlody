#pragma once
// What happens inside the audio callback: carries out what the transport buttons ask for, runs the graph,
// adds the metronome and the file preview, and feeds the recording. One thread at a time calls process();
// the rest belongs to the message thread, which never makes the audio thread wait.
#include "dsp/Realtime.h"
#include "engine/graph/Graph.h"
#include "engine/graph/Lockfree.h"
#include "engine/live/LiveInput.h"
#include "engine/live/Metronome.h"
#include "engine/live/Preview.h"
#include "engine/live/Take.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <utility>

namespace bitlody::engine {

// A place in the song.
struct SongPlace { double tick = 0.0, seconds = 0.0, bpm = 120.0; };

// The state that the transport should have. The first three only count upwards, a new number means "now".
struct TransportOrder {
    std::uint32_t start = 0;                            // begin to play, also when playing already
    std::uint32_t jump = 0;                             // go to `at`
    std::uint32_t panic = 0;                            // stop all sound
    SongPlace at;
    bool playing = false, recording = false;
    int countIn = 0;                                    // beats that are counted before playback starts
    Take* take = nullptr;                               // being recorded into
};

// Where the song was at some point of the clock. Readers work out the rest.
struct HeardSong {
    std::uint32_t start = 0, jump = 0;                  // of the last order that is included
    double time = 0.0;                                  // 0: the position is exact and stands still until the next one
    SongPlace at, loopStart, loopEnd;                   // the last two are the same when it does not loop
    double wait = 0.0;                                  // seconds until the first sound arrives
    int countIn = 0;                                    // beats left
    bool playing = false;
};

class Playback {
public:
    struct Format {
        double sampleRate = 48000.0;
        int blockFrames = 256;                          // the longest callback
        int inputLatency = 0, outputLatency = 0;        // of the audio device, in frames
        int longestRun() const noexcept { return std::min(blockFrames, kMaxBlock); }    // what devices have to be prepared for
    };

    // ---- Message thread
    // Keeps the audio thread out for as long as it exists. There is silence meanwhile.
    class Pause {
    public:
        explicit Pause(Playback& p) noexcept : lock_(p.gate_) {}
    private:
        const juce::SpinLock::ScopedLockType lock_;
    };
    // For another audio device or another song: exchanges the plan and carries out the last order at once. The
    // devices in the plan have to be prepared for the format already, which takes a Pause as well.
    void restart(const Pause&, const Format& format, std::unique_ptr<const Plan> plan);
    void setWorkers(const Pause&, const Workers::Settings& settings);
    const Format& format() const noexcept { return format_; }
    void follow(std::unique_ptr<const Plan> plan);      // the song was edited
    void collect() { plans_.collect(); }                // destroys plans that are not used any more

    void order(const TransportOrder& order) noexcept;            // carried out with the next callback
    void orderNow(const TransportOrder& order) noexcept;         // when it returns, the audio thread has let go of the take before
    const TransportOrder& lastOrder() const noexcept { return order_; }

    // Any time, effective with the next callback.
    void setMetronome(bool on, float gain) noexcept;    // the gain is also that of the count-in
    void setFocus(TrackId track) noexcept { focus_.store(track.value, std::memory_order_relaxed); }
    void setThreads(Graph::Threads threads) noexcept { threads_.store(threads, std::memory_order_relaxed); }
    // Whether notes without a device (computer keyboard, screen keyboard) go to the focused track.
    void setKeysFollowFocus(bool on) noexcept { keysToFocus_.store(on, std::memory_order_relaxed); }

    // ---- Any thread
    struct State {
        bool playing = false, recording = false;
        int countIn = 0;                                // beats left
        SongPlace at;                                   // what is heard at this moment
    };
    State state() const noexcept;
    int graphLatency() const noexcept { return graphLatency_.load(std::memory_order_relaxed); }     // of the newest plan
    double load() const noexcept { return load_.load(std::memory_order_relaxed); }
    int overruns() const noexcept { return overruns_.load(std::memory_order_relaxed); }

    LiveInput live;                                     // push(): any thread
    Preview preview;                                    // message thread
    ScopeBuffer scope;                                  // what comes out of the master

    // ---- Audio thread, or whoever drives a headless engine.
    // now: when the callback began, in seconds on the clock of LiveInput; 0 = there is no clock.
    void process(const float* const* inputs, int inputCount, float* left, float* right, int frames, double now) noexcept;

private:
    struct CountIn {
        std::int64_t total = 0, left = 0;               // frames
        double beat = 0.0;                              // frames
        double shift = 0.0;                             // beats until the first click, when the song does not start on a beat
        int beats = 0, perBar = 4, firstInBar = 0;
        int next = 0;                                   // the first one that has not been struck
        std::int64_t at(int index) const noexcept { return std::llround((index + shift) * beat); }
    };
    void catchUp() noexcept;
    void carryOut(const TransportOrder& order) noexcept;
    void startCounting(const TransportOrder& order) noexcept;
    int run(const float* const* inputs, int inputCount, int liveCount, float* left, float* right, int frames, int done, bool clocked) noexcept;
    void publish(double time) noexcept;

    juce::SpinLock gate_;                               // the audio thread only ever tries it
    Exchange<Plan> plans_;
    Mailbox<TransportOrder> orders_;
    Latest<TransportOrder> ordered_;
    Latest<HeardSong> heard_;
    TransportOrder order_;                              // message thread
    Format format_;                                     // changed behind the gate

    std::atomic<std::uint32_t> focus_{0};
    std::atomic<bool> keysToFocus_{true}, metronomeOn_{false};
    std::atomic<float> metronomeGain_{0.35f}, load_{0.0f};
    std::atomic<Graph::Threads> threads_{Graph::Threads::automatic};
    std::atomic<int> graphLatency_{0}, overruns_{0};
    std::atomic<double> blockSeconds_{0.0};

    // ---- Audio thread
    std::unique_ptr<const Plan> plan_;
    TransportOrder done_;
    Transport transport_;
    Graph graph_;
    Workers workers_;
    Metronome metronome_;
    CountIn counting_;
    LiveInput::Events events_{};
    Block block_;
};

}  // namespace bitlody::engine
