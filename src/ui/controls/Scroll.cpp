#include "ui/controls/Scroll.h"

#include "ui/controls/Paint.h"

#include <cmath>
#include <numbers>
#include <utility>

namespace bitlody::ui {

namespace {

constexpr float kNotch = 120.0f / 256.0f;       // what JUCE makes of one notch on Windows
constexpr float kNotchUnits = 70.0f;

}  // namespace

float wheelDistance(float delta, const juce::MouseWheelDetails& wheel) noexcept {
    if (delta == 0.0f) return 0.0f;
    if (wheel.isSmooth) return delta * 512.0f;                              // JUCE scales trackpad points by 0.5/256
    const float units = delta / kNotch * kNotchUnits;
#if JUCE_MAC
    // macOS accelerates mouse wheels: a slow notch arrives as a tenth of a line.
    return std::copysign(std::max(std::abs(units), 24.0f), units);
#else
    return units;
#endif
}

float wheelNotches(const juce::MouseWheelDetails& wheel) noexcept {
    const float delta = (std::abs(wheel.deltaX) > std::abs(wheel.deltaY) ? wheel.deltaX : wheel.deltaY) * (wheel.isReversed ? -1.0f : 1.0f);
    if (delta == 0.0f) return 0.0f;
    if (wheel.isSmooth) return delta * 512.0f / 30.0f;
#if JUCE_MAC
    return std::copysign(std::max(std::abs(delta) / kNotch, 1.0f), delta);
#else
    return delta / kNotch;
#endif
}

// -------------------------------------------------------------------------------------- scroller
void Scroller::setExtent(double content, double view) noexcept {
    content_ = std::max(0.0, content);
    view_ = std::max(0.0, view);
    if (target_ > limit()) moveTo(limit(), moving());
}

void Scroller::moveTo(double position, bool smooth) noexcept {
    const double from = this->position();
    target_ = std::clamp(position, 0.0, limit());
    if (smooth && std::abs(from - target_) > 0.01) rest_ = from - target_;
    else finish();
}

void Scroller::moveBy(double distance, bool smooth) noexcept {
    if (smooth) {
        moveTo(target_ + distance, true);
        return;
    }
    // On top of a glide that is still going on.
    target_ = std::clamp(target_ + distance, 0.0, limit());
    rest_ = std::clamp(target_ + rest_, 0.0, limit()) - target_;
}

void Scroller::reveal(double from, double to, double margin, bool smooth) noexcept {
    const double low = from - margin, high = to + margin;
    if (low < target_ || high - low > view_) moveTo(low, smooth);
    else if (high > target_ + view_) moveTo(high - view_, smooth);
}

bool Scroller::step(double dt) noexcept {
    if (rest_ == 0.0) return false;
    // Critically damped, solved exactly. Own arithmetic instead of Spring: lists are long, and float runs out of digits.
    const double w = 2.0 * std::numbers::pi / 0.15, t = std::min(dt, 0.1), e = std::exp(-w * t), b = velocity_ + w * rest_;
    velocity_ = (velocity_ - w * b * t) * e;
    rest_ = (rest_ + b * t) * e;
    if (std::abs(rest_) < 0.05 && std::abs(velocity_) < 2.0) finish();
    return true;
}

// ------------------------------------------------------------------------------------------- bar
ScrollBar::ScrollBar(UiContext& context, Scroller& scroller, bool vertical) : View(context), scroller_(scroller), vertical_(vertical) {
    setMouseClickGrabsKeyboardFocus(false);
}

ScrollBar::Thumb ScrollBar::thumb() const noexcept {
    const float track = static_cast<float>(vertical_ ? getHeight() : getWidth()) - 4.0f;
    const double content = std::max(1.0, scroller_.content()), limit = std::max(1.0, scroller_.limit());
    const float length = std::clamp(track * static_cast<float>(scroller_.view() / content), std::min(26.0f, track), track);
    return {2.0f + (track - length) * static_cast<float>(std::clamp(scroller_.position() / limit, 0.0, 1.0)), length};
}

bool ScrollBar::hitTest(int, int) { return scroller_.canScroll() && (isDragged() || shown_.target() > 0.0f || shown_ > 0.05f); }

void ScrollBar::tick(double dt) {
    const auto* parent = dynamic_cast<const View*>(getParentComponent());
    const bool over = isHovered() || isDragged();
    if (awake_ > 0.0) {
        awake_ = std::max(0.0, awake_ - dt);
        requestFrame();
    }
    shown_.set(!scroller_.canScroll() ? 0.0f : over || awake_ > 0.0 ? 1.0f : parent != nullptr && parent->isHoveredWithin() ? 0.6f : 0.0f);
    wide_.set(over ? 1.0f : 0.0f);
    for (Spring* s : {&shown_, &wide_}) {
        if (ui.reducedMotion) s->snap(s->target());
        else if (s->step(dt)) requestFrame();
    }
}

void ScrollBar::draw(Canvas& c) {
    if (shown_ < 0.01f || !scroller_.canScroll()) return;
    const Thumb t = thumb();
    const float wide = std::clamp(wide_.value(), 0.0f, 1.0f), w = 4.0f + 2.0f * wide, across = static_cast<float>(kThickness) - 2.0f - w;
    const RectF r = vertical_ ? RectF{across, t.at, w, t.length} : RectF{t.at, across, t.length, w};
    if (wide > 0.01f) c.box(vertical_ ? RectF{across, 2.0f, w, area().h - 4.0f} : RectF{2.0f, across, area().w - 4.0f, w}, theme().text.withAlpha(0.06f * wide), w / 2.0f);
    c.setSnap(false);
    c.box(r, theme().text.withAlpha((0.24f + 0.16f * wide + (isDragged() ? 0.12f : 0.0f)) * shown_), w / 2.0f);
    c.setSnap(true);
}

void ScrollBar::mouseDown(const juce::MouseEvent& e) {
    Control::finishTyping(ui);
    const Thumb t = thumb();
    const float p = along(e);
    if (p >= t.at && p <= t.at + t.length) {
        grab_ = p - t.at;
    } else {
        // Beside the thumb: it comes to the pointer and can be dragged on from there.
        grab_ = t.length / 2.0f;
        mouseDrag(e);
    }
    requestFrame();
}

void ScrollBar::mouseDrag(const juce::MouseEvent& e) {
    if (!grab_) return;
    const float free = static_cast<float>(vertical_ ? getHeight() : getWidth()) - 4.0f - thumb().length;
    if (free <= 0.0f) return;
    scroller_.moveTo((along(e) - *grab_ - 2.0f) / free * scroller_.limit(), !e.mouseWasDraggedSinceMouseDown() && !ui.reducedMotion);
    requestFrame();
    if (onMove) onMove();
}

void ScrollBar::mouseUp(const juce::MouseEvent&) {
    grab_.reset();
    wake();
}

// ------------------------------------------------------------------------------------------ view
ScrollView::ScrollView(UiContext& context) : View(context) {
    addAndMakeVisible(barX_);
    addAndMakeVisible(barY_);
    barX_.onMove = barY_.onMove = [this] { hold_ = 0.4; };
}

void ScrollView::setContent(std::unique_ptr<View> content) {
    content_ = std::move(content);
    x_ = Scroller();
    y_ = Scroller();
    if (content_ != nullptr) addAndMakeVisible(*content_, 0);
    layOut();
}

void ScrollView::layOut() {
    if (content_ == nullptr) return;
    const int w = horizontal ? content_->getWidth() : getWidth();
    content_->setSize(w, contentHeight ? contentHeight(w) : content_->getHeight());
    updateExtent();
}

void ScrollView::resized() {
    constexpr int t = ScrollBar::kThickness;
    barY_.setBounds(getWidth() - t, 0, t, getHeight());
    barX_.setBounds(0, getHeight() - t, getWidth() - t, t);
    layOut();
}

void ScrollView::childBoundsChanged(juce::Component* child) {
    if (child == content_.get() && content_ != nullptr && !placing_) updateExtent();
}

void ScrollView::updateExtent() {
    y_.setExtent(content_->getHeight(), getHeight());
    x_.setExtent(horizontal ? content_->getWidth() : 0, getWidth());
    placeContent();
    requestFrame();
}

RectF ScrollView::visibleArea() const noexcept { return {static_cast<float>(x_.position()), static_cast<float>(y_.position()), area().w, area().h}; }

void ScrollView::placeContent() {
    if (content_ == nullptr) return;
    // On whole physical pixels, or text would shimmer while it moves. Views have integer positions; the rest is a slide.
    const double px = std::round(x_.position() * scale_) / scale_, py = std::round(y_.position() * scale_) / scale_;
    placing_ = true;
    content_->setTopLeftPosition(-static_cast<int>(std::floor(px)), -static_cast<int>(std::floor(py)));
    placing_ = false;
    content_->slideX = static_cast<float>(std::floor(px) - px);
    content_->slideY = static_cast<float>(std::floor(py) - py);
}

void ScrollView::scrollTo(float x, float y, bool smooth) {
    x_.moveTo(x, smooth && !ui.reducedMotion);
    y_.moveTo(y, smooth && !ui.reducedMotion);
    placeContent();
    requestFrame();
}

void ScrollView::reveal(RectF r, float margin, bool smooth) {
    if (horizontal) x_.reveal(r.x, r.right(), margin, smooth && !ui.reducedMotion);
    y_.reveal(r.y, r.bottom(), margin, smooth && !ui.reducedMotion);
    placeContent();
    requestFrame();
}

void ScrollView::tick(double dt) {
    if (hold_ > 0.0) {
        hold_ = std::max(0.0, hold_ - dt);
        requestFrame();
    }
    // A control that gets the keyboard comes into view.
    if (lastFocus_ != ui.focused) {
        lastFocus_ = ui.focused;
        if (const auto* view = dynamic_cast<const View*>(ui.focused.getComponent()); view != nullptr && content_ != nullptr && content_->isParentOf(view)) reveal(view->areaIn(*content_));
    }
    for (Scroller* s : {&x_, &y_})
        if (s->step(dt)) requestFrame();
    placeContent();
    const RectF now = visibleArea();
    if (now.x == reported_.x && now.y == reported_.y && now.w == reported_.w && now.h == reported_.h) return;
    if (now.y != reported_.y) barY_.wake();
    if (now.x != reported_.x) barX_.wake();
    reported_ = now;
    if (onScroll) onScroll(now);
}

void ScrollView::drawOver(Canvas& c) {
    if (scale_ != c.scale()) {
        scale_ = c.scale();
        requestFrame();
    }
    if (edge) paint::fadeEdges(c, area(), edge->in(theme()), y_.position(), y_.limit() - y_.position());
}

void ScrollView::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    // Shift turns a vertical wheel sideways (macOS does that by itself). With Ctrl or Cmd the wheel means zoom.
    const bool sideways = horizontal && e.mods.isShiftDown() && wheel.deltaX == 0.0f;
    const float dx = wheelDistance(sideways ? wheel.deltaY : wheel.deltaX, wheel), dy = sideways ? 0.0f : wheelDistance(wheel.deltaY, wheel);
    const bool useX = dx != 0.0f && x_.canScroll(), useY = dy != 0.0f && y_.canScroll();
    if (e.mods.isCtrlDown() || e.mods.isCommandDown() || (!useX && !useY)) {
        View::mouseWheelMove(e, wheel);
        return;
    }
    const bool smooth = !wheel.isSmooth && !ui.reducedMotion;
    if (useX) x_.moveBy(-dx, smooth);
    if (useY) y_.moveBy(-dy, smooth);
    hold_ = 0.4;
    requestFrame();
}

bool ScrollView::keyPressed(const juce::KeyPress& key) {
    const int page = key.isKeyCode(juce::KeyPress::pageDownKey) ? 1 : key.isKeyCode(juce::KeyPress::pageUpKey) ? -1 : 0;
    if (page == 0 || key.getModifiers().isAnyModifierKeyDown() || !y_.canScroll()) return false;
    y_.moveBy(page * 0.85 * y_.view(), !ui.reducedMotion);
    requestFrame();
    return true;
}

}  // namespace bitlody::ui
