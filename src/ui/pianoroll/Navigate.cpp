#include "ui/pianoroll/Navigate.h"

#include "ui/controls/Scroll.h"
#include "ui/pianoroll/Roll.h"

#include <algorithm>
#include <cmath>

namespace bitlody::ui::roll {

namespace {

double speedAt(float at, float length) noexcept {
    constexpr float kEdge = 20.0f;
    const float depth = at < kEdge ? at - kEdge : at > length - kEdge ? at - (length - kEdge) : 0.0f;
    if (depth == 0.0f) return 0.0;
    const double speed = 60.0 + 840.0 * std::min(1.0, std::abs(static_cast<double>(depth)) / 80.0);
    return depth < 0.0f ? -speed : speed;
}

}  // namespace

double edgeSpeed(float at, float start, float length) noexcept {
    const double speed = speedAt(at, length);
    const bool beganThere = speedAt(start, length) * speed > 0.0;
    return beganThere && std::abs(at - start) < 4.0f ? 0.0 : speed;
}

void navigate(Roll& roll, float x, float y, juce::ModifierKeys mods, const juce::MouseWheelDetails& wheel) {
    // Whole notches glide, the tiny steps of a trackpad are followed one to one.
    const float notches = wheelNotches(wheel);
    const bool smooth = !wheel.isSmooth && std::abs(notches) > 0.7f && !roll.ui.reducedMotion;
    if (mods.isCommandDown()) {
        if (wheel.isInertial) return;
        const double factor = std::pow(1.15, static_cast<double>(notches));
        if (mods.isShiftDown()) roll.rows.zoomAt(factor, y, smooth);
        else roll.time.zoomAt(factor, x, smooth);
    } else {
        const float dx = wheelDistance(wheel.deltaX, wheel), dy = wheelDistance(wheel.deltaY, wheel);
        if (mods.isShiftDown()) {
            roll.time.scrollBy(-(std::abs(dx) > std::abs(dy) ? dx : dy), smooth);
        } else {
            if (dx != 0.0f) roll.time.scrollBy(-dx, smooth);
            if (dy != 0.0f) roll.rows.scrollBy(-dy, smooth);
        }
    }
    roll.followPaused = roll.followPaused || (roll.transport.playing && (mods.isShiftDown() || mods.isCommandDown() || wheel.deltaX != 0.0f));
    roll.ui.requestFrame();
}

void pinch(Roll& roll, float x, float y, juce::ModifierKeys mods, float factor) {
    if (mods.isAltDown()) roll.rows.zoomAt(factor, y, false);
    else roll.time.zoomAt(factor, x, false);
    roll.ui.requestFrame();
}

}  // namespace bitlody::ui::roll
