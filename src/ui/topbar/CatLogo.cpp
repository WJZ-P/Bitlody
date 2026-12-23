#include "ui/topbar/CatLogo.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bitlody::ui::topbar {

const Activity* workingAi(UiContext& ui) {
    const auto& items = ui.session.activity().items();
    // Commands take a moment; the few latest ones tell.
    for (std::size_t i = items.size(), seen = 0; i-- > 0 && seen < 4; ++seen)
        if (items[i].running) return &items[i];
    return nullptr;
}

CatLogo::CatLogo(UiContext& context, SongState& state) : Control(context), state_(state), lastDone_(context.now) {}

CatLogo::Fit CatLogo::fit(float scale, float room) noexcept {
    static constexpr float kWish = 32.0f;
    Fit best{16, 1.0f};
    float distance = 1.0e9f;
    for (const int size : {24, 16})
        for (int pixels = 1; pixels <= 16; ++pixels) {
            const float zoom = static_cast<float>(pixels) / std::max(0.25f, scale), units = static_cast<float>(size) * zoom;
            if (units > room || std::abs(units - kWish) >= distance) continue;
            distance = std::abs(units - kWish);
            best = {size, zoom};
        }
    return best;
}

void CatLogo::wakeUp() {
    lastDone_ = ui.now;
    if (cat_.mood() == CatAnimation::Mood::sleeping) requestFrame();
}

CatAnimation::Mood CatLogo::moodNow() const {
    using Mood = CatAnimation::Mood;
    if (state_.transport().recording || state_.transport().countIn > 0) return Mood::listening;
    if (worked_) return Mood::working;
    if (ui.now < pleasedUntil_) return Mood::happy;
    return ui.now - lastDone_ > kSleepsAfter && !state_.isRunning() ? Mood::sleeping : Mood::idle;
}

void CatLogo::tick(double dt) {
    Control::tick(dt);
    const bool works = workingAi(ui) != nullptr;
    if (std::exchange(worked_, works) && !works) {
        const Activity* const last = ui.session.activity().latest();
        if (last != nullptr && last->ok) pleasedUntil_ = ui.now + kPleasedFor;
    }
    if (works || state_.isRunning()) lastDone_ = ui.now;
    cat_.setMood(moodNow());
    animate(hop_, dt);

    // Between two pictures nobody needs a frame, so the cat sets an alarm for the next one.
    double wait = cat_.step(ui.now, ui.reducedMotion);
    if (ui.now < pleasedUntil_) wait = wait < 0.0 ? pleasedUntil_ - ui.now : std::min(wait, pleasedUntil_ - ui.now);
    if (wait < 0.0) wait = std::max(1.0, lastDone_ + kSleepsAfter - ui.now + 0.1);
    startTimer(std::clamp(static_cast<int>(std::ceil(wait * 1000.0)), 1, 60000));
}

void CatLogo::timerCallback() {
    stopTimer();
    requestFrame();
}

void CatLogo::draw(Canvas& c) {
    const Fit f = fit(c.scale(), std::min(area().w + 4.0f, area().h));
    const float s = static_cast<float>(f.size) * f.zoom, lift = 3.0f * hop_ + 1.0f * hover() - 1.0f * press();
    const Overdraw room(c, area());
    if (hover() > 0.01f) c.glow({area().cx() - 8.0f, area().cy() - 8.0f, 16.0f, 16.0f}, 8.0f, 12.0f, theme().ai.withAlpha(0.22f * theme().glow * hover()));
    cat_.draw(c, std::round((area().w - s) / 2.0f * c.scale()) / c.scale(), std::round(((area().h - s) / 2.0f - lift) * c.scale()) / c.scale(), f.size, f.zoom);
    drawFocus(c, area().inset(2.0f), 6.0f);
}

void CatLogo::mouseDown(const juce::MouseEvent& e) {
    if (!acceptPress(e)) return;
    held_ = true;
    sinkWithoutRipple();
    hop_.kick(12.0f);
    wakeUp();
    sparkle(area().cx(), area().cy() - 6.0f, theme().ai, 6);
}

void CatLogo::mouseUp(const juce::MouseEvent& e) {
    if (!std::exchange(held_, false)) return;
    rise();
    if (area().contains(mouseX(e), mouseY(e))) fire(onClick);
}

bool CatLogo::keyPressed(const juce::KeyPress& key) {
    if (!isActivation(key)) return Control::keyPressed(key);
    fire(onClick);
    return true;
}

std::string CatLogo::describe() const {
    if (const Activity* const a = workingAi(ui)) return a->client + ui.tr(" is working: ", " 正在：") + a->title;
    return ui.tr("Ask the AI about anything · It sees the song and what you have selected", "有事问 AI · 它看得到这首歌和你选中的东西");
}

}  // namespace bitlody::ui::topbar
