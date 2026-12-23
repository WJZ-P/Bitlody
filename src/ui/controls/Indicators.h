#pragma once
// Things that tell something: progress, spinner, badge, chip, the content of a help box, and what an empty
// panel shows instead of nothing.
#include "ui/controls/Button.h"
#include "ui/controls/Control.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace bitlody::ui {

// How far a render or an import is. Without a value it only shows that something is going on.
class ProgressBar : public Control {
public:
    explicit ProgressBar(UiContext& context, Tint tint = &Theme::accent);
    void setValue(std::optional<float> value);   // 0..1; nothing: unknown
    std::optional<float> value() const noexcept { return value_; }
    float thickness = 4.0f;

    void draw(Canvas& c) override;
    void tick(double dt) override;

protected:
    std::string describe() const override;

private:
    Tint tint_;
    std::optional<float> value_ = 0.0f;
    Spring shown_{0.0f, 0.25f};
};

// A ring of little squares that run in a circle. As large as its bounds; asks for frames only while it spins.
class Spinner : public Control {
public:
    explicit Spinner(UiContext& context, Tint tint = &Theme::accent);
    void setSpinning(bool spinning);             // fades out when it stops
    bool isSpinning() const noexcept { return spinning_; }

    void draw(Canvas& c) override;
    void tick(double dt) override;

private:
    Tint tint_;
    bool spinning_ = true;
    Spring there_{1.0f, 0.15f};
};

// A small number or word on a coloured pill. Hops when it changes.
class Badge : public Control {
public:
    explicit Badge(UiContext& context, Caption text = {}, Tint tint = &Theme::accent);
    void setText(Caption text);                  // empty: the badge disappears
    int idealWidth() const;

    void draw(Canvas& c) override;
    void tick(double dt) override;

private:
    Caption text_;
    Tint tint_;
    Spring size_{1.0f, 0.25f, 0.45f};
};

// A word that can be clicked, switched on (filters) or removed (tags).
class Chip : public Control {
public:
    Chip(UiContext& context, Caption text, std::string icon = {});

    std::function<void()> onClick;
    std::function<void(bool on)> onToggle;       // with `toggles`; comes before onClick
    std::function<void()> onRemove;              // shows a small x
    bool toggles = false;
    Tint tint = &Theme::accent;
    void setOn(bool on);
    bool isOn() const noexcept { return on_; }
    const Caption& text() const noexcept { return text_; }
    int idealWidth() const;

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    bool keyPressed(const juce::KeyPress& key) override;

protected:
    std::string describe() const override { return tooltip.empty() ? text_.in(ui) : tooltip; }

private:
    bool onCross(float x) const noexcept { return onRemove && x >= area().w - 20.0f; }
    void activate();
    Caption text_;
    std::string icon_;
    bool on_ = false, held_ = false, overCross_ = false;
    Spring lit_{0.0f, 0.11f};
};

// Title, shortcut and a few lines of help, for Overlay::showPopup() and help pages. (The short tooltips under
// the pointer are made by the overlay itself, from View::tooltip.)
class TooltipContent : public View {
public:
    TooltipContent(UiContext& context, Caption title, std::string shortcut, Caption body, std::string icon = {});
    void fit(int maxWidth = 280);                // sizes itself for the text; done once by the constructor

    void draw(Canvas& c) override;

private:
    Caption title_, body_;
    std::string shortcut_, icon_;                // shortcut: keys separated by "+", every one becomes a key cap
};

// Fills a panel that has nothing to show yet: a picture, what belongs here, and the button that starts it.
class EmptyState : public View {
public:
    EmptyState(UiContext& context, std::string icon, Caption title, Caption message = {});
    std::string sprite;                          // a pixel picture instead of the icon, e.g. "cat"
    Button& setAction(Caption text, std::string icon, std::function<void()> action);

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void resized() override;

private:
    struct Layout { float picture, title, message, action, width; };
    Layout layout() const;
    std::string icon_;
    Caption title_, message_;
    std::unique_ptr<Button> action_;
    bool chinese_ = true;
};

// The gap between two panels: drag it to share the space differently. Give it the whole gap, 6 to 10 units.
//
//     splitter->onBegin = [this] { before_ = browserWidth_; };
//     splitter->onDrag = [this](float distance) { setBrowserWidth(before_ + distance); };
class Splitter : public Control {
public:
    Splitter(UiContext& context, bool vertical); // vertical: a standing bar that moves sideways
    std::function<void()> onBegin;
    std::function<void(float distance)> onDrag;  // since the drag began
    std::function<void()> onEnd;
    std::function<void()> onReset;               // double click

    void draw(Canvas& c) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;

protected:
    std::string describe() const override;

private:
    float place(const juce::MouseEvent& e) const;
    const bool vertical_;
    bool held_ = false;
    float start_ = 0.0f;
};

}  // namespace bitlody::ui
