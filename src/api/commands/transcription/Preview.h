#pragma once
// Session-local analysis results. Revising a result reuses its signal and leaves the
// original events available. No references into the live song survive a command.
#include "api/commands/transcription/PianoModel.h"

#include <chrono>
#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <vector>

namespace bitlody::cmd::transcription {

struct Source {
    Clip clip;                           // empty id for a file
    juce::File file;
    juce::Time modified;
    std::int64_t bytes = 0;
    std::vector<TempoPoint> tempo;
    std::vector<Meter> meters;
    Span range;                          // project ticks, end exclusive
    double duration = 0;
    double sourceRate = 0;
    double fileStart = 0;
    std::string channel;
    bool matches(CommandContext& context) const;
};

struct Preview {
    Source source;
    std::shared_ptr<const dsp::PitchEvidence> evidence;
    std::vector<dsp::PitchEvent> notes;
    std::vector<Pedal> pedal;
    std::string model = "none", id, parent;
    Json modelInfo;
    int nextId = 1;
    TrackId appliedTrack;
    ClipId appliedClip;
    std::chrono::steady_clock::time_point created;
};

class Cache {
public:
    void watch(Session& session);
    std::uint64_t generation = 0;
    struct Plan {
        std::string id;
        Source source;
        Json params;
        std::chrono::steady_clock::time_point time;
    };
    std::string savePlan(const Source& source, const Args& args);
    const Plan* plan(const std::string& id) const;
    std::shared_ptr<Preview> find(const std::string& id);
    void put(std::shared_ptr<Preview> result);

private:
    void trim();
    Connection watch_;
    std::deque<Plan> plans_;
    std::deque<std::shared_ptr<Preview>> previews_;
};

inline constexpr int kMaxNotes = 20000;
Error noPreview();
Error changedSource();
CommandResult read(const Preview& preview, const Args& args);
CommandResult revise(Cache& cache, const Preview& preview, const Args& args);
CommandResult apply(CommandContext& context, Cache& cache, const Args& args);

}  // namespace bitlody::cmd::transcription
