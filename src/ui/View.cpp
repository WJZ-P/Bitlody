#include "ui/View.h"

namespace bitlody::ui {

RectF View::areaIn(const juce::Component& ancestor) const {
    const auto r = ancestor.getLocalArea(this, getLocalBounds());
    return {static_cast<float>(r.getX()), static_cast<float>(r.getY()), static_cast<float>(r.getWidth()), static_cast<float>(r.getHeight())};
}

void View::takeFocus() {
    ui.focused = this;
    setWantsKeyboardFocus(true);
    if (isShowing()) grabKeyboardFocus();
    requestFrame();
}

void View::dropFocus() {
    if (ui.focused == this) ui.focused = nullptr;
    if (hasKeyboardFocus(true)) giveAwayKeyboardFocus();
    requestFrame();
}

void tickTree(View& view, double dt) {
    if (!view.isVisible()) return;
    view.tick(dt);
    // By index: a tick may add or remove children.
    for (int i = 0; i < view.getNumChildComponents(); ++i)
        if (auto* child = dynamic_cast<View*>(view.getChildComponent(i))) tickTree(*child, dt);
}

void drawTree(View& view, Canvas& canvas) {
    if (!view.isVisible() || view.opacity <= 0.0f || view.getWidth() <= 0 || view.getHeight() <= 0) return;
    const gfx::ScopedOffset offset(canvas, static_cast<float>(view.getX()) + view.slideX, static_cast<float>(view.getY()) + view.slideY);
    if (!canvas.isVisible(view.area())) return;
    const gfx::ScopedClip clip(canvas, view.area());
    const gfx::ScopedAlpha alpha(canvas, view.opacity);
    view.draw(canvas);
    for (int i = 0; i < view.getNumChildComponents(); ++i)
        if (auto* child = dynamic_cast<View*>(view.getChildComponent(i))) drawTree(*child, canvas);
    view.drawOver(canvas);
}

}  // namespace bitlody::ui
