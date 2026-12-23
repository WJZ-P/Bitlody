#pragma once
// Measures how a song sounds: the mix, every track on its own, and where tracks cover each other. Used by the
// commands "analyze" and "look".
//
//     listen(session, memory, {snapshot, range, tracks}, call, [done](Result<HearingPtr> h) { ... h->mix.report.integratedLufs ... });
//
// Tracks are measured before the effects of the master, the mix behind them.
#include "api/commands/support/Rendering.h"
#include "core/Model.h"
#include "dsp/Analysis.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::cmd {

class Worker;

struct Sounding {
    TrackId track;                      // empty = the mix
    std::string name;                   // "mix", "t4 Bass"
    int color = 15;
    dsp::AudioReport report;
    dsp::Spectrogram thirds;            // third-octave levels over time
    double pan = 0.0;                   // where it is heard, -1..1
    double lowCorrelation = 1.0;        // correlation below 120 Hz; 1 when there is nothing down there

    bool silent() const noexcept { return report.integratedLufs <= -70.0; }
};

// Two tracks that are about equally loud in the same frequency range for much of the time.
struct Masking {
    std::size_t first = 0, second = 0;  // indices in Hearing::tracks
    double lowHz = 0.0, highHz = 0.0;
    double share = 0.0;                 // part of the time in which both play
    double louderDb = 0.0;              // how much louder the first one is there
};

struct Hearing {
    Span range;
    double seconds = 0.0;
    Sounding mix;
    std::vector<Sounding> tracks;
    std::vector<Masking> masking;                               // the worst first, at most 4
    std::vector<std::pair<std::string, double>> sections;       // LUFS of the sections of the song inside the range
    std::vector<Span> silences;                                 // at least one bar without sound
    std::vector<std::string> notices;                           // from the renderer: plug-ins that are missing...
};
using HearingPtr = std::shared_ptr<const Hearing>;

struct ListenRequest {
    ProjectPtr project;
    Span range;
    std::vector<TrackId> tracks;        // to measure on their own, besides the mix
};
void listen(Session& session, Worker& worker, ListenRequest request, const CallPtr& call, std::function<void(Result<HearingPtr>)> done);

// ---- The parts of it, for tests and reference files
Sounding measure(const AudioData& audio, double barSeconds, bool withMusic = true);    // withMusic: also tempo and key
std::vector<Masking> findMasking(const std::vector<Sounding>& tracks);

// The tracks whose sound adds up to the mix: those outside of groups, and the groups. Returns are left out.
std::vector<TrackId> audibleTracks(const Project& project);

}  // namespace bitlody::cmd
