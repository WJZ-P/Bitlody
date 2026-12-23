#pragma once
// How cells look. All parts of the step grid draw with these, so that a lit step has the same colour in the grid, in
// the value lane and in the previews of the menus.
#include "ui/Theme.h"
#include "ui/View.h"
#include "ui/stepgrid/StepPattern.h"

namespace bitlody::ui::stepgrid {

namespace steplook {

inline constexpr float kGap = 3.0f, kRowGap = 10.0f, kRadius = 5.0f;        // between columns, between rows

// The face of a dark cell; every other beat has the warm tint that players know from drum machines.
Color dark(const Theme& theme, bool offBeat) noexcept;
// The colour of a lit one: soft hits are closer to the dark face, accents are brighter than the row itself.
Color lit(const Theme& theme, Color row, Color dark, int velocity, bool muted) noexcept;

float radius(const Theme& theme, RectF cell) noexcept;
void drawDark(Canvas& c, const Theme& theme, RectF cell, Color face, float lamp);              // lamp 0..1: the playhead is here
void drawLit(Canvas& c, const Theme& theme, RectF cell, Color face, float lamp);
// A lit step with everything that can be special about it: chance, repeats, and notes beside the grid.
void drawStep(Canvas& c, const Theme& theme, RectF cell, float columnWidth, const Step& step, const StepTable& table, const StepLayout& layout, Color row, Color dark, float lamp);

}  // namespace steplook
}  // namespace bitlody::ui::stepgrid
