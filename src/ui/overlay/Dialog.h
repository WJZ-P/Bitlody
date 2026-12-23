#pragma once
// Questions that have to be answered before anything else: a box in the middle of the dimmed window with a
// title, a message or any view, and buttons. Return presses the main button, Esc the one that cancels, Tab
// goes round inside the box. An action runs after the dialog has closed; a view that the caller put into the
// dialog is still alive then, so that the action can read what was entered.
#include "ui/Overlay.h"
#include "ui/controls/Button.h"
#include "ui/overlay/Floater.h"

#include <memory>
#include <string>
#include <vector>

namespace bitlody::ui {

class DialogFloater final : public Floater {
public:
    // `content` may be null: only the message. No buttons: one that says OK.
    DialogFloater(OverlayView& host, UiContext& context, std::string title, std::string message, std::unique_ptr<View> content, std::vector<DialogButton> buttons);
    ~DialogFloater() override;

    void opened() override;
    void windowResized() override { place(); }
    void closing() override;
    bool isModal() const override { return true; }
    void press(int button);                                 // closes and runs the action
    void pressMain();                                       // what Return does

    void mouseDown(const juce::MouseEvent&) override { nudge(); }
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override {}
    bool keyPressed(const juce::KeyPress& key) override;
    void draw(Canvas& c) override;
    void tick(double dt) override;

private:
    // The box with everything in it. Fades and moves as one.
    class Box;
    int withRole(DialogButton::Role role) const;            // -1: none
    void nudge();
    void place();

    std::vector<DialogButton> buttons_;
    std::unique_ptr<Box> box_;
    Spring nudge_{0.0f, 0.22f, 0.32f};                      // shakes a little when somebody clicks beside it
};

}  // namespace bitlody::ui
