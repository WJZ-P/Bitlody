#pragma once
// The Bitlody cat, the only pixel art of the interface. It shows what the assistant is doing. Every mood has
// a short animation; between its pictures the cat sleeps on a timer, so that it costs a few frames per second
// at most and none at all when the user prefers less motion.
//
//     auto cat = std::make_unique<Mascot>(ui);          // 16 or 24 units, times `zoom`
//     cat->setMood(Mascot::Mood::working);
#include "ui/View.h"

namespace bitlody::ui {

// Which picture is on show, and for how long. Used by Mascot and by the cursor of the AI.
class CatAnimation {
public:
    enum class Mood { idle, listening, working, happy, sleeping };

    void setMood(Mood mood) noexcept;
    Mood mood() const noexcept { return mood_; }
    // Advances to `now` (seconds). Returns the time until the next picture, negative when this one stays.
    double step(double now, bool still) noexcept;
    void draw(Canvas& c, float x, float y, int size, float zoom) const;       // size 16 or 24; (x, y): top left corner

private:
    Mood mood_ = Mood::idle;
    int step_ = 0;
    double until_ = -1.0;               // when the next picture is due; negative: start over
};

class Mascot final : public View, private juce::Timer {
public:
    using Mood = CatAnimation::Mood;
    explicit Mascot(UiContext& context, int size = 24);

    void setMood(Mood mood);
    Mood mood() const noexcept { return cat_.mood(); }
    float zoom = 1.0f;                  // whole numbers keep the pixels even

    void draw(Canvas& c) override;
    void tick(double dt) override;

private:
    void timerCallback() override;
    CatAnimation cat_;
    const int size_;
};

}  // namespace bitlody::ui
