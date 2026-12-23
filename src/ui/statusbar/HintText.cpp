#include "ui/statusbar/HintText.h"

#include <algorithm>
#include <string_view>

namespace bitlody::ui::statusbar {

namespace fonts = gfx::fonts;

namespace {

constexpr std::string_view kDot = " · ";
constexpr float kLeast = 60.0f;             // less than this of a sentence says nothing

}  // namespace

HintText::HintText(UiContext& context) : View(context) {
    id = "status.hint";
    setInterceptsMouseClicks(false, false);
}

void HintText::tick(double dt) {
    const bool wanted = ui.hintCut && !ui.hint.empty();
    if (wanted && ui.hint != shown_) {
        shown_ = ui.hint;
        requestFrame();
    }
    there_.set(wanted ? 1.0f : 0.0f);
    if (ui.reducedMotion) there_.snap(there_.target());
    else if (there_.step(dt)) requestFrame();
}

void HintText::draw(Canvas& c) {
    if (there_ <= 0.01f) return;
    const gfx::ScopedAlpha fade(c, std::min(1.0f, there_.value()));
    const Theme& t = theme();
    const float right = area().w, h = area().h;
    float x = 0.0f;
    std::string_view rest = shown_;
    for (bool first = true; !rest.empty(); first = false) {
        const auto dot = rest.find(kDot);
        const std::string_view part = rest.substr(0, dot);
        rest = dot == std::string_view::npos ? std::string_view() : rest.substr(dot + kDot.size());
        const float gap = first ? 0.0f : c.measure(fonts::small, kDot), w = c.measure(fonts::small, part);
        if (x + gap + std::min(w, kLeast) > right) return;
        if (!first) c.textIn(fonts::small, {x, 0.0f, gap + 1.0f, h}, kDot, t.textFaint);
        c.textIn(fonts::small, {x + gap, 0.0f, std::min(w + 1.0f, right - x - gap), h}, part, first ? t.textDim : t.textFaint);
        x += gap + w;
        if (x > right) return;
    }
}

}  // namespace bitlody::ui::statusbar
