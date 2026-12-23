#pragma once
// What the audio thread plays: an immutable description of the song, compiled from a Project snapshot
// by PlanBuilder and handed over as a whole. The moving parts (voices, delay lines, gain ramps) live in
// TrackState, EdgeState and DeviceSlot, which are shared by successive plans, so exchanging the plan
// does not interrupt anything.
#include "core/Automation.h"
#include "engine/graph/Clips.h"
#include "engine/graph/DeviceSlot.h"
#include "engine/graph/Notes.h"
#include "engine/graph/Workers.h"

#include <array>
#include <atomic>
#include <memory>
#include <string>
#include <vector>

namespace bitlody::engine {

struct TrackPlan;

// Peaks jump up and fall back by 24 dB per second, RMS over about 300 ms.
class LevelMeter {
public:
    struct Ballistics {                     // factors for one block
        Ballistics(int frames, double sampleRate) noexcept;
        float fall, keep;
    };
    struct Reading { float peakL = 0, peakR = 0, rmsL = 0, rmsR = 0; };
    Reading read() const noexcept { return {peakL_.load(std::memory_order_relaxed), peakR_.load(std::memory_order_relaxed), rmsL_.load(std::memory_order_relaxed), rmsR_.load(std::memory_order_relaxed)}; }
    void reset() noexcept { for (auto* v : {&peakL_, &peakR_, &rmsL_, &rmsR_}) v->store(0.0f, std::memory_order_relaxed); }

    // Audio thread. Null pointers mean silence.
    void feed(const float* l, const float* r, int frames, const Ballistics& ballistics) noexcept;

private:
    std::atomic<float> peakL_{0}, peakR_{0}, rmsL_{0}, rmsR_{0};
};

// ---------------------------------------------------------------------------------- moving parts
// Audio on its way from one track to another: gains on the way out, delay compensation on the way in.
struct EdgeState {
    EdgeState() : l(kMaxBlock, 0.0f), r(kMaxBlock, 0.0f) {}
    std::vector<float> l, r;                // written by the source, read by the destination
    GainRamp left, right;
    bool silent = true;                     // l and r hold nothing in this block (their contents are stale)
    std::int64_t quiet = kLongAgo;          // for how many frames there has been nothing
    CompDelay* line = nullptr;              // in use, see DelayPlan
    float lastL = 0.0f, lastR = 0.0f;       // the last frame that the destination received
    bool moved = false;                     // the source went somewhere else before: begins in the middle of the sound
    std::uint64_t serial = 0;               // of the last plan that has this edge
    static constexpr std::int64_t kLongAgo = std::int64_t{1} << 40;
};

struct TrackState {
    explicit TrackState(TrackId track) : id(track), l(kMaxBlock, 0.0f), r(kMaxBlock, 0.0f) {}
    const TrackId id;

    // ---- Any thread
    LevelMeter meter;
    std::atomic<std::uint32_t> notesStarted{0};
    std::atomic<float> cost{0.0f};          // seconds of work per second of audio

    // ---- Audio thread
    std::vector<float> l, r;                // sound after the devices, before the fader
    NotePlayer notes;
    ClipPlayer clips;
    GainRamp input;                         // how much of the audio input is heard
    Splice arrivals;                        // in the sum of what other tracks send
    Splice splice;                          // in the sound after the devices
    const TrackPlan* plan = nullptr;        // the plan in use; null before the first one
    std::int64_t quiet = 0;                 // frames without any sound so far
    bool asleep = true;                     // nothing sounds and nothing will until something happens
    bool silent = true;                     // l and r hold nothing in this block
    bool refresh = true;                    // evaluate automation and gains at the next opportunity...
    bool snap = true;                       // ...and jump there instead of gliding
    enum class Cut { nothing, notes, sound } cut = Cut::nothing;    // tell the devices to release or stop everything
};

// ------------------------------------------------------------------------------------ the plan
// Automation in the normalised domain of the parameter.
struct Curve {
    std::vector<AutomationPoint> points;
    const ParamSpec* spec = nullptr;
    double at(double tick) const noexcept { return spec->fromNormal(automationAt(points, tick, 0.0)); }
};
using CurvePtr = std::shared_ptr<const Curve>;

struct DelayPlan {
    std::shared_ptr<CompDelay> line;        // null: this path never needed a delay
    int frames = 0;
};

struct AutomatedParam {
    int index = 0;
    CurvePtr curve;
};

struct DevicePlan {
    std::shared_ptr<DeviceSlot> slot;
    bool enabled = true;
    int arrival = 0;                        // latency of the sound that reaches the device
    std::vector<AutomatedParam> automation;
    DelayPlan main;                         // waits for a sidechain that arrives later, or for the instrument
    int sidechain = -1;                     // index of the track that is listened to
    std::shared_ptr<EdgeState> side;        // holds the delayed sidechain signal
    DelayPlan sideDelay;

    bool automates(int index) const noexcept {
        for (const auto& a : automation)
            if (a.index == index) return true;
        return false;
    }
};

struct InputPlan {                          // sound arriving from another track
    int from = -1;                          // index into Plan::tracks
    std::shared_ptr<EdgeState> edge;
    DelayPlan delay;
};

struct OutputPlan {                         // sound leaving a track: the main output or a send
    std::shared_ptr<EdgeState> edge;
    bool postFader = true;
    bool audible = true;                    // false: silenced by a solo elsewhere or a muted group
    float level = 1.0f;                     // of a send, linear
    CurvePtr levelCurve;
};

struct TrackPlan {
    std::shared_ptr<TrackState> state;
    std::shared_ptr<const NoteTimeline> notes;
    std::shared_ptr<const ClipTimeline> clips;
    std::vector<InputPlan> inputs;
    std::vector<DevicePlan> devices;        // in processing order: note effects, instruments, audio effects
    std::vector<OutputPlan> outputs;        // the first one is the main output

    LiveRouting live;
    int monitorChannel = -1;                // audio input that is heard on this track, -1 = none
    bool monitorStereo = false;
    bool monitorAlways = false;             // false: not while the song plays without recording

    float volume = 1.0f, pan = 0.0f;        // linear, -1..1
    bool muted = false;
    CurvePtr volumeCurve, panCurve, muteCurve;

    int latency = 0;                        // of the sound that leaves the devices
    std::int64_t tailFrames = 0;            // silence of this length means that the track is done; -1 = it always runs

    bool automated() const noexcept {
        if (volumeCurve || panCurve || muteCurve) return true;
        for (const auto& o : outputs)
            if (o.levelCurve) return true;
        return false;
    }
};

struct Plan {
    std::shared_ptr<const SongTime> time;
    LoopFrames loop;
    double loopStart = 0.0, loopEnd = 0.0;  // the same in beats, for plug-ins
    bool chaseNotes = false;
    std::vector<TrackPlan> tracks;          // sources before destinations, the master is the last
    std::vector<WorkNode> nodes;            // the same order: who waits for whom
    std::vector<int> ready;                 // tracks that wait for nothing, most expensive first
    int latency = 0;                        // of the whole graph
    int masterArrival = 0;                  // of the sound that reaches the master, in front of its devices
    std::uint64_t serial = 0;
    std::vector<std::string> warningsZh;    // the same in Chinese
    std::vector<std::string> warnings;      // e.g. sends left out because they would feed back
};

}  // namespace bitlody::engine
