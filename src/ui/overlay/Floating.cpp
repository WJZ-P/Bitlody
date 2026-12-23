#include "ui/overlay/Floating.h"

#include <algorithm>
#include <cmath>

namespace bitlody::ui {

void drawFloatingShadow(Canvas& c, const Theme& t, RectF box, float radius) {
    c.shadow(box.moved(0, 9), radius, 22, t.shadow.fade(0.85f));
    c.shadow(box.moved(0, 2), radius, 5, t.shadow.fade(0.6f));
}

// Fills are shaded away from the colour of the text, so that texts have at least the contrast they have on the plain
// colour, which is what the tests check.
BodyFill bodyFill(const Theme& t) { return {t.dark ? t.popup : t.popup.lighter(0.25f), t.dark ? t.popup.darker(0.05f) : t.popup}; }

void drawFloatingBody(Canvas& c, const Theme& t, RectF box, float radius) {
    gfx::BoxStyle body;
    body.fill = bodyFill(t).top;
    body.fillBottom = bodyFill(t).bottom;
    body.radius = radius;
    body.border = t.line.withAlpha(t.dark ? 0.75f : 0.55f);
    body.highlight = t.highlight;
    c.box(box, body);
}

void drawFloatingBox(Canvas& c, const Theme& t, RectF box, float radius) {
    drawFloatingShadow(c, t, box, radius);
    drawFloatingBody(c, t, box, radius);
}

void drawRowHighlight(Canvas& c, const Theme& t, RectF row, float amount, bool danger) {
    if (amount <= 0.0f || row.empty()) return;
    const gfx::ScopedAlpha fade(c, amount);
    const Color fill = rowFill(t, danger);
    gfx::BoxStyle s;
    s.fill = t.dark ? fill : fill.lighter(0.12f);
    s.fillBottom = t.dark ? fill.darker(0.04f) : fill;
    s.radius = t.controlRadius + 1.0f;
    s.highlight = t.highlight.fade(0.4f);
    c.box(row, s);
}

// A step from the box towards the text: lighter on dark themes, darker on light ones.
Color rowFill(const Theme& t, bool danger) { return danger ? t.popup.mix(t.danger, 0.22f) : t.popup.mix(t.text, 0.10f); }

RowInk rowInk(const Theme& t, bool on) {
    if (on) return {t.text, t.textDim.mix(t.text, 0.5f), t.accent.mix(t.text, 0.5f), t.text, t.accent};
    return {t.text, t.textFaint.mix(t.textDim, 0.4f), t.accent, t.danger.mix(t.text, 0.45f), t.textDim};
}

UnfoldStrips unfoldStrips(RectF box, Edge from, float progress, float scale, float x, float y) {
    constexpr int kBand = 6;                 // cells in the thinning edge
    constexpr float kStart = 0.3f;           // part of the box that is there from the first frame
    constexpr float kSide = 2.0f;            // outlines reach a little beyond the box
    const float cell = std::max(2.0f, std::round(3.0f * scale)) / scale;     // as in DrawList::reset
    const bool vertical = from == Edge::top || from == Edge::bottom, reversed = from == Edge::bottom || from == Edge::right;
    const float length = vertical ? box.h : box.w, band = static_cast<float>(kBand) * cell;
    const float start = vertical ? box.y : box.x, end = start + length, origin = vertical ? y : x;

    // Position of the front, moved onto the grid of the cells so that none of them is cut in half.
    const float reach = length * kStart + (length * (1.0f - kStart) + band) * std::clamp(progress, 0.0f, 1.0f);
    const float raw = reversed ? end - reach : start + reach;
    const float front = std::round((origin + raw) / cell) * cell - origin;

    UnfoldStrips out;
    const auto add = [&](float a, float b, float dissolve) {
        a = std::max(a, start - kSide);
        b = std::min(b, end + kSide);
        if (b <= a) return;
        out.strips[out.count++] = {vertical ? RectF{box.x - kSide, a, box.w + 2 * kSide, b - a} : RectF{a, box.y - kSide, b - a, box.h + 2 * kSide}, dissolve};
    };
    if (reversed) add(front + band, end + kSide, 0.0f);
    else add(start - kSide, front - band, 0.0f);
    for (int i = 0; i < kBand; ++i) {        // 0: nearly complete, last: nearly nothing
        const float thinned = (static_cast<float>(i) + 0.7f) / static_cast<float>(kBand);
        const float at = static_cast<float>(i) * cell;
        if (reversed) add(front + band - at - cell, front + band - at, thinned);
        else add(front - band + at, front - band + at + cell, thinned);
    }
    return out;
}

float wheelUnits(float delta, const juce::MouseWheelDetails& wheel) noexcept {
    // JUCE scales wheel events so that 512 means one point on a trackpad and 120 / 512 one notch of a wheel.
    return delta * (wheel.isSmooth ? 512.0f : 48.0f * 512.0f / 120.0f);
}

}  // namespace bitlody::ui
