#pragma once
// Chord progressions: read them from text, voice them smoothly, recognise them in existing notes.
//
//     const auto song = music::parseProgression("vi IV | I V7/vi", key);
//     if (!song) return song.error();
//     const auto voicings = music::voiceChords(*song);      // one list of pitches per chord
#include "core/Model.h"
#include "core/Music.h"
#include "core/Result.h"

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace bitlody::music {

// ------------------------------------------------------------------------------------------- keys
// The seven notes of a key as semitones above its root. Scales with more or fewer notes (pentatonic, blues,
// chromatic...) stand for the major or natural minor scale with the same third.
std::array<int, 7> scaleDegrees(const Key& key);

// Names as a musician writes them in this key: Bb in F major, C# in D minor.
std::string spellPitchClass(int pitchClass, const Key& key);        // "Bb"
std::string spellPitch(int pitch, const Key& key);                  // "Bb3"

// ------------------------------------------------------------------------------------ progressions
struct ChordSpan {
    Chord chord;                        // without intervals: nothing sounds ("N.C.")
    Tick start = 0, length = 0;

    Tick end() const noexcept { return start + length; }
    bool silent() const noexcept { return chord.intervals.empty(); }
};

struct Progression {
    std::vector<ChordSpan> chords;      // in order and without gaps, the first one starts at 0
    Meter meter;

    Tick length() const noexcept { return chords.empty() ? 0 : chords.back().end(); }
    const ChordSpan* at(Tick tick) const noexcept;      // nullptr before the start and after the end
};

// Reads a progression. Every chord lasts one bar, unless bar lines or lengths say otherwise:
//
//     Am F C G              four bars
//     Am | F G | C | G7     two chords in the second bar share it equally; three in a 4/4 bar get 2 + 1 + 1 beats
//     Am . . F | C          "." lets the chord before it go on: three beats of Am, one of F
//     Am:3 G:1 | F          lengths in beats (quarter notes)
//     Am | % | F            "%" plays the bar before it again
//     N.C.                  silence
//
// Chords are symbols (Am7, F#m7b5, Bbmaj9, C/E, see parseChord) or degrees of the key:
//
//     vi IV I V7            upper case major, lower case minor; ii and vii are diminished where the scale asks for it
//     bVII, #iv°, viiø7     b counts from the major scale (bVI in C minor is Ab, like VI), # from the scale of the key
//     V7/ii, vii°/V         a dominant of another degree;  I/3, IV/V: another degree in the bass
//     6 4 1 5, 6415         numbers stand for the triads of the scale
//
// Commas, dashes and arrows between chords are ignored.
Result<Progression> parseProgression(std::string_view text, const Key& key, const Meter& meter = {});

// One chord of that notation: "F#m7b5", "V7/ii" or "4". Empty when it is neither a symbol nor a degree.
std::optional<Chord> readChord(std::string_view text, const Key& key);

// The same notation with chord symbols, one cell per bar: "Am | F G | C | G7". Without bar lines when the last bar is
// not complete: "Am:4 F:2". parseProgression() reads both back.
std::string printProgression(const Progression& progression);

// ---------------------------------------------------------------------------------------- voicings
struct VoicingOptions {
    int low = 52, high = 76;            // the voices stay between these pitches (E3 to E5)
    int voices = 0;                     // 2 to 6; 0 = three for triads, four for richer chords
    bool smooth = true;                 // every voice moves as little as possible; false = root position throughout
    bool open = false;                  // spread the voices over more than an octave
    bool loop = true;                   // the last chord leads back to the first
};

// One voicing per chord, from low to high; empty for silent ones. Extensions win over the fifth when there are
// more notes than voices. The bass of a slash chord comes lowest.
std::vector<std::vector<int>> voiceChords(const Progression& progression, const VoicingOptions& options = {});

// The lowest pitch from `low` on that plays the root, or the bass of a slash chord.
int bassPitch(const Chord& chord, int low) noexcept;

// ------------------------------------------------------------------------------------- recognition
// The chord that notes form or outline between two ticks. Passing notes are tolerated. Empty when there is none.
std::optional<Chord> recogniseChord(const std::vector<Note>& notes, Tick from, Tick to, const Key& key);

// The chords of a clip, bar by bar, or half a bar where they change that fast. Bars without notes are silent; bars
// whose notes form no chord continue the one before.
Progression recogniseProgression(const std::vector<Note>& notes, Tick length, const Key& key, const Meter& meter = {});

}  // namespace bitlody::music
