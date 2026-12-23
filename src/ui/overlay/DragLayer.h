#pragma once
// Something on its way from one panel to another. Lies above everything while a drag is going on and draws
// the lifted item; finds the DropTarget under the pointer and tells it what is coming.
#include "ui/Overlay.h"
#include "ui/overlay/Floater.h"

#include <optional>
#include <vector>

namespace bitlody::ui {

class DragLayer final : public View {
public:
    DragLayer(OverlayView& host, UiContext& context);

    const DragItem* item() const noexcept { return active_ ? &item_ : nullptr; }
    View* source() const noexcept { return active_ ? source_.getComponent() : nullptr; }
    void start(DragItem item, View& source, std::optional<gfx::Point> pointer);
    void move(float x, float y);                    // window coordinates
    void end(bool dropped);
    // One press makes one drag: after Esc the button is still down, and the source goes on asking.
    bool canStart() const { return spent_ == nullptr || spent_ != ui.pressed; }
    void pressEnded() { spent_ = nullptr; }

    // A real mouse button: another one pressed during the drag cancels it.
    void moveWithButtons(float x, float y, juce::ModifierKeys buttons);

    bool hitTest(int, int) override { return active_; }
    void mouseEnter(const juce::MouseEvent& e) override { releasedAt(e); }
    void mouseMove(const juce::MouseEvent& e) override { releasedAt(e); }
    bool keyPressed(const juce::KeyPress& key) override;
    void draw(Canvas& c) override;
    void tick(double dt) override;

private:
    using Target = juce::Component::SafePointer<juce::Component>;
    void releasedAt(const juce::MouseEvent& e);
    void leaveAll(const std::vector<Target>& except);

    OverlayView& host_;
    DragItem item_;
    bool active_ = false, external_ = false;
    juce::Component::SafePointer<View> source_;
    juce::Component::SafePointer<juce::Component> spent_;       // the press that this drag was made of
    Target target_;                                 // accepts the item where the pointer is
    std::vector<Target> asked_;                     // everybody who was asked there: may be showing a preview, or that it cannot go there
    juce::MouseCursor sourceCursor_;
    int buttonAtStart_ = 0;
    KeyboardOwner before_;
    float pointerX_ = 0, pointerY_ = 0;
    bool placed_ = false;                           // a position is known

    // The picture of it
    Presence presence_{0.10f, 0.13f};
    Spring x_{0.0f, 0.11f, 0.82f}, y_{0.0f, 0.11f, 0.82f};       // a little behind the pointer
    Spring welcome_{0.0f, 0.12f};                   // 1 above something that takes it
    float homeX_ = 0, homeY_ = 0;                   // where it came from, for the way back
    bool returning_ = false;
};

}  // namespace bitlody::ui
