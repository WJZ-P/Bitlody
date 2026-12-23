#pragma once
// Things to click: buttons with text and icons, the M/S/R pills of a track, switches and LEDs.
//
//     auto save = std::make_unique<Button>(ui, Caption{"Export", "导出"}, "export");
//     save->id = "topbar.export";
//     save->onClick = [this] { ui.run("export_song"); };
//
// Whatever keeps a state shows the new state at once and then calls onToggle. When the song refuses the
// change, or changes on its own, call setOn() with what is true.
#include "ui/controls/Control.h"

#include <functional>
#include <optional>
#include <string>
#include <utility>

namespace bitlody::ui {

class Button : public Control {
public:
    enum class Look {
        normal,
        primary,    // filled with `tint`: the main action of a dialog, play
        danger,     // filled with the danger colour: deletes something
        flat        // no face until the mouse is over it: toolbars
    };
    Button(UiContext& context, Caption text, std::string icon = {}, Look look = Look::normal);

    // ---- Behaviour
    std::function<void()> onClick;               // when the mouse button is released inside
    std::function<void(bool on)> onToggle;       // with `toggles`; comes before onClick
    bool toggles = false;                        // keeps its state and is lit while on
    bool repeats = false;                        // fires on press and again and again while held: steppers
    bool fireOnPress = false;                    // acts as soon as the mouse button goes down: transport, tools
    juce::ModifierKeys clickMods;                // keys held during the last click

    // ---- Look
    Look look;
    Tint tint = &Theme::accent;                  // fill of primary buttons and while on
    std::optional<Tint> iconTint;                // colour of the icon while off, default: like the text
    bool round = false;                          // a disc instead of a box
    float iconSize = 0.0f;                       // 0: chosen from the height
    gfx::Font font = gfx::fonts::body;
    Align align = Align::center;

    void setOn(bool on);
    bool isOn() const noexcept { return on_; }
    void setText(Caption text);
    void setIcon(std::string icon);
    int idealWidth() const;                      // for the text in the current language
    void click();                                // presses the button like the user would

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    bool keyPressed(const juce::KeyPress& key) override;

protected:
    std::string describe() const override;

private:
    void activate();
    float autoIconSize() const noexcept;
    void drawContent(Canvas& c, RectF r, Color ink, Color iconInk) const;
    Caption text_;
    std::string icon_;
    bool on_ = false, held_ = false;
    double untilRepeat_ = 0.0;
    int repeated_ = 0;
    Spring lit_{0.0f, 0.12f};
};

// A square button with just an icon. The caption becomes the tooltip.
class IconButton : public Button {
public:
    IconButton(UiContext& context, std::string icon, Caption tip, Look look = Look::normal) : Button(context, {}, std::move(icon), look) { setTip(std::move(tip)); }
};

// The small letter buttons of a track: M, S, R. Acts on press.
class TogglePill : public Control {
public:
    TogglePill(UiContext& context, std::string letter, Tint tint, Caption tip = {});

    std::function<void(bool on)> onToggle;
    juce::ModifierKeys clickMods;                // keys held during the last click, e.g. for an exclusive solo
    float faceHeight = 16.0f;                    // drawn height; the bounds should be at least 20 high
    void setOn(bool on);
    bool isOn() const noexcept { return on_; }
    void setBlinking(bool blinking);             // while on: breathes, e.g. an armed track that is recording

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    bool keyPressed(const juce::KeyPress& key) override;

protected:
    std::string describe() const override { return tooltip; }

private:
    void toggle();
    std::string letter_;
    Tint tint_;
    bool on_ = false, blinking_ = false;
    Spring lit_{0.0f, 0.10f};
};

// On/off switch, with an optional label on its right that can be clicked as well. Acts on press.
class Switch : public Control {
public:
    explicit Switch(UiContext& context, Caption label = {});

    std::function<void(bool on)> onToggle;
    Tint tint = &Theme::good;
    void setOn(bool on);
    bool isOn() const noexcept { return on_; }
    int idealWidth() const;

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    bool keyPressed(const juce::KeyPress& key) override;

protected:
    std::string describe() const override;

private:
    void toggle();
    RectF track() const;                         // the switch itself, without the label
    Caption label_;
    bool on_ = false;
    Spring place_{0.0f, 0.20f, 0.62f};
};

// A small light. With onToggle it can be clicked: the "on" light of a track or an effect.
class LedDot : public Control {
public:
    explicit LedDot(UiContext& context, Tint tint = &Theme::good, Caption tip = {});

    std::function<void(bool on)> onToggle;
    float radius = 3.6f;
    void setOn(bool on);
    bool isOn() const noexcept { return on_; }
    void setTint(Tint tint) { if (tint_ != tint) { tint_ = tint; requestFrame(); } }
    void flash() { flash_.trigger(); requestFrame(); }        // lights up for a moment: MIDI came in

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    bool keyPressed(const juce::KeyPress& key) override;

protected:
    std::string describe() const override { return tooltip; }

private:
    void toggle();
    Tint tint_;
    bool on_ = false;
    Spring lit_{0.0f, 0.10f};
    Flash flash_{0.35f};
};

}  // namespace bitlody::ui
