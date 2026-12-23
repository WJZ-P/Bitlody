#pragma once
// A box around any view that the caller made: a colour picker, the settings of a device, a list of presets.
// Closes on Esc and on a click outside; Tab goes round inside, and all other keys mean what they always do.
// While something is dragged out of it, it steps aside, and it closes when that has found its place.
#include "ui/overlay/Floater.h"

#include <memory>

namespace bitlody::ui {

class PopupFloater final : public Floater {
public:
    PopupFloater(OverlayView& host, UiContext& context, std::unique_ptr<View> content, RectF anchor);   // window coordinates
    ~PopupFloater() override;

    void opened() override;
    void windowResized() override;
    void closing() override;
    void draggedOut(bool away) override;
    bool hitTest(int x, int y) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override {}
    bool keyPressed(const juce::KeyPress& key) override;
    void childBoundsChanged(juce::Component* child) override;
    void draw(Canvas& c) override;
    void drawOver(Canvas& c) override;
    void tick(double dt) override;

private:
    void place();
    std::unique_ptr<View> content_;
    RectF anchor_;
    float ownerX_ = 0, ownerY_ = 0;                         // where the owner was when `anchor_` was taken
    Placed placed_;
    bool placing_ = false, away_ = false, clipped_ = false;
};

}  // namespace bitlody::ui
