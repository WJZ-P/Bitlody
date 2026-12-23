#include "ui/mixer/StripControls.h"

#include "ui/controls/Paint.h"

#include <algorithm>
#include <cmath>

namespace bitlody::ui::mixer {

namespace {

constexpr float kRest = 1.5f;                    // units on both sides of 0 dB and of the centre
constexpr float kFine = 0.1f;

// Two decimals are finer than anybody can hear, and keep the numbers in files and answers to AIs short.
double tidyLevel(double db) noexcept { return std::round(db * 100.0) / 100.0; }

}  // namespace

juce::MouseEvent withMods(const juce::MouseEvent& e, juce::ModifierKeys mods) {
    return juce::MouseEvent(e.source, e.position, mods, e.pressure, e.orientation, e.rotation, e.tiltX, e.tiltY, e.eventComponent, e.originalComponent, e.eventTime, e.mouseDownPosition, e.mouseDownTime, e.getNumberOfClicks(), e.mouseWasDraggedSinceMouseDown());
}

std::string modifierText(const char* modifier) {
    // How a whole combination is written, "Ctrl+X" or "⌘X", without its last key.
    std::string text = shortcutText(std::string(modifier) + "+x");
    text.pop_back();
    if (!text.empty() && text.back() == '+') text.pop_back();
    return text;
}

std::string cutTo(gfx::TextEngine& text, std::string name, float width) {
    while (!name.empty() && text.measure(gfx::fonts::tiny, name) > width) {
        while ((static_cast<unsigned char>(name.back()) & 0xC0u) == 0x80u && name.size() > 1) name.pop_back();       // the last character may have several bytes
        name.pop_back();
        while (!name.empty() && name.back() == ' ') name.pop_back();
    }
    return name;
}

// ------------------------------------------------------------------------------------------ fader
StripFader::StripFader(UiContext& context) : StripValue<Fader>(context, *mixerParam("volume")) {
    format = [](double db) { return levelText(db, true); };
    parse = [this](const std::string& text) { return parseLevel(text, value()); };
    setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
    setTip({"Volume", "音量"});
    more = {" · Double-click the number to type", " · 双击数字输入"};
}

void StripFader::anchor(const juce::MouseEvent& e) {
    grabbedAt_ = mouseY(e);
    handleAt_ = yOf(value());
    fine_ = e.mods.isShiftDown();
}

void StripFader::dragBy(const juce::MouseEvent& e, float, float dy) {
    if (e.mods.isShiftDown() != fine_) {
        // Goes on from here at the other speed, without a jump.
        anchor(e);
        grabbedAt_ -= dy;
    }
    const float way = mouseY(e) - grabbedAt_;
    const float y = fine_ ? handleAt_ + way * kFine : restingAt(handleAt_ + way, yOf(0.0), kRest);
    const float length = std::max(1.0f, area().h - kHandleHeight);
    const double place = std::clamp(1.0 - static_cast<double>(y - kHandleHeight / 2.0f) / static_cast<double>(length), 0.0, 1.0);
    apply(tidyLevel(spec().fromNormal(place)), Motion::follow);
}

// -------------------------------------------------------------------------------------------- pan
PanSlider::PanSlider(UiContext& context) : StripValue<Slider>(context, *mixerParam("pan")) {
    format = [](double pan) { return panText(pan); };
    parse = [this](const std::string& text) { return parsePan(text, value()); };
    setMouseCursor(juce::MouseCursor::LeftRightResizeCursor);
    setTip({"Pan", "声像"});
}

float PanSlider::xOf(double pan) const noexcept {
    const float start = gripRadius + 1.0f, length = std::max(1.0f, area().w - 2.0f * start);
    return start + length * static_cast<float>(spec().toNormal(pan));
}

void PanSlider::anchor(const juce::MouseEvent& e) {
    grabbedAt_ = mouseX(e);
    gripAt_ = xOf(value());
    fine_ = e.mods.isShiftDown();
}

void PanSlider::dragBy(const juce::MouseEvent& e, float dx, float) {
    if (e.mods.isShiftDown() != fine_) {
        anchor(e);
        grabbedAt_ -= dx;
    }
    const float way = mouseX(e) - grabbedAt_;
    const float x = fine_ ? gripAt_ + way * kFine : restingAt(gripAt_ + way, xOf(0.0), kRest);
    const float start = xOf(-1.0), length = std::max(1.0f, xOf(1.0) - start);
    apply(std::round(spec().fromNormal(std::clamp(static_cast<double>((x - start) / length), 0.0, 1.0)) * 100.0) / 100.0, Motion::follow);
}

// ------------------------------------------------------------------------------------------- send
SendKnob::SendKnob(UiContext& context) : StripValue<Knob>(context, *mixerParam("send:")) {
    format = [this](double db) { return levelText(db, !drawing_); };         // there is no room for the unit below the knob
    parse = [this](const std::string& text) { return parseLevel(text, value()); };
    setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
    more = {" · Right-click: before or after the fader", " · 右键设推子前后"};
}

void SendKnob::setState(bool on, bool preFader) {
    if (on_ == on && preFader_ == preFader) return;
    on_ = on;
    preFader_ = preFader;
    requestFrame();
}

void SendKnob::tick(double dt) {
    StripValue<Knob>::tick(dt);
    lit_.set(on_ ? 1.0f : 0.0f);
    animate(lit_, dt);
}

void SendKnob::draw(Canvas& c) {
    {
        const gfx::ScopedAlpha dim(c, 0.5f + 0.5f * std::clamp(std::max(lit_.value(), hover()), 0.0f, 1.0f));
        drawing_ = true;
        Knob::draw(c);
        drawing_ = false;
    }
    if (!preFader_) return;
    // Taken before the fader: a dot in the gap of the ring.
    const float r = radius, y = (showsLabel ? std::max(r + 0.5f, (area().h - 14.0f) / 2.0f) : area().cy()) + r - 1.0f;
    c.circle(area().cx(), y, 1.7f, tint.in(theme()).mix(theme().textFaint, 1.0f - lit_));
}

// ------------------------------------------------------------------------------------------ level
LevelField::LevelField(UiContext& context) : StripValue<NumberField>(context, *mixerParam("volume")) {
    font = gfx::fonts::tiny;
    ink = &Theme::textDim;
    bare = true;
    setCompact(false);
    parse = [this](const std::string& text) { return parseLevel(text, value()); };
    setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
    setTip({"Volume. Double click to type a level", "音量，双击可输入数值"});
}

void LevelField::setCompact(bool compact) {
    format = [compact](double db) { return levelText(db, !compact); };
    requestFrame();
}

// Simpler than that of its base, which cuts the text into parts with every frame. That is fine for one tempo field,
// but here are as many as there are strips.
void LevelField::draw(Canvas& c) {
    if (isTyping()) return;
    const Theme& t = theme();
    const gfx::ScopedAlpha dim(c, fade());
    const RectF r = area();
    const float radius = paint::radius(t, r.h);
    drawLearning(c, r, radius);
    drawRipple(c, r, radius, t.text.fade(0.5f));
    drawFocus(c, r, radius);
    const std::string text = valueText();        // short enough to need no memory
    const float width = c.measure(font, text), base = r.cy() + gfx::TextEngine::capHeight(font) / 2.0f;
    c.text(font, r.cx(), base, text, ink.in(t).mix(t.accent, std::max(flash(), isHeld() ? 0.55f : 0.0f)), Align::center);
    if (hover() > 0.02f) c.box({r.cx() - width / 2.0f, base + 2.5f, width, 1.5f}, t.accent.fade(0.8f * hover()), 0.75f);      // it can be changed
}

std::string LevelField::hintText() {
    return (owner ? owner() + " " : std::string()) + ui.tr(spec().name, spec().nameZh) + "  " + levelText(value(), true) + ui.tr(" · Drag · Double-click to type, also -inf or +=2", " · 拖动 · 双击输入数值，也可以写 -inf 或 +=2");
}

}  // namespace bitlody::ui::mixer
