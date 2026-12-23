#pragma once
// Moving the visible part, the same in all parts of the piano roll: the note area, the keys, the ruler and the lanes.
//
// The wheel scrolls, with Shift sideways; Ctrl/Cmd zooms the time around the pointer, with Shift the height of the
// rows. While something is dragged to the edge of a view the picture goes on by itself, the faster the farther.
#include <juce_gui_basics/juce_gui_basics.h>

namespace bitlody::ui::roll {

class Roll;

// x, y: the pointer in the coordinates of the note area. What it does is up to the keys; Alt is left to the caller.
void navigate(Roll& roll, float x, float y, juce::ModifierKeys mods, const juce::MouseWheelDetails& wheel);
void pinch(Roll& roll, float x, float y, juce::ModifierKeys mods, float factor);

// Units per second for a drag that began at `start` and is at `at` now, in a view of this length. A drag that begins
// close to the edge has to go outwards first.
double edgeSpeed(float at, float start, float length) noexcept;

}  // namespace bitlody::ui::roll
