#pragma once
// Pointer tracking for real input and simulated input for tests, screenshots and AIs.
#include "core/Result.h"
#include "ui/View.h"

namespace bitlody::ui {

// Attached to the root view: keeps UiContext::hovered / pressed up to date from real mouse events.
class PointerTracker final : public juce::MouseListener {
public:
    PointerTracker(UiContext& context, juce::Component& root) : ui_(context), root_(root) { root_.addMouseListener(this, true); }
    ~PointerTracker() override { root_.removeMouseListener(this); }
    void mouseEnter(const juce::MouseEvent& e) override { hover(e.originalComponent); }
    void mouseMove(const juce::MouseEvent& e) override { hover(e.originalComponent); }
    void mouseExit(const juce::MouseEvent& e) override { if (ui_.hovered == e.originalComponent) hover(nullptr); }
    void mouseDown(const juce::MouseEvent& e) override { ui_.pressed = e.originalComponent; ui_.requestFrame(); }
    void mouseUp(const juce::MouseEvent&) override { ui_.pressed = nullptr; ui_.requestFrame(); }

private:
    void hover(juce::Component* c) { if (ui_.hovered != c) { ui_.hovered = c; ui_.requestFrame(); } }
    UiContext& ui_;
    juce::Component& root_;
};

// Sends made-up mouse and keyboard events through a component tree, without a window or a real mouse.
// Coordinates are units of the root view.
class InputSimulator {
public:
    InputSimulator(UiContext& context, View& root) : ui_(context), root_(root) {}

    void move(float x, float y, juce::ModifierKeys mods = {});
    void press(float x, float y, juce::ModifierKeys mods = {}, int clicks = 1);     // left button unless mods say otherwise
    void drag(float x, float y, juce::ModifierKeys mods = {});
    void release(float x, float y, juce::ModifierKeys mods = {});
    void click(float x, float y, juce::ModifierKeys mods = {}, int clicks = 1);     // clicks = 2: double click
    void wheel(float x, float y, float dx, float dy, juce::ModifierKeys mods = {});
    bool key(const juce::KeyPress& key);                                            // true when something handled it
    void type(const std::string& utf8);                                             // characters into the focused field

    // One JSON event, the format of the ui_input command:
    //   {"type":"click","x":10,"y":20,"button":"left","count":1,"mods":"ctrl+shift"}
    //   {"type":"drag","from":[10,20],"to":[90,20],"steps":8,"mods":""}
    //   {"type":"move"|"down"|"up","x":..,"y":..}   {"type":"wheel","x":..,"y":..,"dx":0,"dy":-1}
    //   {"type":"key","key":"ctrl+z"}   {"type":"text","text":"..."}
    // "target": "<view id>" instead of x/y aims at the centre of that view, "ox"/"oy" shift the point. `between` runs after every
    // step of a drag, so that a frame can be produced.
    Result<void> run(const Json& event, const std::function<void()>& between = {});

    View* findById(const std::string& id) const;

private:
    juce::Component* at(float x, float y) const;
    juce::MouseEvent make(juce::Component& target, float x, float y, juce::ModifierKeys mods, int clicks, bool dragged) const;
    UiContext& ui_;
    View& root_;
    juce::Component::SafePointer<juce::Component> captured_;
    float downX_ = 0, downY_ = 0;
    int clicks_ = 1;
    bool moved_ = false;
    juce::ModifierKeys buttons_;
};

juce::ModifierKeys parseModifiers(const std::string& text);     // "ctrl+shift"; "ctrl" means Cmd on macOS

}  // namespace bitlody::ui
