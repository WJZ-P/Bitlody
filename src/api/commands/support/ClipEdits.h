#pragma once
// What several commands do with clips: describing and selecting the ones they made, telling what had to give
// way, and putting audio files into the song.
#include "api/commands/support/Operations.h"
#include "core/Edit.h"

#include <string>
#include <vector>

namespace bitlody::cmd {

Json idList(const std::vector<ClipId>& ids);
// Describes these clips in the answer and selects them for the user.
Outcome clipsOutcome(const std::vector<ClipId>& ids);

// Clips on one track never overlap: what is placed last cuts what was there. Adds a warning when that happened
// to clips other than `mine`.
void reportLosses(const Project& before, const Project& after, const std::vector<ClipId>& mine, Warnings& warnings);

// Copies what some tracks play between two positions, `times` times in a row from `to` on. To the same tracks, or
// all of it to `target`. Clips that lie in the range as a whole can stay linked with their copies.
Result<std::vector<ClipId>> copyRange(Project& project, const std::vector<TrackId>& tracks, const Span& range, Tick to, int times = 1, TrackId target = {}, bool linked = false);

// Parameters for audio clips: gain, pitch, fade_in, fade_out, stretch, bpm, reverse.
struct AudioSettings {
    edit::ClipChanges changes;
    bool any = false;
};
Result<AudioSettings> readAudioSettings(EditScope& scope, const Args& args, Tick at);
// Imports an audio file and puts it on a track, with those settings and "name" and "length".
Result<ClipId> addAudioFile(EditScope& scope, const Args& args, const std::string& file, TrackId track, Tick at);

}  // namespace bitlody::cmd
