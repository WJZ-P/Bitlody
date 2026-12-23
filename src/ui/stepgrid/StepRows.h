#pragma once
// The rows of the step grid: the pads of a drum machine, the named notes of another kit (a sampler with slices, a drum
// set of a sound font), or, for everything that plays melodies, the pitches in use and those of the scale around them.
#include "core/Model.h"
#include "ui/stepgrid/StepPattern.h"

#include <string>
#include <vector>

namespace bitlody::ui::stepgrid {

struct StepRow {
    int pitch = 60;
    int pad = -1;                       // place in drumPads(), for the drum machine only
    std::string name;                   // in the language of the interface
    int color = 0;                      // of the palette
    bool black = false, root = false;   // melodic rows: a black key, the root of the scale

    friend bool operator==(const StepRow& a, const StepRow& b) { return a.pitch == b.pitch && a.pad == b.pad && a.color == b.color && a.black == b.black && a.root == b.root && a.name == b.name; }
};

struct StepRows {
    enum class Kind { melodic, kit, drumMachine };
    Kind kind = Kind::melodic;
    DeviceId device;                    // the instrument that plays them; none on a track without one
    std::vector<StepRow> rows;          // from top to bottom
    StepTable::RowOfPitch rowOfPitch{};

    int count() const noexcept { return static_cast<int>(rows.size()); }
    const StepRow& operator[](int row) const { return rows[static_cast<std::size_t>(row)]; }
    int find(int pitch) const noexcept { return pitch < 0 || pitch > 127 ? StepTable::kNoRow : rowOfPitch[static_cast<std::size_t>(pitch)]; }
};

struct RowOptions {
    bool usedOnly = false;              // only rows with notes
    bool chinese = false;
    // Rows that were there a moment ago stay when their last note goes, so that nothing moves under the pointer.
    // Give the old ones as long as the clip and usedOnly are the same.
    const StepRows* before = nullptr;
    std::vector<int> also;              // pitches that need a row in any case: what an AI proposes
};
StepRows readRows(const Project& project, const Track& track, const Clip& clip, const RowOptions& options);

// Writes one setting of a pad into the state of a drum machine: "level", "pan", "name", "sample".
void setPad(Project& project, DeviceId drums, int pad, const char* key, Json value);

}  // namespace bitlody::ui::stepgrid
