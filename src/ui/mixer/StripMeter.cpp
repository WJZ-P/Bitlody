#include "ui/mixer/StripMeter.h"

#include "ui/Overlay.h"
#include "ui/controls/Value.h"
#include "ui/mixer/Levels.h"
#include "ui/mixer/StripControls.h"

#include <algorithm>
#include <cmath>

namespace bitlody::ui::mixer {

namespace fonts = gfx::fonts;

namespace {

constexpr float kFloorDb = -80.0f;               // below, the meter is dark: noise of effects that nobody hears
constexpr double kHold = 1.5;                    // seconds
constexpr float kHoldFall = 40.0f;               // dB per second
constexpr float kClipLight = 4.0f;
constexpr float kPeakPart = 0.40f;               // brightness of the lights between average and peak
constexpr float kBelow = 2.0f;                   // the bars begin a little below the scale, where the groove of the fader ends

float place(float db) noexcept { return db <= kFloorDb ? 0.0f : placeOfDb(std::min(static_cast<double>(db), kMeterTopDb)); }

}  // namespace

void PeakMemory::note(const MeterReading& now) noexcept {
    const float gain = std::max(now.peakL, now.peakR);
    if (!std::isfinite(gain) || gain <= 0.0f) return;
    const float db = decibels(gain);
    if (db > kFloorDb) highest = std::max(highest, static_cast<double>(db));
    clipped = clipped || gain >= 1.0f;
}

StripMeter::StripMeter(UiContext& context, PeakMemory& memory) : Control(context), memory_(memory), wasClipped_(memory.clipped) {
    focusable = false;
    for (auto& ch : channels_) ch.hold = static_cast<float>(kSilenceDb);
}

float StripMeter::yOf(double db) const noexcept { return Fader::kHandleHeight / 2.0f + std::max(1.0f, area().h - Fader::kHandleHeight) * (1.0f - placeOfDb(db)); }

void StripMeter::reset() {
    memory_.reset();
    flash_.finish();
    for (auto& ch : channels_) ch.hold = static_cast<float>(kSilenceDb);
    requestFrame();
}

void StripMeter::tick(double dt) {
    Control::tick(dt);
    if (flash_.step(dt)) requestFrame();
    const MeterReading now = source ? source() : MeterReading{};
    const std::array<float, 2> peaks{now.peakL, now.peakR}, averages{now.rmsL, now.rmsR};
    bool moving = false;
    for (std::size_t i = 0; i < channels_.size(); ++i) {
        Channel& ch = channels_[i];
        const float db = decibels(std::isfinite(peaks[i]) ? peaks[i] : 0.0f);
        const float peak = place(db), average = std::min(peak, place(decibels(std::isfinite(averages[i]) ? averages[i] : 0.0f)));
        // Frames go on while there is sound, also while it happens to stand still.
        moving = moving || peak > 0.0f || peak != ch.peak || average != ch.average;
        ch.peak = peak;
        ch.average = average;
        if (db > kFloorDb && db >= ch.hold) {
            ch.hold = db;
            ch.wait = kHold;
        } else if (ch.hold > kFloorDb) {
            moving = true;
            if (ch.wait > 0.0) ch.wait -= dt;
            else ch.hold -= kHoldFall * static_cast<float>(std::min(dt, 0.1));
        }
    }
    memory_.note(now);
    if (memory_.clipped != wasClipped_) {
        wasClipped_ = memory_.clipped;
        if (wasClipped_) flash_.restart();
        requestFrame();
    }
    if (memory_.highest != textOf_) {
        textOf_ = memory_.highest;
        std::string text = textOf_ <= kSilenceDb ? std::string() : levelText(textOf_, false);
        if (text != peakText_) {
            peakText_ = std::move(text);
            requestFrame();
        }
    }
    if (moving) requestFrame();
}

void StripMeter::mouseDown(const juce::MouseEvent& e) {
    if (!acceptPress(e)) return;
    if (e.mods.isCommandDown()) fire(onResetAll);
    else reset();
}

std::string StripMeter::hintText() {
    std::string text = (owner ? owner() + "  " : std::string()) + ui.tr("peak ", "峰值 ") + levelText(memory_.highest, true) + ui.tr(" · Click clears · ", " · 点击清零 · ") + shortcutText("ctrl") + ui.tr("+click clears all", "+点击全部清零");
    if (!memory_.clipped) return text;
    return text + (isOutput ? ui.tr(" · Too loud: the output clips. Lower the master or use a limiter", " · 过载：输出已削波，请调低主输出或加限制器")
                            : ui.tr(" · Above 0 dB. That is harmless inside the mixer, only the master output clips", " · 超过 0 dB。混音台内部不会失真，只有主输出会削波"));
}

void StripMeter::drawChannel(Canvas& c, const Channel& ch, float x) const {
    const Theme& t = theme();
    // Lights and gaps are whole physical pixels, or some would look thicker than others.
    const float scale = c.scale(), step = std::max(3.0f, std::round(3.5f * scale)) / scale, gap = std::max(1.0f, std::round(scale)) / scale;
    const float top = yOf(kMeterTopDb), zero = yOf(kSilenceDb), whole = zero - yOf(kTopDb), base = zero + kBelow;
    const int n = std::max(1, static_cast<int>((base - top + gap) / step));
    const float mid = placeOfDb(-6.0), high = placeOfDb(0.0), each = step / whole, held = place(ch.hold);
    for (int i = 0; i < n; ++i) {
        const float from = static_cast<float>(i) * each - kBelow / whole, at = from + each * 0.5f;
        const Color on = at > high ? t.meterHigh : at > mid ? t.meterMid : t.meterLow;
        // The last light is as bright as it is reached: the bar moves smoothly although it is made of steps.
        const auto reached = [&](float level) { return level > 0.0f ? std::clamp((level - from) / each, 0.0f, 1.0f) : 0.0f; };
        const bool line = held > 0.0f && held > from && held <= from + each;
        const float lit = line ? 1.0f : std::max(reached(ch.average), reached(ch.peak) * kPeakPart);
        c.box({x, base - static_cast<float>(i) * step - (step - gap), barWidth, step - gap}, lit > 0.0f ? t.meterOff.mix(on, lit) : t.meterOff, 0.8f);
    }
}

void StripMeter::draw(Canvas& c) {
    const Theme& t = theme();
    const gfx::ScopedAlpha dim(c, fade());
    drawChannel(c, channels_[0], barsX);
    drawChannel(c, channels_[1], barsX + barWidth + barGap);

    const RectF light{barsX, yOf(kMeterTopDb) - 3.0f - kClipLight, barWidth * 2.0f + barGap, kClipLight};
    // On, off, on, off, and then it stays.
    const bool on = memory_.clipped && (flash_.done() || static_cast<int>(flash_.linear() * 4.0f) % 2 == 0);
    if (on) c.glow(light, 2.0f, 6.0f, t.meterHigh.withAlpha(0.7f * t.glow));
    c.box(light, on ? t.meterHigh : t.meterOff.mix(t.raisedHover, 0.8f * hover()), 2.0f);
    if (!showsPeak || peakText_.empty()) return;
    c.text(fonts::tiny, light.cx(), light.y - 3.5f, peakText_, memory_.highest >= 0.0 ? t.meterHigh : t.textFaint.mix(t.text, 0.6f * hover()), Align::center);
}

}  // namespace bitlody::ui::mixer
