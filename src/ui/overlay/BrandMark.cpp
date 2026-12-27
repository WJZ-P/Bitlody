#include "ui/overlay/BrandMark.h"

#include <algorithm>
#include <cmath>

namespace bitlody::ui {

void BrandAnimation::setMood(Mood mood) noexcept {
    if (mood == mood_) return;
    mood_ = mood;
    phase_ = 0;
    until_ = -1.0;
}

double BrandAnimation::step(double now, bool still) noexcept {
    if (still || mood_ == Mood::sleeping) {
        phase_ = 0;
        until_ = -1.0;
        return -1.0;
    }
    const double period = mood_ == Mood::idle ? 1.2 : mood_ == Mood::working ? 0.14 : 0.28;
    if (until_ < 0.0 || now - until_ > 1.0) {         // don't replay frames missed while the panel was hidden
        until_ = now + period;
    } else {
        while (now >= until_ - 0.004) {
            phase_ = (phase_ + 1) % 4;
            until_ += period;
        }
    }
    return until_ - now;
}

void BrandAnimation::draw(Canvas& c, const Theme& t, float x, float y, float size) const {
    constexpr float levels[] = {1.0f, 0.84f, 0.68f, 0.84f};
    const float pulse = levels[phase_];
    if (mood_ == Mood::idle || mood_ == Mood::sleeping) {
        const gfx::ScopedAlpha light(c, mood_ == Mood::sleeping ? 0.63f : 0.8f + 0.2f * pulse);
        c.brand(x, y, size);
        return;
    }

    c.brand(x, y, size);
    // The lower right of the tile is clear of the note, even in the 16 px version.
    const float u = size / 16.0f, cx = x + 12.75f * u, cy = y + 12.25f * u;
    if (mood_ == Mood::working) {
        constexpr float heights[] = {2.0f, 3.5f, 1.5f, 2.5f};
        for (int i = 0; i < 3; ++i) {
            const float h = heights[(i + phase_) % 4] * u;
            c.rect({x + static_cast<float>(10 + i * 2) * u, y + 14.0f * u - h, u, h}, t.ai);
        }
    } else if (mood_ == Mood::happy) {
        c.iconIn("check", {cx - 3.0f * u, cy - 3.0f * u, 6.0f * u, 6.0f * u}, 6.0f * u, t.good.fade(pulse));
    } else {
        const Color light = mood_ == Mood::recording ? t.record : mood_ == Mood::playing ? t.play : t.ai;
        c.circle(cx, cy, 1.6f * u, light.fade(pulse));
    }
}

BrandMark::BrandMark(UiContext& context) : View(context) {
    id = "mascot";                                  // Stable automation id, independent of the artwork.
    setInterceptsMouseClicks(false, false);
}

void BrandMark::setMood(Mood mood) {
    if (mood == logo_.mood()) return;
    logo_.setMood(mood);
    requestFrame();
}

void BrandMark::tick(double) {
    if (const double wait = logo_.step(ui.now, ui.reducedMotion); wait < 0) stopTimer();
    else startTimer(std::max(1, static_cast<int>(std::ceil(wait * 1000.0))));
}

void BrandMark::timerCallback() {
    stopTimer();
    if (isShowing()) requestFrame();
}

void BrandMark::draw(Canvas& c) {
    const float s = std::min(area().w, area().h);
    logo_.draw(c, theme(), (area().w - s) / 2, (area().h - s) / 2, s);
}

}  // namespace bitlody::ui
