#pragma once
// Little square particles, the pixel accent of the interface. Coordinates are those of the main view
// (use View::areaIn(root) to convert). Everything here is decoration: it must never delay or hide content.
#include "ui/View.h"

namespace bitlody::ui {

class Particles : public View {
public:
    using View::View;
    virtual void sparkle(float x, float y, Color c, int count = 6) = 0;                 // a note was triggered or a switch turned on
    virtual void crumble(RectF area, Color c) = 0;                                      // something was deleted: dust from its area
    virtual void assemble(RectF area, Color c) = 0;                                     // something was created: squares fly in
    virtual void trail(float x0, float y0, float x1, float y1, Color c) = 0;            // the AI cursor travels
};

}  // namespace bitlody::ui
