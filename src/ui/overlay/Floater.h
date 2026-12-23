#pragma once
// Base of everything that lies above the window and takes the input until it is closed: menus, popups,
// dialogs, the command palette. A floater fills the whole window, so that it sees every click; what people
// see is a box inside it.
//
// Life: OverlayView::open() puts it on the stack and calls opened(). Whoever wants it to go calls
// OverlayView::close(); from then on it takes no input and fades out, and the overlay deletes it.
#include "ui/overlay/Floating.h"

namespace bitlody::ui {

class OverlayView;

// Whether a view and everything around it is visible, up to `root` (null: up to the top). Unlike
// Component::isShowing() this does not need a real window.
bool isShownIn(const juce::Component& component, const juce::Component* root);

// Gives the keyboard to the first text field in a view. False when there is none, or the view has the property "noFirstText".
bool focusFirstText(juce::Component& content);

// Who has the keyboard, so that it can be given back later. The interface keeps track of the focus itself
// (UiContext::focused); JUCE has its own idea of it, which also has to be restored in a real window.
struct KeyboardOwner {
    juce::Component::SafePointer<juce::Component> view, native;

    static KeyboardOwner current(UiContext& ui);
    void restore(UiContext& ui) const;
};

class Floater : public View {
public:
    Floater(OverlayView& host, UiContext& context, float secondsIn, float secondsOut) : View(context), host_(host), presence_(secondsIn, secondsOut) {}

    virtual void opened() = 0;                              // in the tree and sized: build it, place it, take the keyboard
    virtual void windowResized() = 0;
    virtual void closing() {}                               // no longer open: let go of everything that belongs to the caller
    virtual void draggedOut(bool /*away*/) {}               // something is being dragged out of it: be out of the way, or come back
    virtual bool isModal() const { return false; }          // dialogs: the window below must wait
    virtual bool closesWithFocusLoss() const { return false; }   // menus go when another program comes to the front

    bool isOpen() const noexcept { return presence_.shown(); }
    bool isGone() const noexcept { return presence_.gone(); }
    bool holds(const juce::Component* c) const { return c != nullptr && (c == this || isParentOf(c)); }

    void focusLost(FocusChangeType) override;

protected:
    View* openedFrom() const noexcept { return owner_.getComponent(); }

    OverlayView& host_;
    Presence presence_;

private:
    friend class OverlayView;                               // the rest is kept by the overlay
    juce::Component::SafePointer<View> owner_;              // the view it was opened from; when that goes, this goes too
    bool hasOwner_ = false;
    KeyboardOwner before_;
};

}  // namespace bitlody::ui
