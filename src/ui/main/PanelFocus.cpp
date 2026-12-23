#include "ui/main/PanelFocus.h"

#include "ui/Overlay.h"
#include "ui/controls/Control.h"
#include "ui/overlay/Floater.h"

#include <algorithm>
#include <utility>

namespace bitlody::ui {

PanelFocus::PanelFocus(UiContext& context, View& root, std::function<View*(const juce::Component&)> panelOf, std::function<bool(const juce::KeyPress&)> firstLook)
    : ui_(context), root_(root), panelOf_(std::move(panelOf)), firstLook_(std::move(firstLook)) {
    root_.addMouseListener(this, true);
    juce::Desktop::getInstance().addFocusChangeListener(this);
}

PanelFocus::~PanelFocus() {
    juce::Desktop::getInstance().removeFocusChangeListener(this);
    root_.removeMouseListener(this);
    if (listening_ != nullptr) listening_->removeKeyListener(this);
}

bool PanelFocus::inOverlay(const juce::Component* c) const { return c != nullptr && ui_.overlay != nullptr && (c == ui_.overlay || ui_.overlay->isParentOf(c)); }

View* PanelFocus::lastIn(View& panel) const {
    for (const auto& m : memory_)
        if (m.panel == &panel && m.view != nullptr && panel.isParentOf(m.view) && isShownIn(*m.view, &root_)) return m.view.getComponent();
    return &panel;
}

View* PanelFocus::receiver() const { return active_ == nullptr ? nullptr : lastIn(*active_); }

void PanelFocus::activate(View& panel) {
    if (active_ != &panel) {
        active_ = &panel;
        ui_.requestFrame();
    }
    const auto* focused = ui_.focused.getComponent();
    if (inOverlay(focused)) {                       // it gets the keyboard when what is open there has closed
        waiting_ = &panel;
        ownerBefore_ = seenFocus_.getComponent();
        return;
    }
    waiting_ = nullptr;
    if (focused == nullptr || (focused != &panel && !panel.isParentOf(focused))) lastIn(panel)->takeFocus();
    seenFocus_ = ui_.focused.getComponent();
}

void PanelFocus::pressed(juce::Component* c) {
    seenPress_ = c;
    // A click anywhere else ends typing. Most views see to that themselves; the field must not keep the keys because
    // one of them forgets. A field that this very click has opened is not meant.
    auto* const field = ui_.focused.getComponent();
    if (field != nullptr && c != nullptr && field == seenFocus_.getComponent() && !inOverlay(field) && !inOverlay(c) && !c->isParentOf(field)) Control::finishTyping(ui_, c);
    View* const panel = c != nullptr ? panelOf_(*c) : nullptr;
    if (panel == nullptr) {                         // the bars leave the keyboard where it is
        if (!inOverlay(c)) restoreNative();
        return;
    }
    activate(*panel);
    restoreNative();
}

// JUCE gives the keyboard to the nearest parent of a clicked view that wants it, which is the window for everything
// that does not. The interface keeps its own idea of the focus, and the two must not drift apart.
void PanelFocus::restoreNative() {
    auto* const focused = ui_.focused.getComponent();
    if (focused == nullptr) {                       // a control that had it has let it go
        if (active_ != nullptr && isShownIn(*active_, &root_)) lastIn(*active_)->takeFocus();
    } else if (focused != juce::Component::getCurrentlyFocusedComponent() && focused->isShowing()) {
        focused->grabKeyboardFocus();
    }
}

void PanelFocus::update() {
    // Simulated input does not reach mouse listeners.
    if (auto* c = ui_.pressed.getComponent(); c != seenPress_.getComponent()) {
        if (c != nullptr) pressed(c);
        else seenPress_ = nullptr;
    }
    auto* const focused = ui_.focused.getComponent();
    if (waiting_ != nullptr && !inOverlay(focused)) {
        // The menu is closed. If the keyboard is back where it was, it goes on to the panel that was clicked; if an
        // item of the menu has sent it elsewhere, it stays there.
        View* const panel = waiting_.getComponent();
        waiting_ = nullptr;
        if (focused == ownerBefore_.getComponent()) {
            activate(*panel);
            return;
        }
    }
    if (focused != seenFocus_.getComponent()) {
        if (!inOverlay(focused)) seenFocus_ = focused;
        if (View* const panel = focused != nullptr ? panelOf_(*focused) : nullptr) {
            if (active_ != panel) ui_.requestFrame();
            active_ = panel;
            auto* const view = dynamic_cast<View*>(focused);
            const auto it = std::find_if(memory_.begin(), memory_.end(), [&](const Memory& m) { return m.panel == panel; });
            if (it != memory_.end()) it->view = view;
            else if (view != nullptr) memory_.push_back({panel, view});
        }
    }
}

bool PanelFocus::passKey(const juce::KeyPress& key) {
    // Did the key come through the panel? Then it has said no already. With a real keyboard JUCE knows who had the
    // focus, simulated keys start at the view that has it in our own books.
    const auto* start = juce::Component::getCurrentlyFocusedComponent();
    if (start == nullptr || (start != &root_ && !root_.isParentOf(start))) start = ui_.focused.getComponent();
    View* const panel = active();
    if (panel == nullptr || inOverlay(start) || start == panel || panel->isParentOf(start)) return false;
    for (juce::Component* c = receiver(); c != nullptr && c != &root_; c = c->getParentComponent()) {
        const Ref alive(c);
        if (c->keyPressed(key)) return true;
        if (alive == nullptr) return true;          // it did something, or it would still be there
    }
    return false;
}

void PanelFocus::globalFocusChanged(juce::Component* focused) {
    if (listening_ != nullptr) listening_->removeKeyListener(this);
    listening_ = nullptr;
    // A window that has just opened keeps the keyboard for itself, and there no key would reach us.
    if (focused != nullptr && focused->isParentOf(&root_)) {
        restoreNative();
        return;
    }
    if (focused == nullptr || !root_.isParentOf(focused) || inOverlay(focused)) return;
    focused->addKeyListener(this);
    listening_ = focused;
}

}  // namespace bitlody::ui
