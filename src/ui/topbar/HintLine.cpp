#include "ui/topbar/HintLine.h"

#include "ui/controls/Paint.h"
#include "ui/overlay/Shortcuts.h"

#include <algorithm>
#include <string_view>
#include <utility>

namespace bitlody::ui::topbar {

namespace fonts = gfx::fonts;

namespace {

constexpr std::string_view kDot = " · ";
constexpr float kTextX = 24.0f, kTextEnd = 7.0f;

bool mentions(std::string_view text, std::string_view key) noexcept { return text.find(key) != std::string_view::npos; }

// Does a part of the hint begin with a key that is held right now?
bool isHeld(std::string_view part) noexcept {
    const auto mods = juce::ModifierKeys::currentModifiers;
    const std::string_view begin = part.substr(0, 8);
    return (mods.isShiftDown() && (mentions(begin, "Shift") || mentions(begin, "⇧"))) || (mods.isAltDown() && (mentions(begin, "Alt") || mentions(begin, "⌥")))
           || (mods.isCommandDown() && (mentions(begin, "Ctrl") || mentions(begin, "⌘")));
}

}  // namespace

HintLine::HintLine(UiContext& context) : View(context) {
    id = "topbar.hint";
    setInterceptsMouseClicks(false, false);
}

void HintLine::visibilityChanged() {
    if (!isVisible()) ui.hintCut = true;
}

void HintLine::tick(double dt) {
    if (hovered_.text != ui.hint) {
        hovered_.text = ui.hint;
        length_ = ui.gfx.text.measure(fonts::small, ui.hint);
    }
    ui.hintCut = kTextX + length_ > area().w - kTextEnd;
    const Line& next = ui.hint.empty() && idle ? idle() : hovered_;
    if (next.text != shown_.text || next.tint != shown_.tint) {
        // Numbers that count up in the same sentence do not move; another sentence slides in.
        const auto subject = [](const std::string& s) { return std::string_view(s).substr(0, s.find(' ')); };
        if (subject(next.text) != subject(shown_.text)) change_.restart();
        shown_ = next;
        requestFrame();
    }
    if (ui.reducedMotion) change_.finish();
    else if (change_.step(dt)) requestFrame();
}

void HintLine::draw(Canvas& c) {
    const Theme& t = theme();
    const RectF r = area();
    c.box(r, t.inset, 5.0f);
    const Color tint = t.*shown_.tint;
    c.icon(shown_.icon, 6.0f, r.cy() - 6.5f, 13.0f, tint);

    const gfx::ScopedAlpha fade(c, 0.35f + 0.65f * change_.easeOut());
    const float baseline = r.cy() + gfx::TextEngine::capHeight(fonts::small) / 2.0f + 2.5f * (1.0f - change_.easeOut()), right = r.right() - kTextEnd;
    float x = kTextX;
    std::string_view rest = shown_.text;
    for (bool first = true; !rest.empty(); first = false) {
        const auto dot = rest.find(kDot);
        const std::string_view part = rest.substr(0, dot);
        rest = dot == std::string_view::npos ? std::string_view() : rest.substr(dot + kDot.size());
        if (!first) {
            const float gap = c.measure(fonts::small, kDot);
            // A part that has no room at all goes completely; half a sentence at the end is worse than none.
            if (x + gap + std::min(c.measure(fonts::small, part), 60.0f) > right) return;
            c.text(fonts::small, x, baseline, kDot, t.textFaint);
            x += gap;
        }
        const Color ink = isHeld(part) ? t.accent : !first ? t.textDim : shown_.strong ? tint : t.text;
        if (const float w = c.measure(fonts::small, part); x + w <= right) {
            c.text(fonts::small, x, baseline, part, ink);
            x += w;
        } else {
            c.textIn(fonts::small, {x, baseline - gfx::TextEngine::capHeight(fonts::small) / 2.0f - 10.0f, right - x, 20.0f}, part, ink);
            return;
        }
    }
}

}  // namespace bitlody::ui::topbar
