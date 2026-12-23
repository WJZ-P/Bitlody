#pragma once
// What the note area, the lanes and the ruler have in common: lines of the grid, the parts of the song outside of
// the clip, and the playhead. Everything is drawn from Roll::time.
#include "gfx/Canvas.h"
#include "ui/Theme.h"

namespace bitlody::ui::roll {

class Roll;

// Vertical lines at bars, beats and grid steps; levels that would be closer than 6 units are left out.
void drawGridLines(gfx::Canvas& c, const Theme& theme, const Roll& roll, gfx::RectF r, float strength = 1.0f);
// Shades what lies before and behind the clip, and marks its edges and the seams of a loop.
void drawClipEdges(gfx::Canvas& c, const Theme& theme, const Roll& roll, gfx::RectF r);
// The line itself and the light behind it. Nothing when it is not on show.
void drawPlayhead(gfx::Canvas& c, const Theme& theme, const Roll& roll, gfx::RectF r);

}  // namespace bitlody::ui::roll
