#include "ui/overlay/Mascot.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <string>

namespace bitlody::ui {

namespace {

struct Picture { int frame; float seconds; };
// The frames are those of the sprites cat16_<mood> and cat24_<mood> in assets/sprites/moods.sprites.
constexpr Picture kIdle[] = {{0, 2.9f}, {1, 0.12f}, {0, 3.6f}, {1, 0.11f}, {0, 0.14f}, {1, 0.11f}, {0, 1.2f}, {2, 0.35f}, {0, 0.3f}, {2, 0.35f}};
constexpr Picture kListening[] = {{0, 0.9f}, {1, 0.45f}, {0, 1.6f}, {2, 0.12f}, {0, 0.7f}, {1, 0.45f}};
constexpr Picture kWorking[] = {{0, 0.13f}, {1, 0.13f}, {0, 0.13f}, {2, 0.13f}, {0, 0.13f}, {1, 0.13f}, {0, 0.24f}, {2, 0.13f}, {0, 0.13f}, {2, 0.13f}};
constexpr Picture kHappy[] = {{0, 0.16f}, {1, 0.16f}, {0, 0.16f}, {1, 0.16f}, {0, 2.4f}};
constexpr Picture kSleeping[] = {{0, 0.9f}, {1, 0.9f}, {2, 0.9f}};

struct Show { const char* name; const Picture* pictures; int count; };
Show showOf(CatAnimation::Mood mood) noexcept {
    switch (mood) {
        case CatAnimation::Mood::listening: return {"listening", kListening, static_cast<int>(std::size(kListening))};
        case CatAnimation::Mood::working: return {"working", kWorking, static_cast<int>(std::size(kWorking))};
        case CatAnimation::Mood::happy: return {"happy", kHappy, static_cast<int>(std::size(kHappy))};
        case CatAnimation::Mood::sleeping: return {"sleeping", kSleeping, static_cast<int>(std::size(kSleeping))};
        case CatAnimation::Mood::idle: break;
    }
    return {"idle", kIdle, static_cast<int>(std::size(kIdle))};
}

}  // namespace

void CatAnimation::setMood(Mood mood) noexcept {
    if (mood == mood_) return;
    mood_ = mood;
    step_ = 0;
    until_ = -1.0;
}

double CatAnimation::step(double now, bool still) noexcept {
    const Show show = showOf(mood_);
    if (still) {
        step_ = 0;
        until_ = -1.0;
        return -1.0;
    }
    const auto length = [&] { return static_cast<double>(show.pictures[step_].seconds); };
    if (until_ < 0.0 || now - until_ > 1.0) {               // new, or not seen for a while
        until_ = now + length();
    } else {
        while (now >= until_ - 0.004) {
            step_ = (step_ + 1) % show.count;
            until_ += length();
        }
    }
    return std::max(0.0, until_ - now);
}

void CatAnimation::draw(Canvas& c, float x, float y, int size, float zoom) const {
    const Show show = showOf(mood_);
    c.sprite("cat" + std::to_string(size) + "_" + show.name, x, y, zoom, Color(255, 255, 255), show.pictures[step_].frame);
}

Mascot::Mascot(UiContext& context, int size) : View(context), size_(size <= 16 ? 16 : 24) {
    id = "mascot";
    setInterceptsMouseClicks(false, false);
    setSize(size_, size_);
}

void Mascot::setMood(Mood mood) {
    if (mood == cat_.mood()) return;
    cat_.setMood(mood);
    requestFrame();
}

void Mascot::tick(double) {
    if (const double wait = cat_.step(ui.now, ui.reducedMotion); wait < 0) stopTimer();
    else startTimer(std::max(1, static_cast<int>(std::ceil(wait * 1000.0))));
}

void Mascot::timerCallback() {
    stopTimer();
    if (isShowing()) requestFrame();                        // hidden cats wait for the next frame that somebody else needs
}

void Mascot::draw(Canvas& c) {
    const float s = static_cast<float>(size_) * zoom;
    cat_.draw(c, std::round((area().w - s) / 2), std::round((area().h - s) / 2), size_, zoom);
}

}  // namespace bitlody::ui
