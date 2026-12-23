#pragma once
// Turns a view tree into a draw list, once per screen refresh and only when something changed.
#include "gfx/Image.h"
#include "ui/View.h"

namespace bitlody::ui {

class FrameMaker {
public:
    FrameMaker(UiContext& context, View& root) : ui_(context), root_(root) {}

    // `now` in seconds, monotonic. width/height: physical pixels of the target. Returns false (and
    // leaves `out` alone) when nothing asked for a new frame.
    bool make(double now, int width, int height, float scale, gfx::DrawList& out, bool force = false);

    double lastMs() const noexcept { return lastMs_; }              // CPU time of the last frame
    int frames() const noexcept { return frames_; }

private:
    UiContext& ui_;
    View& root_;
    double last_ = -1.0, lastMs_ = 0.0;
    int frames_ = 0;
};

// Convenience for tests, ui_shot and the screenshot command: draws the tree as it is now with the
// software renderer.
gfx::Image renderView(UiContext& context, View& view, float scale);

}  // namespace bitlody::ui
