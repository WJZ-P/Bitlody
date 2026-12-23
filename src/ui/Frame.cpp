#include "ui/Frame.h"

#include "gfx/SoftRenderer.h"

namespace bitlody::ui {

bool FrameMaker::make(double now, int width, int height, float scale, gfx::DrawList& out, bool force) {
    if (!ui_.frameRequested && !force) {
        last_ = now;            // no jump in dt after a pause
        return false;
    }
    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    const double dt = last_ < 0 ? 1.0 / 60.0 : std::clamp(now - last_, 0.0, 0.1);
    last_ = now;
    ui_.now = now;
    ui_.frameRequested = false;
    tickTree(root_, dt);

    out.reset(width, height, scale, ui_.theme->window);
    gfx::Canvas canvas(out, ui_.gfx);
    canvas.time = now;
    drawTree(root_, canvas);
    lastMs_ = juce::Time::getMillisecondCounterHiRes() - t0;
    ++frames_;
    return true;
}

gfx::Image renderView(UiContext& ui, View& view, float scale) {
    gfx::DrawList list;
    list.reset(juce::roundToInt(static_cast<float>(view.getWidth()) * scale), juce::roundToInt(static_cast<float>(view.getHeight()) * scale), scale, ui.theme->window);
    gfx::Canvas canvas(list, ui.gfx);
    canvas.time = ui.now;
    canvas.pushOffset(static_cast<float>(-view.getX()) - view.slideX, static_cast<float>(-view.getY()) - view.slideY);
    drawTree(view, canvas);
    return gfx::renderToImage(list, ui.gfx.atlas);
}

}  // namespace bitlody::ui
