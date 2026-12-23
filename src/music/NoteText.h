#pragma once
// Notes as text: about two tokens per note, with bar lines that are checked. Made for language models, which write bars
// and note names far more reliably than tick positions, and readable for people too.
//
//     kick/16:  X--- x--- X--- x-x- | %x3
//     bass/8:   A1! A1 A2 A1:2 G1 A1 C2 | %
//     chords/2: Am7 _ | _ C/E
//     lead/8@3: C5:3 B4 A4:4 | [G4 A4 B4]:2 D5:6
//     @4:3.25 E5:0.48v93
//
// VOICES. One line each: name, grid, first bar, usual velocity (all but the name can be left out), then the bars.
//
//     lead/8@3 v90: ... | ... | ...
//
//   /8        a step is an eighth. Straight: 1 2 4 8 16 32 64. Triplets: 2t 4t 8t 16t 32t. Without it the grid is found
//             from the number of steps, which must then be the same in every bar.
//   @3        starts at bar 3 of the song. Without it: the first bar of the clip.
//   v90       the velocity of notes that have none of their own, otherwise 100
//
// Every bar has to add up to exactly one bar of the meter in force there. A token is one step:
//
//   C4 F#3 Bb5        a note. C4 = middle C = 60; octave and accidental are always written, the key changes nothing
//   C4+E4+G4          a chord. Marks behind the last note count for all that have none
//   -                 a rest
//   _                 the note before goes on, across bar lines too, and from one line to the next line of the same
//                     name. Where no note comes before it, it speaks of one that was there before the text
//   C4:3 -:2 _:1.5    lasts so many steps
//   [G4 A4 B4]:2      what is inside shares two steps
//   C4! C4? C4v87     accent (118), soft (64), exact velocity
//   C4p50 C4m         plays with a probability of 50 percent; is muted
//   % %x3             the bar before again; three more times
//
// A bar that contains nothing but "-" or "_" is a whole bar of it.
//
// DRUMS. A line named after a drum (kick snare clap rim hat ohat tom1 tom2 tom3 crash ride... see Drums.h) or a pitch
// (F#2/16:) has one character per step; spaces are free: X accent (118), x hit (100), g ghost (48), 1 to 9 for the
// velocities 14 to 126, - nothing, _ rings on, [xxx] three hits within one step. A hit lasts a sixteenth, or one step
// if that is shorter. Tokens work as well: "xv93 -:3 xp50 5:3". A line whose cells contain note names is not a drum line,
// whatever it is called.
//
// CHORDS. On lines whose name begins with "chord", tokens are symbols or degrees of the key (Am7, C/E, V7/ii), which
// are voiced smoothly. Without a grid they are read like parseProgression() does: the chords of a bar share it.
//
//     chords: Am | F G | C
//
// Chords written note by note (A3+C4+E4) make it an ordinary line.
//
// SINGLE NOTES. A line may start with a place instead of a name: @bar:beat, counted like the position display (from 1,
// in the unit of the meter), or +beats, quarter notes from the start of the clip. The notes on it follow each other
// and their lengths are quarter notes, 0.25 if not given. Nothing is checked against bar lines.
//
//     @9:2.5 C4:0.5 D4:0.25
//     +4.75  kick
//
// ALSO UNDERSTOOD. "// comment"; "[Name]" on a line of its own, which starts the text for another track (see
// splitNoteText); "bars: 8" as a promise that is checked; "." and "r" as rests, commas in chords (C4,E4,G4), other names
// of drums (bd, sd, hh...), "o" for an open hat on the hat line.
//
//   text   = { line [ "//" comment ] newline } ;
//   line   = [ name [ "/" grid ] [ "@" bar ] [ "v" velocity ] ":" ] cell { "|" cell } | place { item } ;
//   place  = "@" bar [ ":" beat ] | "+" beats ;
//   cell   = "%" [ "x" count ] | { item } ;                       (* items of one character need no spaces between them *)
//   item   = ( "-" | "_" | sound { "+" sound } | "[" { item } "]" ) { ":" length | mark } ;
//   sound  = ( pitch | drum | hit | symbol ) { mark } ;           (* hit: on drum lines; symbol: on chord lines *)
//   mark   = "!" | "?" | "v" velocity | "p" percent | "m" ;
//   hit    = "X" | "x" | "g" | "1".."9" ;
#include "core/Model.h"
#include "core/Result.h"
#include "core/TempoMap.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace bitlody::music {

// Where a text belongs. Bars are those of the song, so the same bar has the same number everywhere in the app.
struct NotePlace {
    TempoMap tempo;                     // bars and meters of the song
    Tick origin = 0;                    // song position of tick 0 of the clip content
    Tick first = 0;                     // song position where a text without bar numbers begins
    Key key;                            // spells notes and gives chord degrees their meaning
    bool drums = false;                 // prints drum lines
};
// A looped clip has several places for each note. Its bars get the numbers of the first pass that plays from the start of
// the loop, which is the start of the clip unless the clip has an offset.
NotePlace notePlace(const Project& project, const Clip& clip, bool drums = false);

// ----------------------------------------------------------------------------------------- reading
struct NoteText {
    // Positions are ticks of the clip content, sorted with noteOrder, without ids.
    std::vector<Note> notes;

    // What the text left open about each note, one entry per note. An existing note within these limits counts as the
    // one that was written, so that reading and writing back a clip does not flatten its feel. "x" and "!" cover
    // about 8 velocities up and down, a note without a mark and a chord with a single one 12, "v85" only 2.
    struct Slack {
        std::uint8_t lowestVelocity = 1, highestVelocity = 127;
        bool anyLength = false;         // a hit on a drum, without a length
        bool mayGoOn = false;           // sounds until the text of its voice ends, and maybe longer
    };
    std::vector<Slack> slack;

    // The bars the text speaks about; the notes in them are replaced.
    struct Span {
        Tick start = 0, end = 0;
        int pitch = -1;                 // of a drum line; -1 = all pitches
    };
    std::vector<Span> spans;
    Tick end = 0;                       // the end of the last bar. When that is after the end of the clip or loop, whoever
                                        // applies the text decides if it grows; the notes are there either way

    // Worth telling the author: an assumed grid, chosen voicings, voices of different length.
    std::vector<std::string> remarks;
};

// Reads a text. The error lists all problems, one per line, with line, column or bar, the text in question and what
// was expected. `firstLine` numbers the lines when the text is part of a longer one.
Result<NoteText> parseNoteText(std::string_view text, const NotePlace& place, int firstLine = 1);

// Takes a text for several tracks apart at its "[Name]" lines. Text before the first one has an empty name;
// it is left out when it holds only comments.
struct NoteTextPart {
    std::string name;
    std::string_view text;              // refers to the text that was passed in
    int firstLine = 1;
};
std::vector<NoteTextPart> splitNoteText(std::string_view text);

// ----------------------------------------------------------------------------------------- writing
enum class NoteDetail {
    exact,                              // parseNoteText() returns exactly the same notes
    readable                            // shorter: rounded to the grid and to a few levels, as a musician would write it down
};

// The notes that start in [start, end) of the clip content, widened to whole bars, in the shortest form: voices without
// overlaps, each with the grid that needs the fewest characters, repeated bars as %, single notes as places. Notes that
// began before are shown as "_"; those that ring on after the last bar end with it when readable, and are places when exact.
std::string printNotes(const std::vector<Note>& notes, Tick start, Tick end, const NotePlace& place, NoteDetail detail = NoteDetail::exact);

// A clip for the AI: a comment with bars, meter, key, range and timing, one with the chord of every bar ("?" = none that
// has a name; not for drums), and the readable notes. A looped clip is described once. Bars outside [firstBar, lastBar]
// (song bars from 1, 0 = no limit) are left out.
std::string describeClip(const Clip& clip, const NotePlace& place, int firstBar = 0, int lastBar = 0);

// ---------------------------------------------------------------------------------------- applying
enum class NoteTextMode {
    bars,                               // the text replaces the bars it speaks about; a drum line only its own drum
    all,                                // the text is the whole clip
    merge                               // nothing is removed
};
struct NoteTextChange {
    int added = 0, changed = 0, removed = 0, unchanged = 0;
};

// Writes a text into the notes of a clip as a patch: notes that are already there as written stay untouched, with their
// exact timing and velocity; others at the same place change and keep their id. New notes have no id yet.
NoteTextChange applyNoteText(MidiContent& content, const NoteText& text, const NotePlace& place, NoteTextMode mode = NoteTextMode::bars);

// The notation explained to a language model, for tool descriptions (about 600 tokens).
const char* noteTextGuide() noexcept;

}  // namespace bitlody::music
