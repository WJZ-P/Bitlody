#pragma once
// Which panel was used last. It has the keyboard: keys that the view with the focus does not want go to it, menus and
// buttons of the bars act on it, and it is marked at its corners. Two things make a panel the active one: a click into
// it, wherever that lands, and a view in it taking the focus.
#include "ui/View.h"

#include <functional>
#include <vector>

namespace bitlody::ui {

class PanelFocus final : private juce::MouseListener, private juce::FocusChangeListener, private juce::KeyListener {
public:
    // panelOf: the panel that a view belongs to, null when it is part of a bar or of the overlay.
    // firstLook: sees each key before the view that has the focus does; true: it is dealt with.
    PanelFocus(UiContext& context, View& root, std::function<View*(const juce::Component&)> panelOf, std::function<bool(const juce::KeyPress&)> firstLook);
    ~PanelFocus() override;

    View* active() const noexcept { return active_.getComponent(); }
    void activate(View& panel);                     // gives it the keyboard, to the view that had it last
    void update();                                  // once per frame, and before a key is acted on

    // Asks the views of the active panel that would have got the key if it had the focus right now.
    bool passKey(const juce::KeyPress& key);
    View* receiver() const;                         // the view of the active panel that keys go to

private:
    void mouseDown(const juce::MouseEvent& e) override { pressed(e.originalComponent); }
    void globalFocusChanged(juce::Component* focused) override;
    bool keyPressed(const juce::KeyPress& key, juce::Component*) override { return firstLook_(key); }

    void pressed(juce::Component* c);
    void restoreNative();
    bool inOverlay(const juce::Component* c) const;
    View* lastIn(View& panel) const;

    UiContext& ui_;
    View& root_;
    const std::function<View*(const juce::Component&)> panelOf_;
    const std::function<bool(const juce::KeyPress&)> firstLook_;

    using Ref = juce::Component::SafePointer<juce::Component>;
    juce::Component::SafePointer<View> active_;
    struct Memory { juce::Component::SafePointer<View> panel, view; };
    std::vector<Memory> memory_;                    // who had the focus last in each panel
    Ref seenFocus_, seenPress_;
    juce::Component::SafePointer<View> waiting_;    // was clicked, but the click opened a menu that has the keyboard now
    Ref ownerBefore_;                               // who had it before that
    Ref listening_;                                 // has our KeyListener
};

}  // namespace bitlody::ui
