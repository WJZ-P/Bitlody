#pragma once
// One value in the display of the top bar: a large number with its name below. Its parts can be dragged on
// their own, up and down: the whole BPM and the decimals; bar, beat and sixteenth.
//
//  - Drag: one step every 4 units, Shift for finer ones. Esc or the other mouse button takes it back.
//  - Alt and the wheel: single steps. The wheel alone does nothing, because it is so easily turned by accident.
//  - Double click: type a value in place. Return takes it over, Esc does not, Tab goes on to the next readout.
//  - Right click: a menu with all of that.
//
// Derived classes say what to show and what a step means. They read the song while drawing and never keep
// a copy of the value.
#include "ui/DragGesture.h"
#include "ui/controls/Control.h"
#include "ui/controls/TextField.h"
#include "ui/topbar/SongState.h"
#include "ui/topbar/Text.h"

#include <array>
#include <memory>
#include <string>
#include <vector>

namespace bitlody::ui::topbar {

class Readout : public Control {
public:
    Readout(UiContext& context, SongState& state, Caption name);

    // Opens the text field in place of the number. `initial`: what has been typed already.
    void type(const std::string& initial = {});
    bool isTyping() const noexcept { return editor_ != nullptr && editor_->isVisible(); }
    Readout *next = nullptr, *previous = nullptr;            // where Tab goes

    // The value has changed on its own: lights up for a moment, in the colour of the AI when that did it.
    void flash(bool byAi);

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void resized() override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    bool keyPressed(const juce::KeyPress& key) override;

    // Places inside a display that is 40 units high.
    static constexpr float kValueBaseline = 23.0f, kLabelTop = 26.0f, kLabelBaseline = 35.0f;

protected:
    // What is shown right now, from left to right. Parts without an index stand between the others and cannot be dragged.
    struct Part { ShortText text; gfx::Font font; int index = -1; float x = 0.0f, w = 0.0f; };
    struct Parts {
        std::array<Part, 6> items;
        int count = 0;
        void add(ShortText text, gfx::Font font, int index = -1) { if (count < static_cast<int>(items.size())) items[static_cast<std::size_t>(count++)] = {text, font, index}; }
    };
    virtual void read(Parts& parts) const = 0;
    virtual Color ink() const;                               // white, unless the value has a colour of its own
    virtual ShortText label() const { return ShortText(name_.in(ui)); }
    virtual ShortText ghost() const { return {}; }           // what a waiting proposal of an AI would make of it

    // ---- Dragging. Without parts to drag a click calls clicked().
    virtual void beginSteps() {}
    virtual void step(int /*part*/, int /*count*/, bool /*fine*/) {}
    virtual void endSteps(bool /*keep*/) {}                  // keep false: as if nothing had happened
    virtual void clicked() {}
    virtual void labelClicked() {}
    virtual bool labelCanBeClicked() const { return false; }

    // ---- Typing
    virtual std::string typedText() const = 0;               // what the field begins with
    virtual bool take(const std::string& text) = 0;          // false: this cannot be read
    virtual bool typingKey(const juce::KeyPress&) { return false; }     // before the text field gets it

    virtual void reset() {}                                  // Alt or Ctrl/Cmd and a click
    virtual void addMenuItems(std::vector<MenuItem>&) {}
    void contextMenu(float x, float y) override;

    std::string name() const { return name_.in(ui); }
    bool isStepping() const noexcept { return stepping_; }
    bool labelIsHovered() const noexcept { return overLabel_ && isHovered(); }
    void tabbedInto() override { showsFocus_ = true; }
    void refresh();                                          // the value has changed while the text field was open
    void placeParts(Parts& parts) const;                     // from left to right, smaller when they do not fit

    SongState& state_;

private:
    int partAt(float x) const;
    void beginStepping(const juce::MouseEvent& e);
    void endStepping(bool keep);
    void endWheel();                                         // the notches so far are one step for undo
    void closeEditor();
    bool takeTyped();

    Caption name_;
    std::unique_ptr<TextField> editor_;
    DragGesture drag_;
    int part_ = 0;                                           // the one under the pointer or in the hand
    float lastY_ = 0.0f, travelled_ = 0.0f, notches_ = 0.0f;
    bool stepping_ = false, overLabel_ = false, cursorHidden_ = false;
    bool showsFocus_ = false;                                // a drag takes the keyboard as well, for Esc, but needs no outline
    double wheelEndsIn_ = 0.0;
    Spring label_{0.0f, 0.1f};
    Flash flash_{0.7f}, aiFlash_{1.4f};
};

}  // namespace bitlody::ui::topbar
