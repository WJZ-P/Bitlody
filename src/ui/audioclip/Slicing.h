#pragma once
// Cutting recordings: finds where sounds begin, and turns the pieces of a clip into clips of their own or into the
// keys of a sampler. Plain functions on a song, without any drawing.
//
//     const auto all = weighTransients(*audio, dsp::analyse(*audio).onsets);
//     const auto cuts = chooseCuts(all, 0.5, from, to);                   // seconds of the file
//     doc.edit("Slice", [&](Project& p) { return cutClip(p, clip, ticksOf(cuts)); });
//
// AIs do the same with "clip_split", and with "device_add" for a sampler whose state lists the slices.
#include "core/Model.h"
#include "core/Result.h"
#include "dsp/AudioData.h"

#include <string>
#include <vector>

namespace bitlody::ui::audioclip {

// The beginning of a sound. strength: 1 for the one with the hardest attack, 0 for one that is hardly there.
struct Transient {
    double at = 0.0;                            // seconds of the file
    float strength = 0.0f;
};

// `onsets`: seconds, as dsp::analyse() finds them.
std::vector<Transient> weighTransients(const AudioData& audio, const std::vector<double>& onsets);

inline constexpr double kShortestSlice = 0.03;  // seconds

// Those between two positions of the file that are strong enough. sensitivity 0: only the hardest, 1: all of them.
std::vector<double> chooseCuts(const std::vector<Transient>& transients, double sensitivity, double from, double to);

// Cuts a clip at song positions; those outside of it are skipped. Returns the pieces from left to right, the first of
// them with the old id.
Result<std::vector<ClipId>> cutClip(Project& project, ClipId clip, std::vector<Tick> at);

// Makes the part of a clip between two song positions a clip of its own, and returns it.
Result<ClipId> cutOut(Project& project, ClipId clip, Tick start, Tick end);

// Puts the pieces of a clip on the keys of a sampler: a new track below that of the clip, with notes that play them in
// the old order at the old places. The clip itself is muted. `cuts`: seconds of the file.
struct Sliced {
    TrackId track;
    ClipId clip;
    int pieces = 0;
};
inline constexpr int kFirstSliceKey = 36, kMostSlices = 128 - kFirstSliceKey;       // see the sampler
Result<Sliced> sliceToSampler(Project& project, ClipId clip, std::vector<double> cuts, const std::string& name);

}  // namespace bitlody::ui::audioclip
