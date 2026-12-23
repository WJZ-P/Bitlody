#include "ui/controls/Paint.h"

#include <algorithm>
#include <cmath>

namespace bitlody::ui::paint {

namespace {

float clamp01(float v) noexcept { return std::clamp(v, 0.0f, 1.0f); }
float luma(Color c) noexcept { return (0.299f * static_cast<float>(c.r) + 0.587f * static_cast<float>(c.g) + 0.114f * static_cast<float>(c.b)) / 255.0f; }

}  // namespace

float radius(const Theme& theme, float height) noexcept { return theme.controlRadius * (height < 20.0f ? 1.0f : height < 29.0f ? 1.25f : 1.5f); }

Color face(const Theme& theme, Color tint, float on, float hover, float press) noexcept {
    const Color neutral = theme.raised.mix(theme.raisedHover, clamp01(hover)).mix(theme.raisedPressed, clamp01(press));
    const Color lit = tint.lighter(0.10f * clamp01(hover)).darker(0.12f * clamp01(press));
    return neutral.mix(lit, clamp01(on));
}

RectF raised(Canvas& c, const Theme& theme, RectF r, Color base, float radius, float hover, float press, bool gliding) {
    const float h = clamp01(hover), p = clamp01(press), up = h * (1.0f - p);
    const float depth = std::min(1.0f, r.h / 26.0f);
    const RectF f = r.inset(2.0f * depth * press, 1.5f * depth * press);
    gfx::BoxStyle s;
    s.fill = base.lighter(0.05f * (1.0f - p));
    s.fillBottom = base.darker(0.05f * (1.0f - p));
    s.radius = radius;
    // Light themes have a strong highlight, made for white faces. On a coloured one it would be a hard line.
    s.highlight = theme.highlight.fade((1.0f - p) * (theme.dark ? 1.0f : 0.3f + 0.7f * clamp01(2.0f * luma(base) - 1.0f)));
    s.shadow = theme.shadow.fade(0.62f * (1.0f - 0.7f * p));
    s.shadowBlur = 3.5f + 3.5f * up;
    s.shadowY = 1.0f + 1.5f * up;
    if (up > 0.01f) c.glow(f, radius, 7.0f, theme.highlight.withAlpha(0.15f * theme.glow * up));
    // While it moves the edges glide; at rest they sit on whole pixels.
    c.setSnap(!gliding && (press == 0.0f || press == 1.0f));
    c.box(f, s);
    c.setSnap(true);
    return f;
}

float raisedDisc(Canvas& c, const Theme& theme, float x, float y, float radius, Color base, float lit, float hover, float press) {
    const float h = clamp01(hover), p = clamp01(press), up = h * (1.0f - p), r = radius - 1.2f * std::min(1.0f, radius / 14.0f) * press;
    c.shadow({x - r + 0.5f, y - r + 2.0f + up, 2.0f * r - 1.0f, 2.0f * r - 1.0f}, r, 5.0f + 2.0f * up, theme.shadow.fade(0.95f - 0.5f * p));
    if (lit > 0.0f) c.glow({x - r * 0.8f, y - r * 0.8f, r * 1.6f, r * 1.6f}, r * 0.8f, 9.0f + 3.0f * up, base.withAlpha((0.36f + 0.2f * up) * theme.glow * lit));
    c.circle(x, y, r, base.lighter((0.08f + 0.10f * lit) * (1.0f - 0.7f * p)), base.darker(0.05f), Color(0, 0, 0, 0), 0.0f);
    return r;
}

void inset(Canvas& c, const Theme& theme, RectF r, float radius, float hover) {
    // Lit up it would come close to the colour of the panel around it and disappear, so the edge does most of the work.
    const float h = clamp01(hover);
    c.box(r, theme.inset.mix(theme.raised, 0.12f * h), radius);
    if (h > 0.01f) c.outline(r, theme.textFaint.fade(0.5f * h), radius);
}

Color groove(const Theme& theme) noexcept { return theme.dark ? theme.lcd : theme.meterOff; }
Color screen(const Theme& theme) noexcept { return theme.dark ? theme.lcd : theme.inset; }
Color screenInk(const Theme& theme) noexcept { return theme.dark ? theme.lcdDim : theme.textFaint; }
Color lcdInk(const Theme& theme) noexcept { return onFill(theme, theme.lcd); }

void fadeEdges(Canvas& c, RectF r, Color background, double before, double after) {
    const Color solid = background.fade(0.92f), clear = background.withAlpha(0.0f);
    const float h = std::min(16.0f, r.h / 4.0f), top = clamp01(static_cast<float>(before / 20.0)), bottom = clamp01(static_cast<float>(after / 20.0));
    if (top > 0.0f) c.gradient({r.x, r.y, r.w, h}, solid.fade(top), clear);
    if (bottom > 0.0f) c.gradient({r.x, r.bottom() - h, r.w, h}, clear, solid.fade(bottom));
}

Color gripColor(const Theme& theme) noexcept { return theme.dark ? theme.text : theme.raised.lighter(0.6f); }

void grip(Canvas& c, const Theme& theme, float x, float y, float radius) {
    c.shadow({x - radius, y - radius + 1.0f, radius * 2.0f, radius * 2.0f}, radius, radius * 0.6f, theme.shadow);
    // On light themes a white grip needs an outline.
    c.circle(x, y, radius, gripColor(theme), theme.dark ? Color(0, 0, 0, 0) : theme.line.withAlpha(0.55f), 1.0f);
}

Color onFill(const Theme& theme, Color fill) noexcept {
    const Color a = theme.textOnAccent, b = theme.text;
    const float l = luma(fill);
    return std::abs(luma(a) - l) >= std::abs(luma(b) - l) ? a : b;
}

void led(Canvas& c, const Theme& theme, float x, float y, float radius, Color color, float on) {
    const float v = clamp01(on);
    if (v > 0.0f) c.glow({x - radius * 0.4f, y - radius * 0.4f, radius * 0.8f, radius * 0.8f}, radius * 0.4f, radius * 1.5f, color.withAlpha(0.75f * theme.glow * v));
    c.circle(x, y, radius, theme.inset.mix(color.lighter(0.15f), v), theme.line.fade(1.0f - v), 1.0f);
}

}  // namespace bitlody::ui::paint
