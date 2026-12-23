#pragma once
// Controls that hold a number: Knob, Slider, Fader and NumberField. All of them work from a ParamSpec,
// which supplies name, range, curve, unit and text.
//
//     auto cutoff = std::make_unique<Knob>(ui, spec);
//     cutoff->onChange = [this](double v) { setParam("cutoff", v); };      // edit with a merge key
//     cutoff->onEnd = [this] { ui.doc().endGesture(); };
//     cutoff->setValue(device.value("cutoff"));                            // whenever the song changes
//
// Mouse: drag, Shift for fine steps, Alt+wheel, double click or Ctrl/Alt click for the default value, right
// click for a menu. Keys: arrows, Page Up/Down, Home/End, Delete for the default, Enter or a digit to type.
#include "devices/Param.h"
#include "ui/controls/Control.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::ui {

class TextField;

class ValueControl : public Control {
public:
    ~ValueControl() override;

    // ---- What the user does. One gesture is one step for undo.
    std::function<void()> onBegin;                               // before its first change
    std::function<void(double value)> onChange;                  // at once, with every step
    std::function<void()> onEnd;                                 // let go; after the wheel and the keys a moment later
    std::function<void(std::vector<MenuItem>& items)> onMenuItems;       // adds to the context menu: automate, MIDI learn...

    // ---- What the song says
    const ParamSpec& spec() const noexcept { return spec_; }
    void setSpec(ParamSpec spec);                                // shows another parameter from now on, without animation
    void setValue(double value);                                 // glides there with a soft flash. During a gesture it waits for the end
    double value() const noexcept { return value_; }
    void setLive(std::optional<double> value);                   // what is heard while automation or a modulator moves the parameter
    void setLearning(bool learning);                             // waiting for a MIDI controller: pulses

    // ---- Text
    std::function<std::string(double value)> format;             // instead of the text of the spec
    std::function<std::optional<double>(const std::string& text)> parse;
    std::string valueText() const { return format ? format(value_) : spec_.format(value_, ui.chinese); }

    // ---- As if the user did it
    void change(double value);
    void reset() { change(spec_.def); }
    void typeValue() { openEntry({}); }                          // asks for a number

    Tint tint = &Theme::accent;
    bool showsBubble = true;                                     // the value next to the control while it changes

    void tick(double dt) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    bool keyPressed(const juce::KeyPress& key) override;

protected:
    ValueControl(UiContext& context, ParamSpec spec);

    // ---- For the controls below
    virtual void beginDrag(const juce::MouseEvent&) {}
    virtual void dragBy(const juce::MouseEvent& e, float dx, float dy) = 0;     // since the last event
    virtual void doubleClicked() { reset(); }
    virtual bool stepBy(double steps, bool fine);                // wheel and keys; false: this control is gone
    virtual RectF bubbleArea() const { return area(); }
    std::string describe() const override;
    void contextMenu(float x, float y) override;
    virtual void openEntry(std::string initial);                 // the box to type in; initial: what has been typed already

    // Moves along the scale, 0..1 for all of it. Rests for a moment at the detent. False: this control is gone.
    bool nudge(double amount, bool fine);
    enum class Motion { follow, glide };
    bool apply(double value, Motion motion);
    void hideCursorFor(const juce::MouseEvent& e);               // endless dragging: the pointer stays where it was pressed

    bool isDiscrete() const noexcept { return spec_.integer || spec_.isChoice(); }
    int steps() const noexcept;                                  // of a discrete parameter
    bool isBipolar() const noexcept { return bipolar_; }
    std::optional<double> detent() const noexcept { return detent_; }
    float zero() const noexcept;                                 // where the coloured part begins, 0..1
    float shown() const noexcept;                                // 0..1 as drawn, on its way to the value
    std::optional<float> live() const noexcept { return live_; }
    float flash() const noexcept { return flash_.value(); }
    bool isHeld() const noexcept { return held_; }
    bool isChanging() const noexcept { return gesture_ || held_; }
    void drawLearning(Canvas& c, RectF r, float radius) const;   // first of all: the light belongs behind the control
    double fromTravel(double travel) const noexcept;             // the scale with the detent, as the pointer sees it
    double toTravel(double normal) const noexcept;
    double valueAt(double normal) const noexcept;                // exactly 0 at the detent, without rounding errors

private:
    bool begin();
    bool end();
    void showBubble();
    void hideBubble();
    void readSpec();
    ParamSpec spec_;
    double value_ = 0.0, travel_ = 0.0, partialStep_ = 0.0;
    std::optional<double> detent_, outside_;                     // outside_: arrived during a gesture
    std::optional<float> live_;
    bool bipolar_ = false, held_ = false, gesture_ = false, placed_ = false, learning_ = false, bubble_ = false, cursorHidden_ = false;
    double endsIn_ = 0.0;                                        // of a gesture made with the wheel or the keys
    float lastX_ = 0.0f, lastY_ = 0.0f;
    Spring shown_{0.0f, 0.17f, 0.85f};
    Flash flash_{0.55f};
};

// A round knob with a ring that shows the value. Dragging goes up and down, or around it when the setting
// "ui.knob_drag" is "circular".
class Knob : public ValueControl {
public:
    Knob(UiContext& context, ParamSpec spec);

    float radius = 0.0f;                                         // of the ring, 0: as large as the bounds allow
    bool showsLabel = true;                                      // the name below; under the pointer the value takes its place
    Caption label;                                               // instead of the name of the parameter

    void draw(Canvas& c) override;

protected:
    void beginDrag(const juce::MouseEvent& e) override;
    void dragBy(const juce::MouseEvent& e, float dx, float dy) override;
    RectF bubbleArea() const override;

private:
    struct Shape { float x, y, r; };
    Shape shape() const noexcept;
    bool circular_ = false;
    std::optional<float> angle_;                                 // of the pointer around the centre
};

// Horizontal, for pan, sends and zoom. A click moves the grip there. Signed ranges are filled from zero.
class Slider : public ValueControl {
public:
    Slider(UiContext& context, ParamSpec spec) : ValueControl(context, std::move(spec)) {}
    float gripRadius = 5.0f;

    void draw(Canvas& c) override;

protected:
    void beginDrag(const juce::MouseEvent& e) override;
    void dragBy(const juce::MouseEvent& e, float dx, float dy) override;
    RectF bubbleArea() const override;

private:
    float startX() const noexcept { return gripRadius + 1.0f; }
    float length() const noexcept { return std::max(1.0f, area().w - 2.0f * startX()); }
    float gripX() const noexcept { return startX() + length() * shown(); }
    float grab_ = 0.0f;                                          // from the grip to the pointer
};

// Vertical, for the mixer. Moves with the pointer and never jumps to it.
class Fader : public ValueControl {
public:
    Fader(UiContext& context, ParamSpec spec) : ValueControl(context, std::move(spec)) {}
    bool showsScale = false;                                     // dB marks on the left; needs about 24 units more

    static constexpr float kHandleWidth = 22.0f, kHandleHeight = 18.0f;
    float centreX() const noexcept { return showsScale ? area().w - 13.0f : area().cx(); }
    float yOf(double value) const noexcept;                      // the centre of the handle at a value, to align other things

    void draw(Canvas& c) override;

protected:
    void dragBy(const juce::MouseEvent& e, float dx, float dy) override;
    RectF bubbleArea() const override;

private:
    float length() const noexcept { return std::max(1.0f, area().h - kHandleHeight); }
};

// A number that can be dragged and typed: tempo, position, lengths.
class NumberField : public ValueControl {
public:
    NumberField(UiContext& context, ParamSpec spec);
    ~NumberField() override;

    // What one step adds. With several steps every part of the text between dots has its own, from left to
    // right: {1, 0.01} for a tempo, {4, 1, 0.25} for bar.beat.step. Empty: 1/50 of the scale, like a knob.
    std::vector<double> steps;
    gfx::Font font = gfx::fonts::body;
    Tint ink = &Theme::text;
    Align align = Align::center;
    bool bare = false;                                           // only the text, for displays; on an LCD: ink = paint::lcdInk
    bool showsUnit = true;

    bool isTyping() const noexcept;

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void resized() override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;

protected:
    void beginDrag(const juce::MouseEvent& e) override;
    void dragBy(const juce::MouseEvent& e, float dx, float dy) override;
    void doubleClicked() override { typeValue(); }
    void openEntry(std::string initial) override;                // right in the field instead of a popup
    bool stepBy(double count, bool fine) override;

private:
    struct Part { std::string text; float x = 0.0f, w = 0.0f; };
    std::string number() const;                                  // the text, without the unit unless it is shown
    std::vector<Part> split() const;
    int partAt(float x) const;
    bool add(double count, bool fine);
    void closeEditor();
    std::unique_ptr<TextField> editor_;
    int part_ = 0;
    float dragged_ = 0.0f;
    int axis_ = 0;                                               // of the drag: 1 sideways, 2 up and down
};

}  // namespace bitlody::ui
