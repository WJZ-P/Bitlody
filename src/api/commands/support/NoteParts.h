#pragma once
// Which notes an edit means. Callers name a clip, or tracks and bars, and may narrow it down to certain
// drums, pitches or single notes.
//
//     auto target = noteTarget(scope, args);           // reads "clip", "track", "bars" and "only"
//     if (!target) return target.error();
//     for (const auto& part : target->parts)
//         edit::editNotes(scope.song, part.clip, [&](MidiContent& m) { return edit::reverseNotes(m, part.notes); });
//
// A clip can repeat its notes (loop) and share them with other clips (links). Who names a clip means its
// notes wherever they are heard. Who names a track and bars means what is heard there and nothing else:
// loops are written out and links are cut where something outside of these bars would change as well.
#include "api/commands/support/Operations.h"
#include "core/Edit.h"
#include "music/NoteText.h"

#include <map>
#include <string>
#include <unordered_set>
#include <utility>
#include <vector>

namespace bitlody::cmd {

// "kick", "hat, snare", "C2-C4", "F#3", "n12" or "selected". Accepts everything when it is empty.
struct NoteFilter {
    std::vector<std::pair<int, int>> pitches;       // from, to
    std::unordered_set<NoteId> notes;
    bool empty() const noexcept { return pitches.empty() && notes.empty(); }
    bool accepts(const Note& note) const noexcept;
};
Result<NoteFilter> readNoteFilter(Session& session, const Json& value, const std::string& name);

struct NotePart {
    ClipId clip;
    edit::NoteIds notes;                // never empty
    bool all = false;                   // everything the clip plays
};
struct NoteTarget {
    std::vector<NotePart> parts;        // clips that share their notes appear once
    std::vector<TrackId> tracks;
    Span range;                         // where in the song these notes are heard
    int count() const noexcept;
};
// Fails when there is not a single note. Without parameters: the notes the user has selected, or all notes of the
// selected clips (single commands only).
Result<NoteTarget> noteTarget(EditScope& scope, const Args& args);

// Changing what this clip plays between two positions will change nothing else afterwards. Notes may get new ids.
// Adds a warning that says what had to be done.
Result<void> separate(EditScope& scope, ClipId clip, const Span& range, bool keepLoop = false);

// Notes of a clip that are heard in a range of the song, each one once. Repeats count for the note they repeat.
edit::NoteIds heardIds(const Clip& clip, const Span& range, const NoteFilter& filter = {});

using NotesById = std::map<NoteId, Note>;
NotesById notesById(const MidiContent& content);
// Gives a clip as many bars as its notes need after an edit, up to the next clip. Warns when notes are left behind
// the end. `before`: the notes as they were, because those that were hidden already stay hidden.
Result<void> makeRoomFor(EditScope& scope, ClipId clip, const NotesById& before);

// Where the content of a clip belongs, for texts that are read and written with the clip itself as the target. A loop
// that begins before the song is shown at its first full pass.
music::NotePlace clipPlace(Session& session, const Project& project, const Clip& clip, const Track& track);

// Names of the pitches as a caller wrote them, or could write them: "hat", "F#2".
std::string pitchText(int pitch, bool drums, const Key& key);

}  // namespace bitlody::cmd
