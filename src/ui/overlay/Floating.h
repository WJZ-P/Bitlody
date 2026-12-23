#pragma once
// The look and the motion shared by everything that floats: menus, popups, dialogs, tooltips, toasts.
#include "ui/View.h"
#include "ui/overlay/Placement.h"

#include <utility>

namespace bitlody::ui {

// Views are clipped to their bounds, so a floating view is this much larger than its box on every side:
// that is where the shadow goes.
inline constexpr int kShadowRoom = 30;

// How much of something is there, 0..1, on its way in or out. Can turn around at any moment.
class Presence {
public:
    Presence(float secondsIn, float secondsOut) noexcept : in_(secondsIn), out_(secondsOut) {}

    void show(bool atOnce = false) noexcept { shown_ = true; if (atOnce) value_ = 1.0f; }
    void hide(bool atOnce = false) noexcept { shown_ = false; if (atOnce) value_ = 0.0f; }

    bool shown() const noexcept { return shown_; }                          // here, or on the way in
    bool gone() const noexcept { return !shown_ && value_ <= 0.0f; }
    bool moving() const noexcept { return value_ != (shown_ ? 1.0f : 0.0f); }
    float linear() const noexcept { return value_; }
    float eased() const noexcept { const float u = 1.0f - value_; return 1.0f - u * u * u; }

    bool step(double dt) noexcept {
        if (!moving()) return false;
        value_ = shown_ ? std::min(1.0f, value_ + static_cast<float>(dt) / in_) : std::max(0.0f, value_ - static_cast<float>(dt) / out_);
        return true;
    }

private:
    float value_ = 0.0f, in_, out_;
    bool shown_ = false;
};

// The box itself: soft shadow, rounded body with a lit upper edge, fine outline.
void drawFloatingBox(Canvas& c, const Theme& theme, RectF box, float radius);
void drawFloatingShadow(Canvas& c, const Theme& theme, RectF box, float radius);
void drawFloatingBody(Canvas& c, const Theme& theme, RectF box, float radius);
struct BodyFill { Color top, bottom; };
BodyFill bodyFill(const Theme& theme);

// A row under the pointer or chosen with the keyboard. `amount` 0..1 fades it in.
void drawRowHighlight(Canvas& c, const Theme& theme, RectF row, float amount, bool danger = false);
Color rowFill(const Theme& theme, bool danger = false);

// What is written in the rows of menus and of the palette, with and without the highlight behind it. The theme's own
// colours are chosen for panels; these can be read on both.
struct RowInk { Color text, detail, typed, danger, icon; };
RowInk rowInk(const Theme& theme, bool highlighted);

// The parts of an unfolding box: everything behind the moving front is complete, the last cells before
// it get thinner and thinner, like a pixel curtain. `x`, `y`: position of the canvas origin in the window;
// the cells of Canvas::setDissolve lie on a grid that starts there.
struct UnfoldStrip { RectF clip; float dissolve; };
struct UnfoldStrips { UnfoldStrip strips[7]; int count = 0; };
UnfoldStrips unfoldStrips(RectF box, Edge from, float progress, float scale, float x, float y);

// Draws `draw()` as far as it has unfolded.
template <class Draw>
void drawUnfolding(Canvas& c, RectF box, Edge from, float progress, float x, float y, Draw&& draw) {
    if (progress >= 1.0f) {
        draw();
        return;
    }
    const UnfoldStrips parts = unfoldStrips(box, from, progress, c.scale(), x, y);
    for (int i = 0; i < parts.count; ++i) {
        const gfx::ScopedClip clip(c, parts.strips[i].clip);
        c.setDissolve(parts.strips[i].dissolve);
        draw();
    }
    c.setDissolve(0.0f);
}

// Units to scroll for a wheel event: 48 per notch, one to one for trackpads.
float wheelUnits(float delta, const juce::MouseWheelDetails& wheel) noexcept;

}  // namespace bitlody::ui
