#pragma once
// The grid that notes snap to, and the way note lengths are written.
//
// Lines start anew at every bar, so that they also fit to 7/8 and to changes of the meter. With the setting
// "follows the zoom" (EditorState::grid = 0) the step is the finest one that can be told apart on the screen.
#include "api/EditorState.h"
#include "core/TempoMap.h"

#include <array>
#include <string>

namespace bitlody::ui::roll {

class Grid {
public:
    // 1/1 to 1/64, and the shortcuts that choose them.
    struct Value { Tick ticks; const char* name; const char* shortcut; };
    static constexpr std::array<Value, 7> kValues = {{{3840, "1/1", "grid.1"}, {1920, "1/2", "grid.2"}, {960, "1/4", "grid.4"}, {480, "1/8", "grid.8"}, {240, "1/16", "grid.16"}, {120, "1/32", "grid.32"}, {60, "1/64", "grid.64"}}};
    static constexpr double kRoomy = 16.0, kTight = 12.0;       // units: finer steps come in at the first, and go at the second

    // Chooses the step. unitsPerTick: the zoom the view is at or going to.
    void update(const EditorState& editor, double unitsPerTick) noexcept;
    Tick step() const noexcept { return triplets_ ? straight_ * 2 / 3 : straight_; }
    Tick straight() const noexcept { return straight_; }        // without the triplets
    bool triplets() const noexcept { return triplets_; }

    // Lines around a place in the song.
    Tick down(const TempoMap& tempo, Tick song) const noexcept;
    Tick next(const TempoMap& tempo, Tick song) const noexcept;         // the first line behind it
    Tick nearest(const TempoMap& tempo, Tick song) const noexcept;

    std::string name(bool chinese) const;                       // "1/16", "1/16 三连音"

private:
    Tick straight_ = kTicks16th;
    bool triplets_ = false;
};

// "1/8", "1/8." for dotted ones, "1/8T" for triplets, "2 bars", or a number of beats.
std::string lengthText(Tick ticks, Tick bar, bool chinese);

}  // namespace bitlody::ui::roll
