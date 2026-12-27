#include "ui/overlay/AiCursor.h"

#include "ui/Particles.h"

#include <algorithm>
#include <cmath>

namespace bitlody::ui {

namespace fonts = gfx::fonts;

namespace {
constexpr float kMarkSize = 16.0f, kTagHeight = 17.0f, kMaxLabel = 220.0f;
constexpr double kStays = 2.0;
constexpr float kTrailStep = 9.0f;
}  // namespace

AiCursor::AiCursor(UiContext& context) : View(context) {
    id = "ai_cursor";
    setInterceptsMouseClicks(false, false);
    setVisible(false);
}

gfx::Point AiCursor::seat(RectF p) const {
    // On the upper edge, near its beginning. Inside, when there is no room above.
    const float window = area().w, width = kMarkSize + (label_.empty() ? 0.0f : labelWidth_ + 4.0f);
    const float x = std::clamp(p.x + std::min(6.0f, p.w * 0.1f), 4.0f, std::max(4.0f, window - width - 4.0f));
    const float above = p.y - kMarkSize + 1.0f;
    return {x, std::clamp(above >= 2.0f ? above : p.y + 3.0f, 2.0f, std::max(2.0f, area().h - kMarkSize - 2.0f))};
}

void AiCursor::moveTo(RectF place, std::string label) {
    place_ = place;
    idle_ = false;
    leavesAt_ = -1.0;
    logo_.setMood(BrandAnimation::Mood::working);
    label = ui.gfx.text.elide(fonts::small, label, kMaxLabel);
    if (label != label_) {
        label_ = std::move(label);
        labelWidth_ = label_.empty() ? 0.0f : std::ceil(ui.gfx.text.measure(fonts::small, label_)) + 12.0f;
    }
    const auto to = seat(place_);
    x_.set(to.x);
    y_.set(to.y);
    width_.set(labelWidth_);
    if (!isActive()) {                      // appears where it is needed instead of flying in from somewhere
        x_.snap(to.x);
        y_.snap(to.y);
        width_.snap(labelWidth_);
        trailX_ = to.x;
        trailY_ = to.y;
        if (ui.particles != nullptr) ui.particles->assemble({to.x, to.y, kMarkSize, kMarkSize}, theme().ai);
    }
    shown_.set(1.0f);
    setVisible(true);
    requestFrame();
}

void AiCursor::idle() {
    if (!isActive() || idle_) return;
    idle_ = true;
    leavesAt_ = -1.0;
    logo_.setMood(BrandAnimation::Mood::idle);
    requestFrame();
}

void AiCursor::hide() {
    if (!isActive()) return;
    shown_.set(0.0f);
    if (ui.particles != nullptr) ui.particles->crumble({x_, y_, kMarkSize, kMarkSize}, theme().ai);
    requestFrame();
}

void AiCursor::tick(double dt) {
    if (idle_ && isActive()) {
        if (leavesAt_ < 0) leavesAt_ = ui.now + kStays;
        else if (ui.now >= leavesAt_ - 0.001) hide();
    }
    if (ui.reducedMotion)
        for (Spring* s : {&x_, &y_, &width_, &shown_}) s->snap(s->target());
    bool busy = false;
    for (Spring* s : {&x_, &y_, &width_, &shown_}) busy = s->step(dt) || busy;
    if (busy) requestFrame();
    if (ui.particles != nullptr && isActive() && std::hypot(x_ - trailX_, y_ - trailY_) >= kTrailStep) {
        ui.particles->trail(trailX_ + kMarkSize / 2, trailY_ + kMarkSize - 4.0f, x_ + kMarkSize / 2, y_ + kMarkSize - 4.0f, theme().ai);
        trailX_ = x_;
        trailY_ = y_;
    }
    if (!isActive() && shown_ <= 0.0f) {
        setVisible(false);
        stopTimer();
        return;
    }
    double wait = logo_.step(ui.now, ui.reducedMotion);
    if (idle_ && isActive()) {
        const double left = std::max(0.0, leavesAt_ - ui.now);
        wait = wait < 0 ? left : std::min(wait, left);
    }
    if (wait < 0) stopTimer();
    else startTimer(std::max(1, static_cast<int>(std::ceil(wait * 1000.0))));
}

void AiCursor::draw(Canvas& c) {
    const gfx::ScopedAlpha fade(c, std::clamp(static_cast<float>(shown_), 0.0f, 1.0f));
    const bool gliding = x_.moving() || y_.moving();
    c.setSnap(!gliding);
    if (width_ > 1.0f) {
        const RectF tag{x_ + kMarkSize + 2.0f, y_ + kMarkSize - kTagHeight - 1.0f, width_, kTagHeight};
        c.shadow(tag.moved(0, 1.5f), kTagHeight / 2, 5, theme().shadow.fade(0.7f));
        c.box(tag, theme().ai, kTagHeight / 2);
        const gfx::ScopedClip clip(c, tag);
        c.text(fonts::small, tag.x + 6.0f, tag.cy() + gfx::TextEngine::capHeight(fonts::small) / 2, label_, theme().textOnAccent);
    }
    // Snap the note to pixels, even while the label glides.
    c.setSnap(true);
    logo_.draw(c, theme(), std::round(x_), std::round(y_), kMarkSize);
}

}  // namespace bitlody::ui
