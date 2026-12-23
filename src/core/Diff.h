#pragma once
// Compares two states of a song. Cheap: unchanged parts share memory (Cow) and are skipped.
// Used to tell AIs what an edit did, to highlight changes in the UI, and to merge proposals.
#include "core/Model.h"
#include "core/Result.h"

#include <string>
#include <utility>
#include <vector>

namespace bitlody {

struct NoteChanges {
    ClipId clip;
    std::vector<Note> added, removed;                    // content time, as stored
    std::vector<std::pair<Note, Note>> changed;          // before, after (same id)
};

struct ProjectDiff {
    std::vector<TrackId> tracksAdded, tracksRemoved, tracksChanged;      // changed: mixer or properties, not contents
    std::vector<ClipId> clipsAdded, clipsRemoved, clipsChanged;          // changed: position, length, name, audio settings...
    std::vector<NoteChanges> notes;                                      // per clip that exists in both states
    std::vector<DeviceId> devicesAdded, devicesRemoved, devicesChanged;
    std::vector<LaneId> lanesAdded, lanesRemoved, lanesChanged;
    bool tempoChanged = false, metersChanged = false, keyChanged = false, markersChanged = false, songInfoChanged = false;
    bool orderChanged = false;                                           // track order

    bool empty() const noexcept;
    // One line for people and AIs: `+16 notes in "Bass" (c12), volume of "Lead" 0.0 -> -3.0 dB`.
    // Lists at most `maxParts` things, then "and 4 more changes".
    std::string summary(const Project& before, const Project& after, int maxParts = 4) const;
};

ProjectDiff diffProjects(const Project& before, const Project& after);

// Three-way merge: applies what changed between `base` and `theirs` to `mine`. Objects changed on both
// sides are merged field by field, notes by id; when the same field was changed twice, `theirs` wins and
// a line is added to `conflicts`. Fails when both sides created different objects with the same id.
Result<Project> mergeProjects(const Project& base, const Project& mine, const Project& theirs, std::vector<std::string>* conflicts = nullptr);

}  // namespace bitlody
