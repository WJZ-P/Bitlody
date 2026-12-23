#include "ui/overlay/Toasts.h"

#include "ui/Panels.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace bitlody::ui {

namespace fonts = gfx::fonts;
using gfx::TextEngine;

namespace {

constexpr int kMostToasts = 4;
constexpr float kGap = 8.0f, kIconColumn = 38.0f, kPadRight = 14.0f, kActionPad = 11.0f;
constexpr gfx::Font kActionFont = fonts::strong;

const char* iconOf(Overlay::Tone tone) {
    switch (tone) {
        case Overlay::Tone::success: return "check-circle.fill";
        case Overlay::Tone::warning: return "warning.fill";
        case Overlay::Tone::error: return "warning-circle.fill";
        case Overlay::Tone::info: break;
    }
    return "info.fill";
}

}  // namespace

// ------------------------------------------------------------------------------------------ one toast
Toast::Toast(UiContext& context, std::string text, Overlay::Tone tone, std::string actionText, std::function<void()> action, float windowWidth)
    : View(context), text_(std::move(text)), actionText_(std::move(actionText)), tone_(tone), action_(std::move(action)) {
    id = "toast";
    setMouseClickGrabsKeyboardFocus(false);
    // Reading takes time: long messages stay longer.
    const double reading = 2.6 + 0.055 * static_cast<double>(juce::CharPointer_UTF8(text_.c_str()).length());
    stay_ = next_ = std::max(tone == Overlay::Tone::warning || !actionText_.empty() ? 6.0 : 4.0, reading);

    auto& engine = ui.gfx.text;
    if (!actionText_.empty()) actionW_ = std::ceil(engine.measure(kActionFont, actionText_)) + 2 * kActionPad;
    const float widest = std::min(460.0f, windowWidth - 2 * kWindowMargin - 2 * static_cast<float>(metrics::gap));
    const float fixed = kIconColumn + (actionW_ > 0 ? actionW_ + 18.0f : kPadRight);
    lines_ = engine.wrap(fonts::body, text_, std::max(80.0f, widest - fixed));
    if (lines_.size() > 4) {
        lines_.resize(4);
        lines_.back() = engine.elide(fonts::body, lines_.back() + "… ", std::max(80.0f, widest - fixed));
    }
    float longest = 0.0f;
    for (const auto& line : lines_) longest = std::max(longest, engine.measure(fonts::body, line));
    w_ = std::ceil(longest + fixed);
    h_ = std::max(36.0f, TextEngine::lineHeight(fonts::body) * static_cast<float>(lines_.size()) + 18.0f);
    presence_.show(ui.reducedMotion);
    if (ui.reducedMotion) ripple_.finish();
}

void Toast::again() {
    ++count_;
    leavesAt_ = -1.0;
    next_ = stay_;
    bump_.trigger();
    requestFrame();
}

void Toast::leave() {
    if (!presence_.shown()) return;
    presence_.hide(ui.reducedMotion);
    action_ = nullptr;
    requestFrame();
}

double Toast::wait() const noexcept { return leavesAt_ < 0 || !presence_.shown() ? -1.0 : std::max(0.0, leavesAt_ - ui.now); }

void Toast::place(float centreX, float bottom, bool atOnce) {
    if (!placed_ || atOnce || ui.reducedMotion) y_.snap(bottom);
    y_.set(bottom);
    placed_ = true;
    const juce::Rectangle<int> r(static_cast<int>(std::lround(centreX - w_ / 2)), static_cast<int>(std::lround(bottom - h_)), static_cast<int>(w_), static_cast<int>(h_));
    setBounds(r.expanded(kShadowRoom));
}

RectF Toast::actionBox() const {
    const RectF b = box();
    return {b.right() - actionW_ - 6.0f, b.cy() - 12.5f, actionW_, 25.0f};
}

Color Toast::toneColor() const {
    switch (tone_) {
        case Overlay::Tone::success: return theme().good;
        case Overlay::Tone::warning: return theme().warn;
        case Overlay::Tone::error: return theme().danger;
        case Overlay::Tone::info: break;
    }
    return theme().accent;
}

void Toast::tick(double dt) {
    if (presence_.shown() && !isError()) {
        const double now = ui.now;
        if (isHovered() || isPressed()) {           // being read: stays, and for a little while afterwards
            leavesAt_ = -1.0;
            next_ = std::min(stay_, 2.0);
        } else if (leavesAt_ < 0) {
            leavesAt_ = now + next_;
        } else if (now >= leavesAt_ - 0.001) {
            leave();
        }
    }
    hover_.set(overAction_ ? 1.0f : 0.0f);
    press_.set(pressedAction_ && overAction_ ? 1.0f : 0.0f);
    bool busy = presence_.step(dt);
    busy = y_.step(dt) || busy;
    busy = hover_.step(dt) || busy;
    busy = press_.step(dt) || busy;
    busy = ripple_.step(dt) || busy;
    busy = bump_.step(dt) || busy;
    const float p = presence_.eased();
    opacity = p;
    slideY = y_ - y_.target() + (presence_.shown() ? (1.0f - p) * 12.0f : (1.0f - p) * 5.0f) - 3.0f * bump_;
    if (busy) requestFrame();
}

void Toast::draw(Canvas& c) {
    const RectF b = box();
    const Color tone = toneColor();
    const float radius = theme().popupRadius + 1.0f;
    if (!presence_.shown()) c.setDissolve((1.0f - presence_.linear()) * 0.75f);
    drawFloatingBox(c, theme(), b, radius);
    if (!ripple_.done()) {                          // squares spreading from the icon, in the colour of the message
        const float t = ripple_.easeOut();
        c.ripple(b, radius, b.x + 20.0f, b.cy(), 10.0f + t * (b.w + 40.0f), 60.0f, tone.withAlpha(0.42f * (1.0f - ripple_.linear())));
    }
    c.icon(iconOf(tone_), b.x + 12.0f, b.cy() - 8.5f, 17.0f, tone);
    const float lh = TextEngine::lineHeight(fonts::body);
    float y = b.cy() - lh * static_cast<float>(lines_.size()) / 2;
    for (const auto& line : lines_) {
        c.textIn(fonts::body, {b.x + kIconColumn, y, b.w, lh}, line, theme().text);
        y += lh;
    }
    if (actionW_ > 0) {
        // An outline that fills with colour under the pointer.
        const Color accent = theme().accent;
        const float lit = std::clamp(static_cast<float>(hover_), 0.0f, 1.0f), corner = theme().controlRadius + 1.0f;
        const RectF r = actionBox(), key = r.inset(press_);
        c.box(key, accent.darker(0.08f * press_).withAlpha(lit), corner);
        c.outline(key, accent.withAlpha(0.45f * (1.0f - lit)), corner);
        c.textIn(kActionFont, r, actionText_, accent.mix(theme().textOnAccent, lit), Align::center);
    }
    if (count_ > 1) {
        const std::string times = "×" + std::to_string(count_);
        const float w = std::max(18.0f, c.measure(fonts::tiny, times) + 9.0f);
        const RectF badge{b.right() - w + 5.0f, b.y - 7.0f, w, 15.0f};
        c.box(badge, tone, 7.5f);
        c.textIn(fonts::tiny, badge, times, theme().textOnAccent, Align::center);
    }
    c.setDissolve(0.0f);
}

bool Toast::hitTest(int x, int y) { return presence_.shown() && box().contains(static_cast<float>(x), static_cast<float>(y)); }

void Toast::mouseMove(const juce::MouseEvent& e) {
    const bool over = actionW_ > 0 && actionBox().contains(mouseX(e), mouseY(e));
    if (over != overAction_) requestFrame();
    overAction_ = over;
    setMouseCursor(over ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
}

void Toast::mouseExit(const juce::MouseEvent&) {
    overAction_ = false;
    requestFrame();
}

void Toast::mouseDown(const juce::MouseEvent& e) {
    mouseMove(e);
    pressedAction_ = overAction_;
    requestFrame();
}

void Toast::mouseUp(const juce::MouseEvent& e) {
    const bool inside = box().contains(mouseX(e), mouseY(e)), onAction = pressedAction_ && actionBox().contains(mouseX(e), mouseY(e));
    pressedAction_ = false;
    requestFrame();
    if (!inside) return;
    const auto action = onAction ? std::move(action_) : std::function<void()>();
    leave();
    if (action) action();                           // last: it may do anything, even close the window
}

// ------------------------------------------------------------------------------------------ all of them
void ToastStack::add(std::string text, Overlay::Tone tone, std::string actionText, std::function<void()> action) {
    if (text.empty()) return;
    for (auto& t : toasts_)
        if (t->isAbout(text, tone) && !action) {
            t->again();
            return;
        }
    int shown = 0;
    for (const auto& t : toasts_) shown += t->isShown() ? 1 : 0;
    if (shown >= kMostToasts) {                     // the oldest makes room, errors last
        Toast* victim = nullptr;
        for (auto& t : toasts_)
            if (t->isShown() && (victim == nullptr || (victim->isError() && !t->isError()))) victim = t.get();
        victim->leave();
    }
    toasts_.push_back(std::make_unique<Toast>(ui, std::move(text), tone, std::move(actionText), std::move(action), area().w));
    addAndMakeVisible(*toasts_.back());
    arrange(false);
    requestFrame();
}

void ToastStack::arrange(bool atOnce) {
    if (getWidth() <= 0) return;
    float bottom = area().h - static_cast<float>(metrics::statusBar) - 14.0f;
    for (auto it = toasts_.rbegin(); it != toasts_.rend(); ++it) {
        if (!(*it)->isShown()) continue;            // leaves from where it is, without holding a place
        (*it)->place(area().cx(), bottom, atOnce);
        bottom -= (*it)->boxHeight() + kGap;
    }
}

double ToastStack::wait() const noexcept {
    double soonest = std::numeric_limits<double>::max();
    for (const auto& t : toasts_)
        if (const double w = t->wait(); w >= 0) soonest = std::min(soonest, w);
    return soonest == std::numeric_limits<double>::max() ? -1.0 : soonest;
}

bool ToastStack::hitTest(int x, int y) {
    return std::any_of(toasts_.begin(), toasts_.end(), [&](const auto& t) { return t->hitTest(x - t->getX(), y - t->getY()); });
}

void ToastStack::tick(double) {
    const auto gone = std::remove_if(toasts_.begin(), toasts_.end(), [](const auto& t) { return t->isGone(); });
    if (gone != toasts_.end()) toasts_.erase(gone, toasts_.end());
    arrange(false);
}

}  // namespace bitlody::ui
