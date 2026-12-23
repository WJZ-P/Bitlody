#pragma once
// Where floating boxes go: next to the thing they belong to, and always inside the window. Pure
// geometry in units, without views, so that it can be tested by itself.
#include "gfx/Geometry.h"

namespace bitlody::ui {

using gfx::RectF;

// The side of a box that touches the thing it belongs to. The box unfolds away from it.
enum class Edge { top, bottom, left, right };

struct Placed {
    RectF box;
    Edge from = Edge::top;
};

inline constexpr float kWindowMargin = 6.0f;       // floating boxes keep this distance to the window's edge

// Below the anchor with aligned left edges; above it when there is more room, moved sideways when needed.
Placed placeBelow(RectF anchor, float w, float h, RectF window, float gap = 3.0f);

// With a corner at the pointer: to the right and below unless the window ends there.
Placed placeAtPointer(float x, float y, float w, float h, RectF window);

// Beside a menu row: to the right if possible. `inset`: distance from the top of the box to its first row,
// so that this row lines up with the one it belongs to.
Placed placeBeside(RectF row, float w, float h, RectF window, bool preferRight, float overlap, float inset);

// Centred below or above something small, for tooltips and the value bubble.
Placed placeCentred(RectF anchor, float w, float h, RectF window, bool preferAbove, float gap);

// The largest box that fits into the window next to the anchor, for limiting the height of long menus.
float roomBelow(RectF anchor, RectF window, float gap = 3.0f);

// While the pointer travels from `apex` to a submenu it crosses other rows. True when `p` is on the way,
// that is inside the triangle between the apex and the near side of the submenu.
bool headsFor(RectF submenu, float apexX, float apexY, float px, float py);

}  // namespace bitlody::ui
