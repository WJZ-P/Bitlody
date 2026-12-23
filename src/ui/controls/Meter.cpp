#include "ui/controls/Meter.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <utility>

namespace bitlody::ui {

namespace {

constexpr float kTopDb = 6.0f, kReductionDb = 24.0f;
constexpr float kFall = 0.95f, kPeakFall = 0.7f, kPeakHold = 1.1f;       // lengths of the meter per second; seconds
constexpr float kClipLight = 4.0f;

float toDb(float gain) noexcept { return gain > 0.0f ? 20.0f * std::log10(gain) : -200.0f; }
float placeOfDb(float db) noexcept { return db < -72.0f ? 0.0f : std::min(1.0f, std::pow(10.0f, (db - kTopDb) / 80.0f)); }

}  // namespace

LedMeter::LedMeter(UiContext& context, int channels, bool vertical, Kind kind) : Control(context), channels_(std::clamp(channels, 1, 2)), vertical_(vertical), kind_(kind) {
    focusable = false;
}

float LedMeter::place(float gain) noexcept { return placeOfDb(toDb(gain)); }

RectF LedMeter::scaleArea() const noexcept {
    RectF r = area();
    if (!showsClip) return r;
    if (vertical_) r.y += kClipLight + 2.0f, r.h -= kClipLight + 2.0f;
    else r.w -= kClipLight + 2.0f;
    return r;
}

float LedMeter::yOf(float db) const noexcept {
    const RectF r = scaleArea();
    return r.bottom() - r.h * placeOfDb(db);
}

void LedMeter::setLevels(float left, float right) {
    if (incoming_[0] == left && incoming_[1] == right) return;
    incoming_ = {left, right};
    requestFrame();
}

void LedMeter::resetClip() {
    if (!std::exchange(clipped_, false)) return;
    requestFrame();
}

void LedMeter::take(Channel& ch, float gain) noexcept {
    if (!std::isfinite(gain)) gain = 0.0f;
    const float at = kind_ == Kind::level ? place(gain) : std::clamp(-toDb(gain) / kReductionDb, 0.0f, 1.0f);
    ch.level = std::max(ch.level, at);
    if (at >= ch.peak && at > 0.0f) {
        ch.peak = at;
        ch.hold = kPeakHold;
    }
    if (kind_ == Kind::level && showsClip && gain > 1.0f) clipped_ = true;
}

void LedMeter::tick(double dt) {
    Control::tick(dt);
    if (source) {
        const Levels now = source();
        incoming_ = {now.left, now.right};
    }
    const auto t = static_cast<float>(std::min(dt, 0.1));
    for (std::size_t i = 0; i < static_cast<std::size_t>(channels_); ++i) {
        Channel& ch = state_[i];
        const float before = ch.level + ch.peak;
        ch.level = std::max(0.0f, ch.level - kFall * t);
        if (ch.hold > 0.0f) ch.hold -= t;
        else ch.peak = std::max(0.0f, ch.peak - kPeakFall * t);
        take(ch, incoming_[i]);
        if (ch.level + ch.peak > 0.0f || before > 0.0f) requestFrame();
    }
}

void LedMeter::mouseDown(const juce::MouseEvent& e) {
    if (acceptPress(e)) resetClip();
}

std::string LedMeter::describe() const {
    if (!tooltip.empty()) return tooltip;
    if (!clipped_) return {};
    return ui.tr("Clipped: it was louder than 0 dB. Click to clear", "削波：曾超过 0 dB。点击清除");
}

void LedMeter::drawChannel(Canvas& c, const Channel& ch, RectF r) const {
    const Theme& t = theme();
    // Lights and gaps are whole physical pixels, or some would look thicker than others.
    const float scale = c.scale(), step = std::max(3.0f, std::round((vertical_ ? 3.5f : 4.0f) * scale)) / scale, gap = std::max(1.0f, std::round(scale)) / scale;
    const float all = vertical_ ? r.h : r.w;
    const int n = std::max(1, static_cast<int>((all + gap) / step));
    const float level = ch.level * static_cast<float>(n), mid = placeOfDb(-6.0f), high = placeOfDb(0.0f);
    const int peak = ch.peak > 0.0f ? std::clamp(static_cast<int>(std::ceil(ch.peak * static_cast<float>(n))) - 1, 0, n - 1) : -1;
    const bool reduction = kind_ == Kind::reduction;
    for (int i = 0; i < n; ++i) {
        const float at = (static_cast<float>(i) + 0.5f) / static_cast<float>(n), from = static_cast<float>(i) * step;
        // The last light is as bright as it is reached: the bar moves smoothly although it is made of steps.
        const float lit = i == peak ? 1.0f : std::clamp(level - static_cast<float>(i), 0.0f, 1.0f);
        const Color on = reduction ? t.warn : at > high ? t.meterHigh : at > mid ? t.meterMid : t.meterLow;
        const RectF light = !vertical_ ? RectF{reduction ? r.right() - from - (step - gap) : r.x + from, r.y, step - gap, r.h} : RectF{r.x, reduction ? r.y + from : r.bottom() - from - (step - gap), r.w, step - gap};
        c.box(light, t.meterOff.mix(on, lit), std::min(0.8f, light.h / 2.0f));
    }
}

void LedMeter::draw(Canvas& c) {
    const Theme& t = theme();
    const gfx::ScopedAlpha dim(c, fade());
    const RectF r = scaleArea(), a = area();
    const float gap = channels_ == 2 ? std::max(1.0f, std::round((vertical_ ? a.w : a.h) * 0.14f)) : 0.0f, each = ((vertical_ ? r.w : r.h) - gap) / static_cast<float>(channels_);
    for (int i = 0; i < channels_; ++i) {
        const float off = static_cast<float>(i) * (each + gap);
        drawChannel(c, state_[static_cast<std::size_t>(i)], vertical_ ? RectF{r.x + off, r.y, each, r.h} : RectF{r.x, r.y + off, r.w, each});
    }
    if (!showsClip) return;
    const RectF light = vertical_ ? RectF{a.x, a.y, a.w, kClipLight} : RectF{a.right() - kClipLight, a.y, kClipLight, a.h};
    if (clipped_) c.glow(light, 1.5f, 5.0f, t.meterHigh.withAlpha(0.5f * t.glow));
    c.box(light, clipped_ ? t.meterHigh.lighter(0.1f * hover()) : t.meterOff, 1.5f);
}

}  // namespace bitlody::ui
