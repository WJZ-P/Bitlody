#pragma once
// The same note and activity signals in the top bar, the assistant and the AI cursor.
// A timer requests just the next change; reduced motion leaves the state indicator visible.
#include "ui/View.h"

namespace bitlody::ui {

class BrandAnimation {
public:
    enum class Mood { idle, listening, playing, recording, working, happy, sleeping };

    void setMood(Mood mood) noexcept;
    Mood mood() const noexcept { return mood_; }
    double step(double now, bool still) noexcept;      // seconds to the next change, negative when still
    void draw(Canvas& c, const Theme& theme, float x, float y, float size) const;

private:
    Mood mood_ = Mood::idle;
    int phase_ = 0;
    double until_ = -1.0;
};

class BrandMark final : public View, private juce::Timer {
public:
    using Mood = BrandAnimation::Mood;
    explicit BrandMark(UiContext& context);

    void setMood(Mood mood);
    void draw(Canvas& c) override;
    void tick(double dt) override;

private:
    void timerCallback() override;
    BrandAnimation logo_;
};

}  // namespace bitlody::ui
