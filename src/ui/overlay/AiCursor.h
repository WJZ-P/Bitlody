#pragma once
// Shows where an AI is working: a small pixel cat with a name tag that glides from place to place, leaving a
// trail of little squares. It belongs to the overlay; get it with ui.overlay->aiCursor() (null when there is no
// window). It never takes the mouse and never delays anything.
//
//     if (auto* cursor = ui.overlay->aiCursor()) cursor->moveTo(clip.areaIn(root), "Claude · 写音符");
//     ...
//     cursor->idle();         // done: it waits a moment and leaves by itself
#include "ui/View.h"
#include "ui/overlay/Mascot.h"

#include <string>

namespace bitlody::ui {

class AiCursor final : public View, private juce::Timer {
public:
    explicit AiCursor(UiContext& context);

    // Goes to a place, in coordinates of the window, and works there. An empty label shows only the cat.
    void moveTo(RectF place, std::string label);
    void idle();                            // looks around for two seconds, then leaves
    void hide();                            // leaves at once
    bool isActive() const noexcept { return shown_.target() > 0.0f; }
    RectF place() const noexcept { return place_; }

    void draw(Canvas& c) override;
    void tick(double dt) override;

private:
    void timerCallback() override { stopTimer(); requestFrame(); }
    gfx::Point seat(RectF place) const;     // where the cat sits: top left corner of its picture

    RectF place_;
    std::string label_;
    float labelWidth_ = 0.0f;
    Spring x_{0.0f, 0.30f, 0.9f}, y_{0.0f, 0.30f, 0.9f}, width_{0.0f, 0.18f};
    Spring shown_{0.0f, 0.16f};
    float trailX_ = 0.0f, trailY_ = 0.0f;
    bool idle_ = false;
    double leavesAt_ = -1.0;                // while idle; -1: two seconds from the next frame on
    CatAnimation cat_;
};

}  // namespace bitlody::ui
