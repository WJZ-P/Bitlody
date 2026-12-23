#pragma once
// What all controls have in common: labels in two languages, colours that follow the theme, the hover,
// press and click animations, keyboard focus, and callbacks that are allowed to delete the control.
//
// Using a control:
//  - Its bounds are its visible face. Shadow, glow and focus ring are drawn a little outside of them, so
//    leave about 4 units between neighbours. Things that look smaller than 20 units (pills, sliders, LEDs)
//    draw themselves in the middle of their bounds and react everywhere in them: give them 20 or more.
//  - Set `id` for tests and AIs. Tooltip and hint have sensible defaults; set `tooltip` and `hint` to
//    say more.
//  - Callbacks run at once, inside the mouse or key event. set...() functions show a change that came
//    from somewhere else and never call back.
//  - Clicking a control leaves the keyboard focus where it is, so that Space still starts playback. Only
//    text fields and lists take it. In dialogs Tab reaches every control, see moveFocus().
#include "ui/Overlay.h"
#include "ui/View.h"

#include <functional>
#include <optional>
#include <string>
#include <utility>

namespace bitlody::ui {

// A text in both languages, written {"Export", "导出"}. A single string, such as a track name, serves for both.
struct Caption {
    Caption() = default;
    Caption(const char* text) : en(text) {}
    Caption(std::string text) : en(std::move(text)) {}
    Caption(std::string english, std::string chinese) : en(std::move(english)), zh(std::move(chinese)) {}

    bool empty() const noexcept { return en.empty() && zh.empty(); }
    const std::string& in(const UiContext& ui) const noexcept { return ui.tr(en, zh); }
    friend bool operator==(const Caption& a, const Caption& b) { return a.en == b.en && a.zh == b.zh; }

    std::string en, zh;
};

// A colour that follows the theme: &Theme::play, Tint::track(4), a function such as paint::lcdInk, or a fixed Color.
class Tint {
public:
    Tint(Color Theme::*member) noexcept : member_(member) {}
    Tint(Color (*derived)(const Theme&)) noexcept : derived_(derived) {}
    Tint(Color fixed) noexcept : fixed_(fixed) {}
    static Tint track(int index) noexcept {
        Tint t{Color()};
        t.track_ = index < 0 ? 0 : index;
        return t;
    }
    Color in(const Theme& theme) const { return member_ != nullptr ? theme.*member_ : derived_ != nullptr ? derived_(theme) : track_ >= 0 ? theme.track(track_).base : fixed_; }
    friend bool operator==(const Tint& a, const Tint& b) noexcept { return a.member_ == b.member_ && a.derived_ == b.derived_ && a.track_ == b.track_ && a.fixed_ == b.fixed_; }

private:
    Color Theme::*member_ = nullptr;
    Color (*derived_)(const Theme&) = nullptr;
    int track_ = -1;
    Color fixed_;
};

class Control : public View {
public:
    explicit Control(UiContext& context);
    ~Control() override;

    // Right click (or Ctrl-click on macOS) at a local position.
    std::function<void(float x, float y)> onMenu;

    // Tooltip in both languages; follows the language until somebody writes to `tooltip` directly.
    void setTip(Caption tip);

    // Freezes the control in one state, for pictures such as the gallery. ripple: 0 just clicked .. 1 over.
    struct Pose { float hover = 0.0f, press = 0.0f, focus = 0.0f, ripple = 1.0f; };
    std::optional<Pose> pose;

    bool focusable = true;                       // Tab stops here
    std::string hintText() override { return hint.empty() ? describe() : hint; }

    void tick(double dt) override;
    bool keyPressed(const juce::KeyPress& key) override;
    void focusGained(FocusChangeType) override;
    void focusLost(FocusChangeType) override;
    void enablementChanged() override { requestFrame(); }

    // Takes the keyboard and remembers who had it; leaveFocus() gives it back (or to the panel around the control).
    void enterFocus();
    void leaveFocus();

    // Ends typing in the text field that has the focus and takes its text over. Every control does this
    // when it is pressed; views that react to clicks without taking the focus should do the same.
    static void finishTyping(UiContext& ui, const juce::Component* except = nullptr);

protected:
    // ---- For derived controls
    virtual std::string describe() const { return {}; }   // the hint when `hint` is empty
    virtual void languageChanged() {}                     // also called before the first frame
    virtual void finishEditing() {}                       // text fields: take over what was typed and leave
    virtual void tabbedInto() {}                          // Tab brought the keyboard here
    virtual void contextMenu(float x, float y) { fire(onMenu, x, y); }

    // First line of every mouseDown(): ends typing elsewhere and handles the context menu. False: there is
    // nothing more to do, and the control may be gone.
    bool acceptPress(const juce::MouseEvent& e);

    // In a dialog, or in another part of the window that keeps Tab to itself: Return and Esc mean something there.
    bool insideFocusScope() const;

    static bool isActivation(const juce::KeyPress& key);  // Enter or Space: does what a click does

    // Calls a callback that may delete this control. Returns false when it did: touch nothing then.
    template <class... A, class... B>
    bool fire(const std::function<void(A...)>& callback, B&&... args) {
        const juce::Component::SafePointer<juce::Component> alive(this);
        if (const auto copy = callback) copy(std::forward<B>(args)...);   // a copy: the original may die while it runs
        return alive != nullptr;
    }
    // For tick(): runs fn from the message loop, unless the control is gone by then. Callbacks must not run
    // inside tick(), because they may delete views and the tree is being walked.
    void later(std::function<void()> fn);

    // Springs of this control, 0..1. press() overshoots a little below 0 when the button is let go.
    float hover() const noexcept { return hover_; }
    float press() const noexcept { return press_; }
    float focusGlow() const noexcept { return focus_; }
    float fade() const noexcept { return fade_; }         // 1 enabled .. 0.4 disabled

    void sink(float x, float y);                          // the mouse button went down here
    void sinkWithoutRipple() { press_.snap(1.0f); requestFrame(); }
    void rise() { press_.set(0.0f); requestFrame(); }
    void startRipple(float x, float y);
    void drawRipple(Canvas& c, RectF r, float radius, Color color) const;
    void drawFocus(Canvas& c, RectF r, float radius) const;
    void sparkle(float x, float y, Color color, int count = 5);   // a few little squares fly off: something was switched on

    // Advance an animation; ask for the next frame while it moves; jump to the end when the user prefers less motion.
    void animate(Spring& s, double dt) { if (ui.reducedMotion) s.snap(s.target()); else if (s.step(dt)) requestFrame(); }
    void animate(Progress& p, double dt) { if (ui.reducedMotion) p.finish(); else if (p.step(dt)) requestFrame(); }
    void animate(Flash& f, double dt) { if (f.step(dt)) requestFrame(); }

private:
    friend bool moveFocus(View& scope, const Control* from, bool forward);
    Spring hover_{0.0f, 0.09f}, press_{0.0f, 0.24f, 0.5f}, focus_{0.0f, 0.12f}, fade_{1.0f, 0.12f};
    Progress ripple_{0.22f};
    float rippleX_ = 0.0f, rippleY_ = 0.0f;
    Caption tip_;
    std::string writtenTip_;                              // what setTip() put into `tooltip`
    std::optional<bool> chinese_;
    juce::Component::SafePointer<View> returnTo_;
};

// Moves the keyboard focus to the next (or previous) control inside `scope`, in the order in which they
// were added, and around at the end. `from` null: the first or last one. Returns false when there is none.
// A control with the focus calls this for Tab with the nearest parent that is a keyboard focus container
// (Component::setFocusContainerType), or the whole window; dialogs make themselves one to keep Tab inside.
bool moveFocus(View& scope, const Control* from, bool forward);

// Shadows, glows and focus rings reach beyond the bounds of a view, but drawTree() clips to them. While
// this object lives, the clip of the parent applies instead. For the outermost level of draw() only, not
// inside a clip of your own.
class Overdraw {
public:
    Overdraw(Canvas& canvas, RectF area);
    ~Overdraw() { if (active_) canvas_.pushClip(area_); }
    Overdraw(const Overdraw&) = delete;
    Overdraw& operator=(const Overdraw&) = delete;

private:
    Canvas& canvas_;
    RectF area_;
    bool active_;
};

}  // namespace bitlody::ui
