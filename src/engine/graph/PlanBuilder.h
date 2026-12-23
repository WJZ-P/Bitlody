#pragma once
// Compiles a Project into a Plan: decides the order of the tracks, lines up latencies, applies mute and
// solo, and turns clips and automation into timelines. Keeps what it compiled before and only renews what
// changed, so building a plan after a small edit takes microseconds. Not for the audio thread.
#include "engine/graph/Plan.h"

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

namespace bitlody::engine {

class PlanBuilder {
public:
    struct Request {
        const Project& project;
        double sampleRate = 48000.0;
        bool loop = false;                                              // follow Project::loop
        bool chaseNotes = false;
        std::function<std::shared_ptr<DeviceSlot>(DeviceId)> device;    // null: not available (loading, missing)
        std::function<ClipSource(const Clip&, const SongTime&)> clipSource;
        std::function<int(const std::string&)> midiInput;               // index of a MIDI input by its name; empty = no live input
        // For rendering: only these tracks (as if they were soloed), and leave out all work nobody hears.
        const std::vector<TrackId>* only = nullptr;
        bool prune = false;
    };

    std::unique_ptr<const Plan> build(const Request& request);

    // The running state of a track, null when the last plan did not contain it.
    std::shared_ptr<TrackState> state(TrackId track) const;
    void clear();                       // another song: nothing may be carried over

private:
    struct Line { std::shared_ptr<CompDelay> line; bool used = false; };
    struct Edge { std::shared_ptr<EdgeState> state = std::make_shared<EdgeState>(); Line delay; bool used = false; };
    struct DeviceLines { Line main, side; std::shared_ptr<EdgeState> buffer = std::make_shared<EdgeState>(); bool used = false; };
    struct CompiledCurve { Cow<AutomationLane> source; const ParamSpec* spec = nullptr; CurvePtr curve; bool used = false; };
    struct CompiledTrack {
        Cow<Track> source;
        std::shared_ptr<const SongTime> time;
        double swing = -1.0;
        std::shared_ptr<const NoteTimeline> notes;
        std::shared_ptr<const ClipTimeline> clips;
        bool clipsComplete = false;     // false: some audio was not ready, ask again
        std::shared_ptr<TrackState> state;
        bool used = false;
    };
    struct Work;                        // of one build()

    void updateTime(const Project& project, double sampleRate);
    CompiledTrack& compile(const Cow<Track>& track, const Request& request);
    CurvePtr curve(const Cow<AutomationLane>& lane, const ParamSpec& spec);
    static DelayPlan delay(Line& line, int frames);
    void addDevices(Work& work, int node, TrackPlan& plan);

    std::shared_ptr<const SongTime> time_;
    std::vector<TempoPoint> tempo_;
    std::vector<Meter> meters_;
    std::map<TrackId, CompiledTrack> tracks_;
    std::map<std::tuple<TrackId, TrackId, int>, Edge> edges_;       // from, to, how many-th between the two
    std::map<DeviceId, DeviceLines> devices_;
    std::map<LaneId, CompiledCurve> curves_;
    std::uint64_t serial_ = 0;
};

}  // namespace bitlody::engine
