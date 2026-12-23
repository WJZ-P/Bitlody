#include "ui/main/WindowMarks.h"

#include "ui/controls/Paint.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace bitlody::ui {

namespace fonts = gfx::fonts;

namespace {

RectF between(RectF a, RectF b, float t) noexcept { return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.w + (b.w - a.w) * t, a.h + (b.h - a.h) * t}; }

// An arc along each rounded corner that runs on a little on both sides.
void drawCorners(Canvas& c, RectF r, float radius, Color color) {
    constexpr float kLine = 1.5f, kRun = 4.0f;
    const std::array<float, 2> xs = {r.x + radius, r.right() - radius}, ys = {r.y + radius, r.bottom() - radius};
    c.ring(xs[0], ys[0], radius, kLine, 270.0f, 360.0f, color);
    c.ring(xs[1], ys[0], radius, kLine, 0.0f, 90.0f, color);
    c.ring(xs[1], ys[1], radius, kLine, 90.0f, 180.0f, color);
    c.ring(xs[0], ys[1], radius, kLine, 180.0f, 270.0f, color);
    for (const float y : {r.y, r.bottom() - kLine}) {
        c.rect({xs[0], y, kRun, kLine}, color);
        c.rect({xs[1] - kRun, y, kRun, kLine}, color);
    }
    for (const float x : {r.x, r.right() - kLine}) {
        c.rect({x, ys[0], kLine, kRun}, color);
        c.rect({x, ys[1] - kRun, kLine, kRun}, color);
    }
}

}  // namespace

WindowMarks::WindowMarks(UiContext& context) : View(context) { setInterceptsMouseClicks(false, false); }

RectF WindowMarks::corners() const { return between(from_, to_, travel_.easeOut()); }

void WindowMarks::setActive(const View* panel, RectF area, RectF visible) {
    visible_ = visible;
    if (panel != panel_) {
        from_ = panel_ != nullptr ? corners() : area;
        panel_ = panel;
        if (ui.reducedMotion) travel_.finish();
        else travel_.restart();
        requestFrame();
    }
    to_ = area;
    if (travel_.done()) from_ = area;
}

void WindowMarks::showDrop(const std::string& icon, const std::string& text) {
    dropIcon_ = icon;
    dropText_ = text;
    drop_.set(1.0f);
    requestFrame();
}

void WindowMarks::hideDrop() {
    drop_.set(0.0f);
    requestFrame();
}

void WindowMarks::point(RectF area, Color color) {
    target_ = area;
    targetColor_ = color;
    ring_.restart();
    requestFrame();
}

void WindowMarks::tick(double dt) {
    if (ui.reducedMotion) drop_.snap(drop_.target());
    bool moving = travel_.step(dt);
    moving = drop_.step(dt) || moving;
    moving = ring_.step(dt) || moving;
    if (moving) requestFrame();
}

void WindowMarks::draw(Canvas& c) {
    const Theme& t = theme();
    if (panel_ != nullptr && !to_.empty()) {
        const gfx::ScopedClip free(c, visible_);
        c.setSnap(travel_.done());
        drawCorners(c, corners(), t.panelRadius, t.accent.fade(0.85f));
        c.setSnap(true);
    }
    if (!ring_.done()) {
        // Two rings one after the other, so that the eye catches the movement and not only the colour.
        const float gone = ring_.linear(), radius = t.clipRadius + 2.0f;
        for (const float delay : {0.0f, 0.22f}) {
            const float p = std::clamp((gone - delay) / (1.0f - delay), 0.0f, 1.0f), u = 1.0f - p;
            if (p <= 0.0f && delay > 0.0f) continue;
            const float spread = ui.reducedMotion ? 2.0f : 2.0f + 12.0f * (1.0f - u * u);
            c.setSnap(false);
            c.outline(target_.inset(-spread), targetColor_.fade(u), radius + spread * 0.6f, 2.0f);
            c.setSnap(true);
        }
        c.box(target_, targetColor_.withAlpha(0.16f * (1.0f - gone)), radius);
        c.glow(target_, radius, 14.0f, targetColor_.fade(0.35f * t.glow * (1.0f - gone)));
    }
    if (drop_ > 0.01f) {
        const gfx::ScopedAlpha there(c, std::min(1.0f, drop_.value()));
        const RectF r = area().inset(6.0f);
        c.box(r, t.window.withAlpha(0.55f), t.panelRadius + 2.0f);
        c.box(r, t.accent.withAlpha(0.08f), t.panelRadius + 2.0f);
        c.outline(r, t.accent, t.panelRadius + 2.0f, 2.0f);
        const float w = c.measure(fonts::title, dropText_) + 74.0f;
        const RectF box{std::round(r.cx() - w / 2.0f), std::round(r.cy() - 26.0f + (1.0f - drop_) * 6.0f), w, 52.0f};
        c.shadow(box.moved(0.0f, 5.0f), t.popupRadius, 20.0f, t.shadow);
        c.box(box, t.popup, t.popupRadius);
        c.outline(box, t.accent.withAlpha(0.6f), t.popupRadius);
        c.icon(dropIcon_, box.x + 18.0f, box.cy() - 11.0f, 22.0f, t.accent);
        c.textIn(fonts::title, {box.x + 52.0f, box.y, box.w - 60.0f, box.h}, dropText_, t.text);
    }
}

}  // namespace bitlody::ui
