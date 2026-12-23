#include "ui/stepgrid/StepLook.h"

#include "ui/controls/Paint.h"

#include <algorithm>
#include <cmath>

namespace bitlody::ui::stepgrid::steplook {

Color dark(const Theme& theme, bool offBeat) noexcept {
    if (theme.dark) return offBeat ? theme.panel.mix(theme.track(12).base, 0.21f) : theme.panel.mix(theme.raised, 0.86f);
    return offBeat ? theme.panel.mix(theme.track(12).base, 0.24f) : theme.panel.mix(theme.line, 0.26f);     // on a light panel a lighter cell would disappear
}

Color lit(const Theme& theme, Color row, Color dark, int velocity, bool muted) noexcept {
    const float v = static_cast<float>(velocity);
    const float strength = 0.34f + 0.66f * std::pow(std::min(1.0f, v / 100.0f), 1.15f), accent = std::max(0.0f, (v - 100.0f) / 27.0f);
    const Color face = dark.mix(row, strength);
    if (muted) return dark.mix(face, 0.38f);
    return theme.dark ? face.lighter(0.22f * accent) : face.darker(0.16f * accent);
}

float radius(const Theme& theme, RectF cell) noexcept { return std::min({kRadius * theme.controlRadius / 4.0f, cell.w * 0.35f, cell.h * 0.35f}); }

void drawDark(Canvas& c, const Theme& theme, RectF cell, Color face, float lamp) {
    gfx::BoxStyle s;
    const Color lamplit = theme.dark ? face.lighter(0.16f) : face.darker(0.10f);
    s.fill = face.mix(lamplit, lamp);
    s.fillBottom = theme.dark ? face.darker(0.08f) : face.lighter(0.10f).mix(lamplit, lamp * 0.6f);
    s.radius = radius(theme, cell);
    s.highlight = theme.dark ? theme.highlight.fade(0.75f) : theme.shade.fade(0.9f);
    c.box(cell, s);
}

void drawLit(Canvas& c, const Theme& theme, RectF cell, Color face, float lamp) {
    gfx::BoxStyle s;
    s.fill = face.lighter(0.17f + 0.38f * lamp);
    s.fillBottom = face.lighter(0.28f * lamp);
    s.radius = radius(theme, cell);
    s.highlight = theme.highlight.withAlpha(theme.dark ? 0.23f : 0.35f);
    if (lamp > 0.02f) c.glow(cell, s.radius, 9.0f, face.withAlpha(0.9f * theme.glow * lamp));
    c.box(cell, s);
}

namespace {

// A thin line at the place where a note begins that is not on the grid.
void drawOffset(Canvas& c, const Theme& theme, RectF cell, float x, Color face) {
    const bool before = x < cell.x;                             // in the gap in front of the cell
    const Color ink = before ? face.lighter(theme.dark ? 0.35f : 0.0f) : paint::onFill(theme, face).withAlpha(0.72f);
    c.setSnap(false);
    c.box({(before ? std::min(x, cell.x - 2.0f) : std::clamp(x, cell.x + 1.5f, cell.right() - 3.0f)) - (before ? 1.0f : 0.0f), cell.y + 4.0f, 2.0f, cell.h - 8.0f}, ink, 1.0f);
    c.setSnap(true);
}

void drawFace(Canvas& c, const Theme& theme, RectF cell, const Step& step, Color face, Color dark, float lamp) {
    if (step.chance < 100) {
        // Filled as far up as the step is likely to play.
        drawLit(c, theme, cell, dark.mix(face, 0.36f), lamp * 0.5f);
        const float h = cell.h * static_cast<float>(step.chance) / 100.0f;
        const gfx::ScopedClip clip(c, {cell.x, cell.bottom() - h, cell.w, h});
        drawLit(c, theme, cell, face, 0.0f);
        return;
    }
    drawLit(c, theme, cell, face, lamp);
}

}  // namespace

void drawStep(Canvas& c, const Theme& theme, RectF cell, float columnWidth, const Step& step, const StepTable& table, const StepLayout& layout, Color row, Color dark, float lamp) {
    const Color face = lit(theme, row, dark, step.velocity, step.muted);
    if (step.hits > 1 && step.even) {
        const float gap = std::min(2.0f, cell.w / static_cast<float>(step.hits) * 0.25f), w = (cell.w + gap) / static_cast<float>(step.hits);
        for (int i = 0; i < step.hits; ++i) drawFace(c, theme, {cell.x + w * static_cast<float>(i), cell.y, w - gap, cell.h}, step, face, dark, lamp);
        return;
    }
    const auto xOf = [&](Tick start) { return cell.x - kGap / 2.0f + columnWidth * static_cast<float>(static_cast<double>(start - layout.startOf(step.column)) / static_cast<double>(layout.step)); };
    const auto isOff = [&](Tick start) { return std::abs(start - layout.startOf(step.column)) > std::max<Tick>(3, layout.step / 60); };
    if (step.hits == 1 && !isOff(step.start)) {
        drawFace(c, theme, cell, step, face, dark, lamp);
        return;
    }
    // Before a late note the step is silent, so that part stays dim.
    const float from = step.start > layout.startOf(step.column) && isOff(step.start) ? std::clamp(xOf(step.start), cell.x, cell.right() - 4.0f) : cell.x;
    if (from > cell.x) drawLit(c, theme, cell, dark.mix(face, 0.36f), lamp * 0.5f);
    {
        const gfx::ScopedClip clip(c, {from, cell.y - 12.0f, cell.right() + 12.0f - from, cell.h + 24.0f});
        drawFace(c, theme, cell, step, face, dark, lamp);
    }
    table.visitNotes(step, layout, [&](const Note& n) {
        if (isOff(n.start)) drawOffset(c, theme, cell, xOf(n.start), face);
    });
}

}  // namespace bitlody::ui::stepgrid::steplook
