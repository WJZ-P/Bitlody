#include "ui/overlay/OverlayView.h"

#include "ui/controls/TextField.h"
#include "ui/overlay/Dialog.h"
#include "ui/overlay/Menu.h"
#include "ui/overlay/Popup.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

namespace bitlody::ui {

namespace {

// What fades away is only a picture any more. Without this a test or an AI that looks for "dialog.1" could find the
// button of the last dialog instead of the one that has just opened.
void forgetIds(juce::Component& c) {
    if (auto* v = dynamic_cast<View*>(&c)) v->id.clear();
    for (auto* child : c.getChildren()) forgetIds(*child);
}

}  // namespace

OverlayView::OverlayView(UiContext& context, View& root) : Overlay(context), root_(root), shortcuts_(context.session.settings()), bubbles_(*this, context), drag_(*this, context), toasts_(context) {
    id = "overlay";
    addAndMakeVisible(toasts_);
    bubbles_.addTo(*this);
    addChildComponent(drag_);
    root_.addMouseListener(&gestures_, true);
}

OverlayView::~OverlayView() {
    cancelPendingUpdate();
    root_.removeMouseListener(&gestures_);
}

// ------------------------------------------------------------------------------------ the services
void OverlayView::openMenu(std::vector<MenuItem> items, View& owner, RectF anchor, bool atPointer) {
    if (items.empty()) return;
    MenuPlace place;
    place.anchor = inWindow(owner, anchor);
    place.atPointer = atPointer;
    place.buttonHeld = ui.pressed != nullptr || juce::Desktop::getInstance().getMainMouseSource().isDragging();
    // Along a menu bar the next menu is simply there.
    const MenuFloater* before = openMenuFloater();
    place.atOnce = before != nullptr && dynamic_cast<MenuBarTitle*>(&owner) != nullptr && dynamic_cast<MenuBarTitle*>(before->owner_.getComponent()) != nullptr;
    open(std::make_unique<MenuFloater>(*this, ui, std::move(items), place), &owner);
}

void OverlayView::showMenu(std::vector<MenuItem> items, View& owner, RectF anchor) { openMenu(std::move(items), owner, anchor, false); }
void OverlayView::showContextMenu(std::vector<MenuItem> items, View& owner, float x, float y) { openMenu(std::move(items), owner, {x, y, 0, 0}, true); }

void OverlayView::showPopup(std::unique_ptr<View> content, View& owner, RectF anchor) {
    if (content == nullptr) return;
    const RectF at = inWindow(owner, anchor);
    open(std::make_unique<PopupFloater>(*this, ui, std::move(content), at), &owner);
}

void OverlayView::showDialogWith(std::string title, std::string message, std::unique_ptr<View> content, std::vector<DialogButton> buttons) {
    open(std::make_unique<DialogFloater>(*this, ui, std::move(title), std::move(message), std::move(content), std::move(buttons)), nullptr);
}

void OverlayView::showDialog(std::string title, std::string message, std::vector<DialogButton> buttons) { showDialogWith(std::move(title), std::move(message), nullptr, std::move(buttons)); }
void OverlayView::showDialog(std::string title, std::unique_ptr<View> content, std::vector<DialogButton> buttons) { showDialogWith(std::move(title), {}, std::move(content), std::move(buttons)); }

void OverlayView::askText(std::string title, std::string initial, std::function<void(std::string)> done) {
    auto field = std::make_unique<TextField>(ui);
    field->id = "dialog.text";
    field->setText(initial);
    field->setSize(300, 28);
    TextField* const text = field.get();
    std::vector<DialogButton> buttons;
    buttons.push_back({ui.tr("Cancel", "取消"), DialogButton::Role::cancel, {}});
    buttons.push_back({ui.tr("OK", "好"), DialogButton::Role::primary, [text, done = std::move(done)] { if (done) done(text->text()); }});
    showDialogWith(std::move(title), {}, std::move(field), std::move(buttons));
}

void OverlayView::close() {
    if (Floater* f = top()) close(*f);
}

bool OverlayView::isModal() const {
    return std::any_of(stack_.begin(), stack_.end(), [](const auto& f) { return f->isOpen() && f->isModal(); });
}

bool OverlayView::isOpenFor(const View& owner) const {
    return std::any_of(stack_.begin(), stack_.end(), [&](const auto& f) { return f->isOpen() && f->owner_ == &owner; });
}

void OverlayView::toast(std::string text, Tone tone, std::string actionText, std::function<void()> action) { toasts_.add(std::move(text), tone, std::move(actionText), std::move(action)); }
void OverlayView::showValue(View& owner, RectF anchor, std::string text) { bubbles_.showValue(owner, anchor, std::move(text)); }
void OverlayView::hideValue() { bubbles_.hideValue(); }

void OverlayView::startDrag(DragItem item, View& source) { drag_.start(std::move(item), source, std::nullopt); }

void OverlayView::dragFrom(View& source, const juce::MouseEvent& e, const std::function<DragItem()>& makeItem) {
    const auto p = e.getEventRelativeTo(this).position;
    if (drag_.item() == nullptr) {
        if (drag_.canStart() && std::hypot(e.position.x - e.mouseDownPosition.x, e.position.y - e.mouseDownPosition.y) >= 3.0f) drag_.start(makeItem(), source, gfx::Point{p.x, p.y});
    } else if (drag_.source() == &source) {
        drag_.moveWithButtons(p.x, p.y, e.mods);
    }
}

// ------------------------------------------------------------------------------------ the stack
Floater* OverlayView::top() const noexcept {
    for (auto it = stack_.rbegin(); it != stack_.rend(); ++it)
        if ((*it)->isOpen()) return it->get();
    return nullptr;
}

MenuFloater* OverlayView::openMenuFloater() const { return dynamic_cast<MenuFloater*>(top()); }

void OverlayView::open(std::unique_ptr<Floater> floater, View* owner) {
    // Whatever does not lead to the new one goes: a menu opened from a popup leaves the popup, a menu opened from a
    // panel does not. Dialogs stay until they are answered, and what asked for a dialog stays below it.
    for (std::size_t i = stack_.size(); i-- > 0;) {
        Floater& f = *stack_[i];
        if (!f.isOpen()) continue;
        if (f.isModal() || (owner != nullptr && f.holds(owner)) || (floater->isModal() && !f.closesWithFocusLoss())) break;
        close(f);
    }
    floater->owner_ = owner;
    floater->hasOwner_ = owner != nullptr;
    floater->before_ = KeyboardOwner::current(ui);
    Floater& f = *floater;
    stack_.push_back(std::move(floater));
    // Below the bubbles and the drag. Toasts stay above dialogs, where they can be read and clicked, but below menus
    // and popups: nobody can reach a menu item behind a toast that waits because the pointer is over it.
    addAndMakeVisible(f);
    f.toBehind(bubbles_.lowest());
    if (f.isModal()) toasts_.toBehind(bubbles_.lowest());
    f.setBounds(getLocalBounds());
    f.presence_.show(ui.reducedMotion);
    bubbles_.muteTooltip();
    f.opened();
    requestFrame();
}

void OverlayView::close(Floater& f) {
    if (!f.isOpen()) return;
    f.presence_.hide(ui.reducedMotion);
    f.setInterceptsMouseClicks(false, false);
    giveFocusBack(f);
    f.closing();
    forgetIds(f);
    requestFrame();
}

void OverlayView::giveFocusBack(Floater& f) {
    // One that was opened from inside this one can no longer give the keyboard back to it.
    for (auto& other : stack_)
        if (other.get() != &f && other->isOpen() && f.holds(other->before_.view)) other->before_ = f.before_;
    if (ui.focused == nullptr || f.holds(ui.focused)) f.before_.restore(ui);    // otherwise somebody has taken it meanwhile
}

bool OverlayView::ownerIsGone(const Floater& f) const {
    if (!f.hasOwner_) return false;
    const auto* owner = f.owner_.getComponent();
    return owner == nullptr || !isShownIn(*owner, &root_);
}

void OverlayView::deleteLater(std::unique_ptr<View> view) {
    if (view == nullptr) return;
    graveyard_.push_back(std::move(view));
    triggerAsyncUpdate();
    requestFrame();
}

void OverlayView::dragStarted(View& source) {
    for (auto& f : stack_)
        if (f->isOpen() && f->holds(&source)) f->draggedOut(true);
}

void OverlayView::dragStopped(View* source, bool landed) {
    for (std::size_t i = stack_.size(); i-- > 0;) {
        Floater& f = *stack_[i];
        if (!f.isOpen() || !f.holds(source)) continue;
        f.draggedOut(false);
        if (landed && !f.isModal()) close(f);
    }
}

// ------------------------------------------------------------------------------------ geometry
RectF OverlayView::inWindow(const juce::Component& view, RectF local) const {
    const auto r = getLocalArea(&view, juce::Rectangle<float>(local.x, local.y, local.w, local.h));
    return {r.getX(), r.getY(), r.getWidth(), r.getHeight()};
}

juce::Component* OverlayView::below(float x, float y) const {
    const juce::Point<float> p(x, y);
    for (auto it = stack_.rbegin(); it != stack_.rend(); ++it) {
        Floater& f = **it;
        if (!f.isOpen()) continue;
        if (auto* hit = f.getComponentAt(p); hit != nullptr && hit != &f) return hit;
        if (f.isModal()) return nullptr;
    }
    for (int i = root_.getNumChildComponents(); --i >= 0;) {
        auto* const c = root_.getChildComponent(i);
        if (c == this) continue;
        if (auto* hit = c->getComponentAt(c->getLocalPoint(this, p))) return hit;
    }
    return &root_;
}

bool OverlayView::hitTest(int x, int y) { return drag_.item() != nullptr || top() != nullptr || toasts_.hitTest(x, y); }

void OverlayView::resized() {
    for (auto& f : stack_) {
        f->setBounds(getLocalBounds());
        if (f->isOpen()) f->windowResized();
    }
    drag_.setBounds(getLocalBounds());
    toasts_.setBounds(getLocalBounds());
}

// ---------------------------------------------------------------------------------- every frame
void OverlayView::updateHint() {
    std::string text;
    if (drag_.item() != nullptr) {
        text = ui.tr("Release to drop it here · Esc cancels", "松开放到这里 · Esc 取消");
    } else {
        for (auto* c = ui.pressed != nullptr ? ui.pressed.getComponent() : ui.hovered.getComponent(); c != nullptr && text.empty(); c = c->getParentComponent())
            if (auto* v = dynamic_cast<View*>(c)) text = v->hintText();
    }
    ui.setHint(std::move(text));
}

void OverlayView::tick(double) {
    graveyard_.clear();
    for (std::size_t i = stack_.size(); i-- > 0;)
        if (stack_[i]->isOpen() && ownerIsGone(*stack_[i])) close(*stack_[i]);
    for (std::size_t i = stack_.size(); i-- > 0;)
        if (stack_[i]->isGone()) {
            const auto dead = std::move(stack_[i]);         // nothing of it is running any more, and it is already out of the list when it goes
            stack_.erase(stack_.begin() + static_cast<std::ptrdiff_t>(i));
            if (std::none_of(stack_.begin(), stack_.end(), [](const auto& f) { return f->isModal(); })) toasts_.toBack();
        }
    if (ui.pressed == nullptr) drag_.pressEnded();
    updateHint();
    bubbles_.tick();
}

double OverlayView::wait() const noexcept {
    const double a = bubbles_.wait(), b = toasts_.wait();
    return a < 0 ? b : b < 0 ? a : std::min(a, b);
}

void OverlayView::draw(Canvas&) {
    // Planned here and not in tick(), because the toasts have had their turn only now.
    if (const double seconds = wait(); seconds < 0) alarm_.stopTimer();
    else alarm_.startTimer(std::max(1, static_cast<int>(std::ceil(seconds * 1000.0))));
}

// ------------------------------------------------------------------- gestures that began elsewhere
void OverlayView::Gestures::mouseDown(const juce::MouseEvent&) {
    overlay.bubbles_.muteTooltip();
    if (overlay.drag_.item() == nullptr) overlay.drag_.pressEnded();    // whatever was pressed before
}

void OverlayView::Gestures::mouseDrag(const juce::MouseEvent& e) {
    const auto p = e.getEventRelativeTo(&overlay).position;
    if (overlay.drag_.item() != nullptr) overlay.drag_.moveWithButtons(p.x, p.y, e.mods);
    else if (auto* menu = overlay.openMenuFloater(); menu != nullptr && !menu->holds(e.originalComponent)) menu->gestureMoved(p.x, p.y);
}

void OverlayView::Gestures::mouseUp(const juce::MouseEvent& e) {
    const auto p = e.getEventRelativeTo(&overlay).position;
    if (overlay.drag_.item() != nullptr) {
        overlay.drag_.move(p.x, p.y);
        overlay.drag_.end(true);
    } else if (auto* menu = overlay.openMenuFloater(); menu != nullptr && !menu->holds(e.originalComponent)) {
        menu->gestureReleased(p.x, p.y, std::hypot(e.position.x - e.mouseDownPosition.x, e.position.y - e.mouseDownPosition.y) >= 4.0f);
    }
}

}  // namespace bitlody::ui
