#include "ui/pianoroll/Backdrop.h"

#include "ui/pianoroll/Roll.h"

#include <algorithm>
#include <cmath>

namespace bitlody::ui::roll {

namespace {
constexpr float kClosest = 6.0f;                // units between lines
}  // namespace

void drawGridLines(gfx::Canvas& c, const Theme& theme, const Roll& roll, gfx::RectF r, float strength) {
    const TempoMap& tempo = roll.tempo();
    const double scale = roll.time.scale();
    const Tick from = static_cast<Tick>(std::floor(roll.time.start())), to = static_cast<Tick>(std::ceil(roll.time.end()));
    const Tick step = roll.grid.step();
    const float hair = c.hairline();
    const auto at = [&](Tick t) { return r.x + roll.time.toView(static_cast<double>(t)); };
    const Color sub = theme.gridSub.fade(strength), beatLine = theme.gridBeat.fade(strength), barLine = theme.gridBar.fade(strength);
    int bar = tempo.barIndexAt(std::max<Tick>(0, from)), every = 1;
    // Far away only every 2nd, 4th... bar.
    while (static_cast<double>(tempo.barLengthAt(from)) * scale * every < kClosest) every *= 2;
    for (bar -= bar % every;; bar += every) {
        const Tick start = tempo.barStart(bar);
        if (start > to) break;
        if (every == 1) {
            const Tick end = tempo.barStart(bar + 1), beat = kTicksPerBeat * 4 / std::max(1, tempo.meterAt(start).den);
            if (static_cast<double>(step) * scale >= kClosest)
                for (Tick t = start + step * std::max<Tick>(1, (from - start) / step); t < std::min(end, to); t += step)
                    if ((t - start) % beat != 0) c.rect({at(t), r.y, hair, r.h}, sub);
            if (static_cast<double>(beat) * scale >= kClosest)
                for (Tick t = start + beat; t < std::min(end, to); t += beat) c.rect({at(t), r.y, hair, r.h}, beatLine);
        }
        c.rect({at(start), r.y, hair, r.h}, barLine);
    }
}

void drawClipEdges(gfx::Canvas& c, const Theme& theme, const Roll& roll, gfx::RectF r) {
    if (roll.clip() == nullptr) return;
    const ClipFrame& f = roll.frame();
    const float left = std::clamp(roll.time.toView(static_cast<double>(f.start)), -4.0f, r.w), right = std::clamp(roll.time.toView(static_cast<double>(f.end)), 0.0f, r.w + 4.0f);
    const Color shade = theme.window.withAlpha(theme.dark ? 0.42f : 0.30f), edge = theme.track(roll.colorIndex()).base;
    if (left > 0.0f) c.rect({r.x, r.y, left, r.h}, shade);
    if (right < r.w) c.rect({r.x + right, r.y, r.w - right, r.h}, shade);
    if (f.loops) {
        const int passes = f.passes();
        for (int k = std::max(1, f.passAt(static_cast<Tick>(roll.time.start()))); k < passes; ++k) {
            const float x = roll.time.toView(static_cast<double>(f.base(k)));
            if (x > r.w) break;
            c.rect({r.x + x, r.y, c.hairline(), r.h}, edge.withAlpha(0.55f));
        }
    }
    if (left > 0.0f && left < r.w) c.rect({r.x + left - 1.0f, r.y, 1.5f, r.h}, edge.withAlpha(0.7f));
    if (right > 0.0f && right < r.w) c.rect({r.x + right - 0.5f, r.y, 1.5f, r.h}, edge.withAlpha(0.7f));
}

void drawPlayhead(gfx::Canvas& c, const Theme& theme, const Roll& roll, gfx::RectF r) {
    const float x = roll.time.toView(roll.transport.tick);
    if (x < -1.0f || x > r.w + 30.0f) return;
    const Color color = roll.transport.recording ? theme.record : theme.playhead;
    const gfx::ScopedClip clip(c, r);
    c.setSnap(false);
    if (roll.transport.playing) c.gradient({r.x + x - 30.0f, r.y, 30.0f, r.h}, color.withAlpha(0.0f), color.withAlpha(0.10f), true);
    c.rect({r.x + x - 0.75f, r.y, 1.5f, r.h}, color);
    c.setSnap(true);
}

}  // namespace bitlody::ui::roll
