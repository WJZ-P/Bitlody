#pragma once
// What can be shown and drawn below the notes: a property of the notes, or controller data of the clip.
#include "core/Model.h"

#include <string>
#include <vector>

namespace bitlody::ui::roll {

struct LaneKind {
    static constexpr int velocity = -1, chance = -2;            // of the notes; 0..129 as in ControlPoint::kind
    int id = velocity;

    bool ofNotes() const noexcept { return id < 0; }
    int low() const noexcept { return id == velocity ? 1 : 0; }
    int high() const noexcept { return id == chance ? 100 : id == ControlPoint::pitchBend ? 16383 : 127; }
    int usual() const noexcept;                                 // what plays when nothing was drawn, and what a reset brings back
    bool isCentred() const noexcept { return id == ControlPoint::pitchBend || id == 10 || id == 8; }       // grows from the middle
    std::string name(bool chinese) const;                       // "Velocity", "Modulation"
    std::string title(bool chinese) const;                      // short enough for the margin of a lane: "Mod"
    std::string longName(bool chinese) const;                   // with the number: "Modulation (CC 1)"
    std::string valueText(int value) const;                     // "96", "70%", "+50%" for bends, "L20" for the pan position
    friend bool operator==(LaneKind a, LaneKind b) noexcept { return a.id == b.id; }
};

// Those that are used often, in the order of the menu.
const std::vector<LaneKind>& commonLanes();
// Controllers a clip has data for.
std::vector<LaneKind> usedLanes(const MidiContent& content);

}  // namespace bitlody::ui::roll
