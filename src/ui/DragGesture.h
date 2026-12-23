#pragma once
// The life of a mouse drag, the same everywhere: a press becomes a drag after 3 units, can be cancelled
// with Esc or the other mouse button, and modifiers released in the last 80 ms before letting go still count.
//
//   mouseDown:  drag_.begin(e);
//   mouseDrag:  if (!drag_.update(e)) return;   // still a click
//               move(drag_.dx(), drag_.dy(), drag_.mods());
//   mouseUp:    if (drag_.finish(e)) commit(); else click();
#include <juce_gui_basics/juce_gui_basics.h>

#include <cmath>

namespace bitlody::ui {

class DragGesture {
public:
    static constexpr float kThreshold = 3.0f;

    void begin(const juce::MouseEvent& e) noexcept {
        startX_ = x_ = e.position.x;
        startY_ = y_ = e.position.y;
        mods_ = settled_ = e.mods;
        state_ = State::pressed;
    }
    // For views that move or scroll during the drag: shifts the origin along with the content.
    void shiftOrigin(float dx, float dy) noexcept { startX_ += dx; startY_ += dy; }

    // Returns true once (and as long as) this is a drag.
    bool update(const juce::MouseEvent& e) noexcept {
        if (state_ == State::idle) return false;
        x_ = e.position.x;
        y_ = e.position.y;
        noteModifiers(e.mods);
        if (state_ == State::pressed && std::hypot(dx(), dy()) >= kThreshold) state_ = State::dragging;
        return state_ == State::dragging;
    }
    // Returns true when a drag ended, false for a plain click or a cancelled drag.
    bool finish(const juce::MouseEvent& e) noexcept {
        const bool dragged = update(e);
        // Fingers rarely lift at the same moment: use the modifiers from just before the release.
        if (juce::Time::getMillisecondCounter() - changedAt_ < 80) mods_ = settled_;
        state_ = State::idle;
        return dragged;
    }
    void cancel() noexcept { state_ = State::idle; }

    bool active() const noexcept { return state_ != State::idle; }
    bool dragging() const noexcept { return state_ == State::dragging; }
    float dx() const noexcept { return x_ - startX_; }
    float dy() const noexcept { return y_ - startY_; }
    float startX() const noexcept { return startX_; }
    float startY() const noexcept { return startY_; }
    float x() const noexcept { return x_; }
    float y() const noexcept { return y_; }
    juce::ModifierKeys mods() const noexcept { return mods_; }

private:
    void noteModifiers(juce::ModifierKeys now) noexcept {
        const auto time = juce::Time::getMillisecondCounter();
        if (now.withoutMouseButtons() != mods_.withoutMouseButtons()) {
            if (time - changedAt_ >= 80) settled_ = mods_;
            changedAt_ = time;
        }
        mods_ = now;
    }
    enum class State { idle, pressed, dragging } state_ = State::idle;
    float startX_ = 0, startY_ = 0, x_ = 0, y_ = 0;
    juce::ModifierKeys mods_, settled_;
    juce::uint32 changedAt_ = 0;
};

}  // namespace bitlody::ui
