#pragma once
// Chords as shapes to stamp into the piano roll, and the names of the chords that are there.
#include "core/Model.h"

#include <string>
#include <vector>

namespace bitlody::ui::roll {

struct ChordShape {
    const char* id;
    const char* name;                   // of a chord on C: "Cm7"; for shapes in the scale a description
    const char* nameZh;
    std::vector<int> steps;             // semitones above the root
    bool inScale = false;               // steps count notes of the scale instead: the chord fits to every root
};
const std::vector<ChordShape>& chordShapes();
const ChordShape* findChordShape(const std::string& id);

// The keys to press for this root, from the lowest up. Those above the last key are left out.
std::vector<int> chordPitches(const ChordShape& shape, int root, const Key& key);

}  // namespace bitlody::ui::roll
