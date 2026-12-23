#include "ui/pianoroll/Chords.h"

#include "core/Music.h"

#include <algorithm>

namespace bitlody::ui::roll {

const std::vector<ChordShape>& chordShapes() {
    static const std::vector<ChordShape> shapes = {
        {"scale3", "Triad of the scale", "音阶内三和弦", {0, 2, 4}, true},
        {"scale7", "Seventh of the scale", "音阶内七和弦", {0, 2, 4, 6}, true},
        {"scale9", "Ninth of the scale", "音阶内九和弦", {0, 2, 4, 6, 8}, true},
        {"major", "Major", "大三和弦", {0, 4, 7}},
        {"minor", "Minor", "小三和弦", {0, 3, 7}},
        {"dim", "Diminished", "减三和弦", {0, 3, 6}},
        {"aug", "Augmented", "增三和弦", {0, 4, 8}},
        {"sus2", "Suspended 2nd", "挂二和弦", {0, 2, 7}},
        {"sus4", "Suspended 4th", "挂四和弦", {0, 5, 7}},
        {"power", "Power chord", "强力和弦", {0, 7, 12}},
        {"maj7", "Major 7th", "大七和弦", {0, 4, 7, 11}},
        {"m7", "Minor 7th", "小七和弦", {0, 3, 7, 10}},
        {"7", "Dominant 7th", "属七和弦", {0, 4, 7, 10}},
        {"m7b5", "Half diminished", "半减七和弦", {0, 3, 6, 10}},
        {"add9", "Added 9th", "加九和弦", {0, 4, 7, 14}},
        {"m9", "Minor 9th", "小九和弦", {0, 3, 7, 10, 14}},
        {"maj9", "Major 9th", "大九和弦", {0, 4, 7, 11, 14}},
        {"octave", "Octave", "八度", {0, 12}},
    };
    return shapes;
}

const ChordShape* findChordShape(const std::string& id) {
    const auto& all = chordShapes();
    const auto it = std::find_if(all.begin(), all.end(), [&](const ChordShape& s) { return id == s.id; });
    return it != all.end() ? &*it : nullptr;
}

std::vector<int> chordPitches(const ChordShape& shape, int root, const Key& key) {
    std::vector<int> out;
    for (const int step : shape.steps) {
        const int pitch = shape.inScale ? stepInScale(root, step, key.root, key.scale) : root + step;
        if (pitch >= 0 && pitch < 128 && (out.empty() || pitch > out.back())) out.push_back(pitch);
    }
    return out;
}

}  // namespace bitlody::ui::roll
