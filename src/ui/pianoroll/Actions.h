#pragma once
// What keys, menus and buttons do to the notes at once. For most of it there is a command, which is run, so that an
// AI can do the same; what belongs to the hand of the user (selecting, small steps with the keys) is here.
//
// With nothing selected the operations that only change notes work on the whole clip, as commands do. Deleting,
// cutting and copying then do nothing.
#include "ui/pianoroll/Roll.h"

#include <string>
#include <vector>

namespace bitlody::ui::roll {

// Parameters for a command that works on the selected notes, which it takes by itself, or else on the whole clip.
Json onNotes(const Roll& roll, Json params = Json::object());

// ---- Clipboard, shared with the step grid
void copyNotes(Roll& roll);
void cutSelected(Roll& roll);
void pasteNotes(Roll& roll, bool inPlace);              // at the playhead, or where the notes were in the song
void duplicateNotes(Roll& roll);                        // right behind the selection
void deleteNotes(Roll& roll);

// ---- Selection
void selectAll(Roll& roll);
void invertSelection(Roll& roll);
void selectSamePitch(Roll& roll);
void selectMuted(Roll& roll);
// To the next note in time (way 1) or the one before (-1). `extend` keeps what is selected.
void stepSelection(Roll& roll, int way, bool extend);

// ---- Changes
void transposeNotes(Roll& roll, int semitones);         // a single step follows the scale while only its notes are wanted
void nudgeNotes(Roll& roll, double steps);              // of the grid
void rotateNotes(Roll& roll, int way);                  // by a grid step; what leaves on one side comes back on the other
void changeVelocity(Roll& roll, int by);
void splitAtPlayhead(Roll& roll);
void joinNotes(Roll& roll);
void quantizeNotes(Roll& roll);                         // to the grid on show, with the strength and swing set last
void removeOverlaps(Roll& roll);
void insertChord(Roll& roll, const ChordShape& shape);  // on every selected note; without a selection at the playhead
void generate(Roll& roll, Json params);                 // the generate command for the bars of the clip
void generateAgain(Roll& roll);                         // the same with another seed
bool canGenerateAgain(const Roll& roll) noexcept;
void loopSelection(Roll& roll);
void seekToSelection(Roll& roll);

// The tick range the selected notes cover in the song, in the pass on show. Empty when nothing is selected.
struct SongRange {
    Tick start = 0, end = 0;
    int low = 127, high = 0;
    bool empty() const noexcept { return end <= start; }
};
SongRange selectedRange(const Roll& roll);

}  // namespace bitlody::ui::roll
