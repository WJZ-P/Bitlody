#pragma once
// The Bitlody cat in the corner of the window. It shows what is going on, and a click on it calls the
// assistant: it listens while something is recorded, types while an AI works, is pleased when that worked
// out, and falls asleep when nobody has done anything for a while.
#include "ui/controls/Control.h"
#include "ui/overlay/Mascot.h"
#include "ui/topbar/SongState.h"

#include <functional>
#include <string>

namespace bitlody::ui::topbar {

class CatLogo final : public Control, private juce::Timer {
public:
    CatLogo(UiContext& context, SongState& state);

    std::function<void()> onClick;
    void wakeUp();                                           // the user has done something
    CatAnimation::Mood mood() const noexcept { return cat_.mood(); }

    static constexpr double kSleepsAfter = 240.0, kPleasedFor = 3.5;       // seconds

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    bool keyPressed(const juce::KeyPress& key) override;

    // Whole pixels at every scale of the interface: which of the two pictures (16 or 24 units), and how large.
    struct Fit { int size; float zoom; };
    static Fit fit(float scale, float room) noexcept;

protected:
    std::string describe() const override;

private:
    void timerCallback() override;
    CatAnimation::Mood moodNow() const;
    SongState& state_;
    CatAnimation cat_;
    double lastDone_ = 0.0, pleasedUntil_ = 0.0;             // times of UiContext::now
    bool worked_ = false;                                    // an AI was busy in the last frame
    bool held_ = false;
    Spring hop_{0.0f, 0.3f, 0.45f};
};

// An AI that is working right now, or null.
const Activity* workingAi(UiContext& ui);

}  // namespace bitlody::ui::topbar
