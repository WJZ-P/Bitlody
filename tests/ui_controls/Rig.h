#pragma once
// A window for the tests that exists only in memory: a root view, simulated input, a clock that runs when a
// test says so, an overlay that notes down what it is asked for, and a clipboard of its own.
#include "api/Session.h"
#include "ui/Frame.h"
#include "ui/Input.h"
#include "ui/Particles.h"
#include "ui/controls/Controls.h"

#include <catch_amalgamated.hpp>

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::testing {

using namespace bitlody::ui;

// Remembers menus, bubbles and drags. Popups are shown for real, so that they can be typed into, and they are
// deleted right inside of close(): the harshest thing an overlay may do to a control.
class FakeOverlay final : public Overlay {
public:
    using Overlay::Overlay;

    void showMenu(std::vector<MenuItem> items, View& owner, RectF) override { openMenu(std::move(items), owner); }
    void showContextMenu(std::vector<MenuItem> items, View& owner, float x, float y) override {
        openMenu(std::move(items), owner);
        menuX = x;
        menuY = y;
    }
    void showPopup(std::unique_ptr<View> content, View& owner, RectF) override {
        popup = std::move(content);
        addAndMakeVisible(*popup);
        owner_ = &owner;
    }
    void showDialog(std::string, std::string, std::vector<DialogButton>) override {}
    void showDialog(std::string, std::unique_ptr<View>, std::vector<DialogButton>) override {}
    void askText(std::string, std::string, std::function<void(std::string)>) override {}
    void close() override {
        menu.clear();
        owner_ = nullptr;
        popup.reset();
    }
    bool isModal() const override { return false; }
    void toast(std::string, Tone, std::string, std::function<void()>) override {}
    void showValue(View&, RectF anchor, std::string text) override {
        bubble = std::move(text);
        bubbleAt = anchor;
    }
    void hideValue() override { bubble.clear(); }
    void startDrag(DragItem item, View&) override { dragged.push_back(std::move(item)); }
    const DragItem* dragging() const override { return dragged.empty() ? nullptr : &dragged.back(); }
    void dragMoved(float, float) override {}
    void dragEnded(bool) override {}
    bool isOpenFor(const View& owner) const override { return owner_ == &owner; }

    // Picks an item of the open menu, by its text.
    void choose(const std::string& text);
    bool has(const std::string& text) const;

    std::vector<MenuItem> menu;
    float menuX = 0.0f, menuY = 0.0f;
    std::unique_ptr<View> popup;
    std::string bubble;
    RectF bubbleAt;
    std::vector<DragItem> dragged;

private:
    void openMenu(std::vector<MenuItem> items, View& owner) {
        menu = std::move(items);
        owner_ = &owner;
    }
    const View* owner_ = nullptr;
};

class FakeParticles final : public Particles {
public:
    using Particles::Particles;
    void sparkle(float x, float y, Color, int) override {
        ++sparkles;
        lastX = x;
        lastY = y;
    }
    void crumble(RectF, Color) override {}
    void assemble(RectF, Color) override {}
    void trail(float, float, float, float, Color) override {}
    int sparkles = 0;
    float lastX = 0.0f, lastY = 0.0f;
};

// The root: takes the keyboard like the main view does, and hears what no control wanted.
class Root final : public View {
public:
    using View::View;
    bool keyPressed(const juce::KeyPress& key) override {
        keys.push_back(key.getTextDescription().toStdString());
        return false;
    }
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override { ++wheels; }
    std::vector<std::string> keys;
    int wheels = 0;
};

struct Rig {
    Rig();
    ~Rig();

    // ---- Things
    template <class V, class... Args>
    V& add(int x, int y, int w, int h, Args&&... args) {
        auto view = std::make_unique<V>(ui, std::forward<Args>(args)...);
        V& out = *view;
        view->setBounds(x, y, w, h);
        root.addAndMakeVisible(*view);
        views.push_back(std::move(view));
        return out;
    }
    void remove(const View& view);              // deletes it at once

    // ---- Time
    bool frame(double seconds = 1.0 / 60.0);    // false: nobody asked for one
    void run(double seconds);                   // so many seconds, with everything that was posted
    int settle();                               // until nobody asks any more; the number of frames. Fails when it never ends
    void deliver();                             // what was posted to the message loop
    bool isIdle();                              // no frames are made, and none is asked for by the last one

    // ---- Input, in units of the view
    void press(const View& v, float x, float y, juce::ModifierKeys mods = {}, int clicks = 1);
    void drag(const View& v, float x, float y, juce::ModifierKeys mods = {});
    void release(const View& v, float x, float y, juce::ModifierKeys mods = {});
    void click(const View& v, float x, float y, juce::ModifierKeys mods = {}, int clicks = 1);
    void click(const View& v) { click(v, v.area().cx(), v.area().cy()); }
    void hover(const View& v, float x, float y);
    void hover(const View& v) { hover(v, v.area().cx(), v.area().cy()); }
    void wheel(const View& v, float x, float y, float notches, juce::ModifierKeys mods = {});        // positive: away from the user
    bool key(int code, int mods = 0, juce::juce_wchar character = 0);
    void type(const std::string& text);         // key by key, as on a keyboard

    gfx::Image picture() { return renderView(ui, root, scale); }

    Session& session;
    UiContext ui;
    Root root;
    FakeOverlay overlay;
    FakeParticles particles;
    InputSimulator input;
    std::vector<std::unique_ptr<View>> views;
    std::string copied;                         // the clipboard
    double now = 100.0;
    float scale = 1.0f;                         // physical pixels per unit

private:
    juce::Point<float> toRoot(const View& v, float x, float y) const { return root.getLocalPoint(&v, juce::Point<float>(x, y)); }
    FrameMaker frames_;
    gfx::DrawList list_;
};

inline const juce::ModifierKeys kShift{juce::ModifierKeys::shiftModifier}, kCommand{juce::ModifierKeys::commandModifier}, kAlt{juce::ModifierKeys::altModifier},
                                kAltShift{juce::ModifierKeys::altModifier | juce::ModifierKeys::shiftModifier};
inline const juce::ModifierKeys kRight{juce::ModifierKeys::rightButtonModifier};

}  // namespace bitlody::testing
