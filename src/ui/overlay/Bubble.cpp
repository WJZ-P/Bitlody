#include "ui/overlay/Bubble.h"

#include "ui/controls/Control.h"
#include "ui/overlay/Floater.h"
#include "ui/overlay/OverlayView.h"

#include <algorithm>
#include <cmath>

namespace bitlody::ui {

namespace fonts = gfx::fonts;
using gfx::TextEngine;

namespace {

constexpr double kDelay = 0.5;              // the pointer has to rest this long
constexpr double kWarmTime = 0.35;          // moving on within this time shows the next tooltip at once
constexpr double kWarmDelay = 0.05;         // but not for everything the pointer merely crosses
constexpr double kLinger = 0.4;             // the value stays readable for a moment after letting go
constexpr float kMaxWidth = 300.0f;
constexpr float kPadX = 9.0f, kPadY = 6.0f;

}  // namespace

// ----------------------------------------------------------------------------------------- one bubble
Bubble::Bubble(UiContext& context, Kind kind) : View(context), kind_(kind), presence_(kind == Kind::tooltip ? 0.09f : 0.06f, kind == Kind::tooltip ? 0.06f : 0.12f) {
    setInterceptsMouseClicks(false, false);
}

void Bubble::setText(const std::string& text) {
    source_ = text;
    lines_.clear();
    shortcut_.clear();
    auto& engine = ui.gfx.text;
    if (kind_ == Kind::value) {
        lines_.push_back({text, false});
        // Digits differ in width. Growing only, the box does not tremble while a value runs up and down.
        w_ = std::max(presence_.shown() ? w_ : 0.0f, std::ceil(engine.measure(fonts::strong, text)) + 2 * kPadX);
        h_ = TextEngine::lineHeight(fonts::strong) + 6.0f;
        return;
    }
    float widest = 0.0f;
    for (std::size_t at = 0, n = 0; at <= text.size(); ++n) {
        const std::size_t end = std::min(text.find('\n', at), text.size());
        std::string line = text.substr(at, end - at);
        at = end + 1;
        if (n == 0)
            if (const auto tab = line.find('\t'); tab != std::string::npos) {
                shortcut_ = line.substr(tab + 1);
                line.resize(tab);
            }
        const float extra = n == 0 && !shortcut_.empty() ? engine.measure(fonts::small, shortcut_) + 12.0f : 0.0f;
        for (auto& part : engine.wrap(fonts::small, line, kMaxWidth - extra)) {
            widest = std::max(widest, engine.measure(fonts::small, part) + extra);
            lines_.push_back({std::move(part), n > 0});
        }
    }
    w_ = std::ceil(widest) + 2 * kPadX;
    h_ = TextEngine::lineHeight(fonts::small) * static_cast<float>(lines_.size()) + 2 * kPadY - 1.0f;
}

void Bubble::show(const std::string& text, RectF anchor, RectF window, bool atOnce) {
    const bool changed = text != source_ || !presence_.shown();
    if (changed) setText(text);
    const Placed p = placeCentred(anchor, w_, h_, window, kind_ == Kind::value, kind_ == Kind::value ? 5.0f : 7.0f);
    const auto bounds = juce::Rectangle<int>(static_cast<int>(std::lround(p.box.x)), static_cast<int>(std::lround(p.box.y)), static_cast<int>(w_), static_cast<int>(std::ceil(h_))).expanded(kShadowRoom);
    if (!changed && bounds == getBounds()) return;      // called for every frame while it is there: must not ask for the next one
    from_ = p.from;
    setBounds(bounds);
    presence_.show(atOnce || ui.reducedMotion);
    setVisible(true);
    requestFrame();
}

void Bubble::hide(bool atOnce) {
    if (!isVisible()) return;
    presence_.hide(atOnce || ui.reducedMotion);
    if (presence_.gone()) setVisible(false);
    requestFrame();
}

void Bubble::tick(double dt) {
    if (presence_.step(dt)) requestFrame();
    opacity = presence_.eased();
    slideY = (1.0f - presence_.eased()) * (from_ == Edge::top ? -3.0f : 3.0f) * (presence_.shown() ? 1.0f : 0.0f);
    if (presence_.gone()) setVisible(false);
}

void Bubble::draw(Canvas& c) {
    const RectF box = area().inset(static_cast<float>(kShadowRoom));
    const float radius = std::min(theme().controlRadius + 1.5f, box.h / 2);
    drawFloatingBox(c, theme(), box, radius);
    if (kind_ == Kind::value) {
        c.textIn(fonts::strong, box, lines_.front().text, theme().text, Align::center);
        return;
    }
    const float lh = TextEngine::lineHeight(fonts::small);
    float y = box.y + kPadY - 0.5f;
    for (std::size_t i = 0; i < lines_.size(); ++i, y += lh) {
        const RectF row{box.x + kPadX, y, box.w - 2 * kPadX + 1.0f, lh};
        c.textIn(fonts::small, row, lines_[i].text, lines_[i].dim ? theme().textDim : theme().text);
        if (i == 0 && !shortcut_.empty()) c.textIn(fonts::small, row, shortcut_, theme().textDim, Align::right);
    }
}

// ------------------------------------------------------------------------------------ when they show
Bubbles::Bubbles(OverlayView& host, UiContext& context) : host_(host), ui_(context), tooltip_(context, Bubble::Kind::tooltip), value_(context, Bubble::Kind::value) {}

void Bubbles::addTo(View& parent) {
    parent.addChildComponent(value_);
    parent.addChildComponent(tooltip_);
}

View* Bubbles::tooltipTarget() const {
    if (host_.dragging() != nullptr) return nullptr;
    if (const Floater* open = host_.top(); open != nullptr && !open->holds(ui_.hovered.getComponent())) return nullptr;     // nothing from below a popup
    for (auto* c = ui_.hovered.getComponent(); c != nullptr; c = c->getParentComponent()) {
        auto* v = dynamic_cast<View*>(c);
        if (v == nullptr) continue;
        if (!v->tooltip.empty()) return v;
        if (v->hintText().empty()) continue;
        // Everything else explains itself in the line below the menus: areas like the head of a track, where a box with
        // the same words would lie over the next one, and controls that only repeat what is written on them.
        const bool fits = v->getWidth() <= 360 && v->getHeight() <= 120;
        return fits && !v->hint.empty() && dynamic_cast<const Control*>(v) != nullptr ? v : nullptr;
    }
    return nullptr;
}

void Bubbles::muteTooltip() {
    muted_ = true;
    if (tooltip_.isShown()) {
        tooltip_.hide();
        hiddenAt_ = -10.0;
    }
}

void Bubbles::tickTooltip() {
    const double now = ui_.now;
    View* const target = tooltipTarget();
    if (target != target_.getComponent() || (target == nullptr && tooltip_.isShown())) {
        if (tooltip_.isShown()) {
            hiddenAt_ = now;
            tooltip_.hide();
        }
        warm_ = now - hiddenAt_ < kWarmTime;
        target_ = target;
        since_ = now;
        muted_ = false;
    }
    if (ui_.pressed != nullptr && !muted_) muteTooltip();
    if (target == nullptr || muted_) return;

    const double due = since_ + (warm_ ? kWarmDelay : kDelay);
    if (now < due - 0.001) {
        wait_ = due - now;
        return;
    }
    if (!tooltip_.isShown() && !ui_.session.settings().get("ui.tooltips", true)) return;
    tooltip_.show(target->tooltip.empty() ? target->hintText() : target->tooltip, host_.inWindow(*target, target->area()), host_.area(), warm_);
}

void Bubbles::showValue(View& owner, RectF anchor, std::string text) {
    valueOwner_ = &owner;
    valueAnchor_ = anchor;
    valueText_ = std::move(text);
    valueWanted_ = true;
    valueLeaving_ = false;
    valueUntil_ = -1.0;
    muteTooltip();              // also afterwards: who just turned the knob knows what it is
    value_.show(valueText_, host_.inWindow(owner, anchor), host_.area(), false);
}

void Bubbles::hideValue() noexcept {
    if (!valueWanted_) return;
    valueWanted_ = false;
    valueLeaving_ = true;
    valueUntil_ = -1.0;         // counts from the next frame: `now` may be old when nothing has moved for a while
    ui_.requestFrame();
}

void Bubbles::tickValue() {
    if (!value_.isShown()) return;
    if (valueOwner_ == nullptr) {
        valueWanted_ = valueLeaving_ = false;
        value_.hide(true);
        return;
    }
    if (valueLeaving_) {
        if (valueUntil_ < 0) valueUntil_ = ui_.now + kLinger;
        if (ui_.now >= valueUntil_ - 0.001) {
            valueLeaving_ = false;
            value_.hide();
            return;
        }
        const double left = valueUntil_ - ui_.now;
        wait_ = wait_ < 0 ? left : std::min(wait_, left);
    }
    // The owner may scroll or move while its value changes.
    value_.show(valueText_, host_.inWindow(*valueOwner_, valueAnchor_), host_.area(), false);
}

void Bubbles::tick() {
    wait_ = -1.0;
    tickTooltip();
    tickValue();
}

}  // namespace bitlody::ui
