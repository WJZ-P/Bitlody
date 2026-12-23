#include "ui/overlay/Floater.h"

#include "ui/controls/TextField.h"
#include "ui/overlay/OverlayView.h"

namespace bitlody::ui {

KeyboardOwner KeyboardOwner::current(UiContext& ui) {
    KeyboardOwner k;
    k.view = ui.focused.getComponent();
    k.native = juce::Component::getCurrentlyFocusedComponent();
    return k;
}

void KeyboardOwner::restore(UiContext& ui) const {
    auto* const old = view.getComponent();
    if (auto* v = dynamic_cast<View*>(old); v != nullptr && isShownIn(*v, nullptr)) {
        v->takeFocus();
        return;
    }
    ui.focused = nullptr;
    if (auto* n = native.getComponent(); n != nullptr && n != old && n->isShowing()) n->grabKeyboardFocus();
    ui.requestFrame();
}

bool isShownIn(const juce::Component& component, const juce::Component* root) {
    const juce::Component* c = &component;
    for (; c->isVisible(); c = c->getParentComponent())
        if (c == root || c->getParentComponent() == nullptr) return root == nullptr || c == root;
    return false;
}

bool focusFirstText(juce::Component& content) {
    if (!content.isVisible() || !content.isEnabled() || content.getProperties().contains("noFirstText")) return false;
    if (auto* box = dynamic_cast<TextBox*>(&content)) {
        if (box->isReadOnly()) return false;
        box->startTyping(true);
        return true;
    }
    for (auto* child : content.getChildren())
        if (focusFirstText(*child)) return true;
    return false;
}

void Floater::focusLost(FocusChangeType) {
    // Within the window the focus only moves where we send it. When nobody has it any more, the window itself lost it.
    if (isOpen() && closesWithFocusLoss() && juce::Component::getCurrentlyFocusedComponent() == nullptr) host_.close(*this);
}

}  // namespace bitlody::ui
