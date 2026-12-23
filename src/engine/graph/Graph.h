#pragma once
// Processes audio for a Plan. Used by the live engine and, with its own devices, by the offline
// renderer. Tracks that do not depend on each other can run on several threads; the result is the same
// bit for bit.
#include "engine/graph/Plan.h"
#include "engine/graph/Transport.h"

#include <array>
#include <memory>
#include <vector>

namespace bitlody::engine {

class Graph {
public:
    Graph();
    ~Graph();

    // Receives what the top-level tracks contribute to the master, aligned in time.
    class StemSink {
    public:
        virtual ~StemSink() = default;
        virtual void add(int input, const float* l, const float* r, int frames) noexcept = 0;
    };

    // What comes from outside. All pointers refer to the start of the block.
    struct Io {
        const LiveEvent* live = nullptr;
        int liveCount = 0;
        int liveOffset = 0;                     // events count their frames from this many frames before the block
        std::uint32_t focus = 0;                // track that hears the keyboard
        const float* const* inputs = nullptr;   // audio inputs
        int inputCount = 0;
        bool recording = false;                 // told to plug-ins
        StemSink* stems = nullptr;
    };

    enum class Threads { single, all, automatic };      // automatic: helpers only when there is enough to do

    // Moves on to another plan. `before` is the one used so far (null for the first) and must still exist.
    void adopt(const Plan& next, const Plan* before, Transport& transport) noexcept;

    // Afterwards left() and right() hold the output of the master.
    void run(const Plan& plan, const Block& block, const Io& io, Workers& workers, Threads threads) noexcept;
    const float* left() const noexcept { return outL_.data(); }
    const float* right() const noexcept { return outR_.data(); }

    // Stops all sound at once: voices, tails, delay lines.
    void silence(const Plan& plan) noexcept;

private:
    struct Scratch;
    void adoptDevices(const TrackPlan& next, const TrackPlan* old, const Plan& plan) noexcept;
    void runTrack(int index, Scratch& x) noexcept;
    bool mixInputs(const TrackPlan& t, TrackState& s, Scratch& x) noexcept;
    bool hasWork(const TrackPlan& t, const TrackState& s) const noexcept;
    bool monitors(const TrackPlan& t, bool playing) const noexcept;
    void addInput(const TrackPlan& t, TrackState& s, const Segment& segment, Scratch& x, float* l, float* r) const noexcept;
    void readSidechains(const TrackPlan& t) noexcept;
    bool hearsSidechain(const TrackPlan& t) const noexcept;
    void runSegment(const TrackPlan& t, TrackState& s, const Segment& segment, Scratch& x) noexcept;
    void runDevice(const TrackState& s, const DevicePlan& d, const Segment& segment, Scratch& x, float* l, float* r) noexcept;
    void automate(const DevicePlan& d, double tick) noexcept;
    double tickAt(const Segment& segment, const Slice& slice, int latency) const noexcept;
    PluginTimeline timelineAt(double tick) const noexcept;
    void runStrip(const TrackPlan& t, TrackState& s, const Segment& segment, const float* l, const float* r) noexcept;
    void aim(const TrackPlan& t, TrackState& s, double tick, int frames) noexcept;
    void finishOutputs(const TrackPlan& t, TrackState& s) noexcept;

    std::vector<std::unique_ptr<Scratch>> scratch_;     // one per thread
    const Plan* plan_ = nullptr;                        // during run()
    const Block* block_ = nullptr;
    const Io* io_ = nullptr;
    LevelMeter::Ballistics ballistics_{kMaxBlock, 48000.0};
    bool parallel_ = false;                             // decision of Threads::automatic
    std::vector<float> outL_, outR_;
    Splice output_;                                     // from one song to the next
};

}  // namespace bitlody::engine
