#pragma once
// Music theory helpers: note names, scales, chords. Convention: C4 = MIDI note 60.
#include "core/Types.h"

#include <array>

namespace bitlody {

// ------------------------------------------------------------------------------------ Note names
std::string noteName(int pitch, bool flats = false);            // 61 -> "C#4" (or "Db4")
std::string pitchClassName(int pitchClass, bool flats = false); // 1 -> "C#"
std::optional<int> parseNoteName(std::string_view text);        // "C4", "f#3", "Bb-1", "60" -> pitch 0..127
std::optional<int> parsePitchClass(std::string_view text);      // "C", "F#", "Bb" -> 0..11
inline bool isBlackKey(int pitch) noexcept { const int c = static_cast<int>(floorMod(pitch, 12)); return c == 1 || c == 3 || c == 6 || c == 8 || c == 10; }

// ---------------------------------------------------------------------------------------- Scales
struct ScaleDef {
    const char* id;            // "minor"
    const char* name;          // "Natural minor"
    const char* nameZh;        // "自然小调"
    std::vector<int> steps;    // semitones above the root, ascending, starting with 0
};
const std::vector<ScaleDef>& allScales();
const ScaleDef* findScale(std::string_view id) noexcept;        // also accepts common aliases ("aeolian", "maj"...)
bool inScale(int pitch, int root, std::string_view scale) noexcept;
int snapToScale(int pitch, int root, std::string_view scale) noexcept;   // nearest scale note, ties go down
// Moves a pitch by scale steps ("diatonic transpose"). Pitches outside the scale are snapped first.
int stepInScale(int pitch, int steps, int root, std::string_view scale) noexcept;

// ---------------------------------------------------------------------------------------- Chords
struct Chord {
    int root = 0;                  // pitch class
    std::vector<int> intervals;    // semitones above the root, ascending ("m7" -> 0 3 7 10)
    int bass = -1;                 // pitch class of a slash bass, -1 = root
    std::string name;              // normalised name, e.g. "Am7/G"
};
// "C", "Am7", "F#m7b5", "Bbmaj9", "Dsus4", "G7#9", "Cadd9", "Edim7", "Aaug", "C/E", "N.C." is an error.
std::optional<Chord> parseChord(std::string_view text);
// Names the chord formed by the pitches, best guess; empty when there is none.
std::string detectChord(const std::vector<int>& pitches, bool flats = false);

}  // namespace bitlody
