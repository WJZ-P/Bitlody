#include "ui/controls/Control.h"

#include "ui/Particles.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace bitlody::ui {

namespace {

bool visibleInTree(const juce::Component* c) {
    for (; c != nullptr; c = c->getParentComponent())
        if (!c->isVisible()) return false;
    return true;
}

// The part of the window in which Tab moves: the dialog or panel that declared itself a container, else everything.
View* focusScope(const juce::Component& from, bool& declared) {
    View* scope = nullptr;
    declared = false;
    for (auto* p = from.getParentComponent(); p != nullptr && !declared; p = p->getParentComponent())
        if (auto* v = dynamic_cast<View*>(p)) {
            scope = v;
            declared = p->isKeyboardFocusContainer();
        }
    return scope;
}

void collectStops(juce::Component& parent, std::vector<Control*>& stops) {
    for (auto* child : parent.getChildren()) {
        if (!child->isVisible() || !child->isEnabled()) continue;
        if (auto* control = dynamic_cast<Control*>(child); control != nullptr && control->focusable) stops.push_back(control);
        collectStops(*child, stops);
    }
}

}  // namespace

Control::Control(UiContext& context) : View(context) { setMouseClickGrabsKeyboardFocus(false); }

Control::~Control() = default;

void Control::setTip(Caption tip) {
    tip_ = std::move(tip);
    tooltip = writtenTip_ = tip_.in(ui);
}

void Control::tick(double dt) {
    if (chinese_ != ui.chinese) {
        chinese_ = ui.chinese;
        if (!tip_.empty() && tooltip == writtenTip_) tooltip = writtenTip_ = tip_.in(ui);
        languageChanged();
    }
    fade_.set(isEnabled() ? 1.0f : 0.4f);
    if (pose) {
        hover_.snap(pose->hover);
        press_.snap(pose->press);
        focus_.snap(pose->focus);
        fade_.snap(fade_.target());
        return;
    }
    hover_.set(isEnabled() && (isHovered() || isPressed()) ? 1.0f : 0.0f);
    focus_.set(hasFocus() ? 1.0f : 0.0f);
    animate(hover_, dt);
    animate(press_, dt);
    animate(focus_, dt);
    animate(fade_, dt);
    animate(ripple_, dt);
}

// --------------------------------------------------------------------------------- keyboard focus
bool Control::keyPressed(const juce::KeyPress& key) {
    const auto mods = key.getModifiers();
    bool declared = false;
    if (key.getKeyCode() == juce::KeyPress::tabKey && !mods.isCommandDown() && !mods.isCtrlDown() && !mods.isAltDown()) {
        View* const scope = focusScope(*this, declared);
        return scope != nullptr && moveFocus(*scope, this, !mods.isShiftDown());
    }
    if (key.getKeyCode() == juce::KeyPress::escapeKey && hasFocus() && !insideFocusScope()) {
        leaveFocus();
        return true;
    }
    return false;
}

bool Control::isActivation(const juce::KeyPress& key) {
    return !key.getModifiers().isAnyModifierKeyDown() && (key.isKeyCode(juce::KeyPress::returnKey) || key.isKeyCode(juce::KeyPress::spaceKey));
}

bool Control::insideFocusScope() const {
    bool declared = false;
    focusScope(*this, declared);
    return declared;
}

void Control::enterFocus() {
    if (!hasFocus()) {
        const juce::Component::SafePointer<juce::Component> alive(this);
        finishTyping(ui, this);
        if (alive == nullptr) return;
        returnTo_ = dynamic_cast<View*>(ui.focused.getComponent());
    }
    takeFocus();
}

void Control::leaveFocus() {
    setWantsKeyboardFocus(false);
    if (!hasFocus()) return;
    View* next = returnTo_.getComponent();
    returnTo_ = nullptr;
    if (next != nullptr && !visibleInTree(next)) next = nullptr;
    for (auto* p = getParentComponent(); p != nullptr && next == nullptr; p = p->getParentComponent())
        if (auto* v = dynamic_cast<View*>(p); v != nullptr && v->getWantsKeyboardFocus()) next = v;
    if (next != nullptr) next->takeFocus();
    else dropFocus();
}

void Control::focusGained(FocusChangeType) {
    if (!hasFocus()) {
        returnTo_ = dynamic_cast<View*>(ui.focused.getComponent());
        ui.focused = this;
    }
    requestFrame();
}

void Control::focusLost(FocusChangeType) {
    if (hasFocus()) ui.focused = nullptr;
    // Without this JUCE would hand the focus to this control when some other view disappears. When nobody has
    // the focus the whole window lost it, and it comes back here with the window.
    if (juce::Component::getCurrentlyFocusedComponent() != nullptr) setWantsKeyboardFocus(false);
    requestFrame();
}

void Control::finishTyping(UiContext& ui, const juce::Component* except) {
    auto* const focused = dynamic_cast<Control*>(ui.focused.getComponent());
    if (focused != nullptr && focused != except && !focused->isParentOf(except)) focused->finishEditing();
}

bool moveFocus(View& scope, const Control* from, bool forward) {
    std::vector<Control*> stops;
    collectStops(scope, stops);
    if (stops.empty()) return false;
    const auto at = std::find(stops.begin(), stops.end(), from);
    const std::size_t n = stops.size(), i = static_cast<std::size_t>(at - stops.begin());
    const juce::Component::SafePointer<Control> next(at == stops.end() ? (forward ? stops.front() : stops.back()) : stops[forward ? (i + 1) % n : (i + n - 1) % n]);
    if (next == from) return true;
    const auto returnTo = from != nullptr ? from->returnTo_ : juce::Component::SafePointer<View>();
    Control::finishTyping(scope.ui, next);
    if (next == nullptr) return true;
    next->enterFocus();
    if (returnTo != nullptr) next->returnTo_ = returnTo;      // Tab goes along a chain; the end of it leads back to where it began
    next->tabbedInto();
    return true;
}

// ------------------------------------------------------------------------------------- mouse
bool Control::acceptPress(const juce::MouseEvent& e) {
    requestFrame();
    const juce::Component::SafePointer<juce::Component> alive(this);
    finishTyping(ui, this);
    if (alive == nullptr || !isEnabled()) return false;
    if (e.mods.isPopupMenu()) {
        contextMenu(mouseX(e), mouseY(e));
        return false;
    }
    return e.mods.isLeftButtonDown();
}

void Control::later(std::function<void()> fn) {
    juce::MessageManager::callAsync([self = juce::Component::SafePointer<juce::Component>(this), fn = std::move(fn)] {
        if (self != nullptr) fn();
    });
}

void Control::sink(float x, float y) {
    press_.snap(1.0f);
    startRipple(x, y);
}

void Control::startRipple(float x, float y) {
    rippleX_ = x;
    rippleY_ = y;
    if (!ui.reducedMotion) ripple_.restart();
    requestFrame();
}

void Control::drawRipple(Canvas& c, RectF r, float radius, Color color) const {
    const float t = pose ? pose->ripple : ripple_.linear();
    if (t >= 1.0f) return;
    const float x = pose ? r.x + r.w * 0.3f : rippleX_, y = pose ? r.cy() : rippleY_;
    const float reach = std::hypot(std::max(x - r.x, r.right() - x), std::max(y - r.y, r.bottom() - y));
    // Almost steady: it leaves the face just when its time is over.
    const float width = std::max(12.0f, reach * 0.6f), out = t * (1.3f - 0.3f * t);
    c.ripple(r, radius, x, y, 3.0f + (reach + width) * out, width, color.withAlpha(0.35f * (1.0f - t * t)));
}

void Control::drawFocus(Canvas& c, RectF r, float radius) const {
    if (focus_ > 0.01f) c.outline(r.inset(-2.5f), theme().accent.fade(focus_), radius + 2.5f, 1.5f);
}

void Control::sparkle(float x, float y, Color color, int count) {
    if (ui.particles == nullptr || ui.reducedMotion) return;
    const auto p = ui.particles->getLocalPoint(this, juce::Point<float>(x, y));
    ui.particles->sparkle(p.x, p.y, color, count);
}

// ---------------------------------------------------------------------------------- overdraw
Overdraw::Overdraw(Canvas& canvas, RectF area) : canvas_(canvas), area_(area) {
    // Only undo a clip that really is the one of this view (drawTree may stop clipping some day).
    const RectF clip = canvas.clip();
    const float px = 1.0f / canvas.scale();
    active_ = clip.x >= area.x - px && clip.y >= area.y - px && clip.right() <= area.right() + px && clip.bottom() <= area.bottom() + px;
    if (active_) canvas_.popClip();
}

}  // namespace bitlody::ui
