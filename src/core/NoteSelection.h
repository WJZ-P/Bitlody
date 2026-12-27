#pragma once
// A piano roll selection addresses notes by the clip they were picked in. Repeated passes of
// one loop have the same ids. Linked clips can be selected separately but share one edit.
#include "core/Model.h"
#include "core/Result.h"

#include <map>
#include <vector>

namespace bitlody {

using NotesByClip = std::map<ClipId, std::vector<NoteId>>;

namespace edit {

struct SelectionChange {
    Tick ticks = 0;
    int semitones = 0;
    int velocityDelta = 0;
    int velocity = 0;                            // zero leaves the absolute velocity alone
    bool erase = false;
};

// Calculated once at mouse down for the drag preview. The edit checks again against its own snapshot.
struct SelectionPlan {
    NotesByClip targets;                         // one representative per linked group
    Tick left = 0, right = 0;
    int down = 0, up = 0;
    SelectionChange constrained(SelectionChange change) const noexcept;
};

Result<SelectionPlan> planNoteSelection(const Project& song, const NotesByClip& selection);
Result<SelectionChange> editNoteSelection(Project& song, const NotesByClip& selection, SelectionChange change);

}  // namespace edit
}  // namespace bitlody
