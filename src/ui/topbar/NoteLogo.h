#pragma once
// The Bitlody note in the corner of the window. Indicates playback, recording and AI activity.
// Clicking it calls the assistant.
#include "ui/controls/Control.h"
#include "ui/overlay/BrandMark.h"
#include "ui/topbar/SongState.h"

#include <functional>
#include <string>

namespace bitlody::ui::topbar {

class NoteLogo final : public Control, private juce::Timer {
public:
    NoteLogo(UiContext& context, SongState& state);

    std::function<void()> onClick;
    void wakeUp();                                           // the user has done something
    BrandAnimation::Mood mood() const noexcept { return logo_.mood(); }

    static constexpr double kSleepsAfter = 240.0, kPleasedFor = 3.5;       // seconds

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    bool keyPressed(const juce::KeyPress& key) override;

    static float fit(float scale, float room) noexcept;       // size in UI units, snapped to physical pixels

protected:
    std::string describe() const override;

private:
    void timerCallback() override;
    BrandAnimation::Mood moodNow() const;
    SongState& state_;
    BrandAnimation logo_;
    double lastDone_ = 0.0, pleasedUntil_ = 0.0;             // times of UiContext::now
    bool worked_ = false;                                    // an AI was busy in the last frame
    bool held_ = false;
    Spring hop_{0.0f, 0.3f, 0.45f};
};

// An AI that is working right now, or null.
const Activity* workingAi(UiContext& ui);

}  // namespace bitlody::ui::topbar
