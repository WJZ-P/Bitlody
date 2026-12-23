#include "ui/controls/Button.h"

#include "ui/controls/Paint.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace bitlody::ui {

namespace fonts = gfx::fonts;

namespace {

constexpr double kFirstRepeat = 0.35, kNextRepeat = 0.07;

float clamp01(float v) noexcept { return std::clamp(v, 0.0f, 1.0f); }

// The pure white (or whatever the theme uses) of lit edges, for ripples on coloured faces.
Color shine(const Theme& t) noexcept { return t.highlight.withAlpha(1.0f); }

}  // namespace

// ----------------------------------------------------------------------------------------- button
Button::Button(UiContext& context, Caption text, std::string icon, Look l) : Control(context), look(l), text_(std::move(text)), icon_(std::move(icon)) {
    if (look == Look::primary || look == Look::danger) font = fonts::strong;
}

std::string Button::describe() const { return tooltip.empty() ? text_.in(ui) : tooltip; }

void Button::setOn(bool on) {
    if (on_ == on) return;
    on_ = on;
    requestFrame();
}

void Button::setText(Caption text) {
    if (text_ == text) return;
    text_ = std::move(text);
    requestFrame();
}

void Button::setIcon(std::string icon) {
    if (icon_ == icon) return;
    icon_ = std::move(icon);
    requestFrame();
}

float Button::autoIconSize() const noexcept {
    const float h = static_cast<float>(std::min(getHeight(), text_.empty() ? getWidth() : getHeight()));
    return text_.empty() ? std::clamp(std::round(h * 0.52f), 10.0f, 24.0f) : std::clamp(std::round(h * 0.48f), 10.0f, 18.0f);
}

int Button::idealWidth() const {
    const auto& text = text_.in(ui);
    const float icon = icon_.empty() ? 0.0f : iconSize > 0.0f ? iconSize : 14.0f;
    if (text.empty()) return static_cast<int>(icon) + 14;
    return static_cast<int>(std::ceil(ui.gfx.text.measure(font, text) + (icon > 0.0f ? icon + 6.0f : 0.0f))) + 24;
}

void Button::activate() {
    if (toggles) {
        on_ = !on_;
        requestFrame();
        if (!fire(onToggle, on_)) return;
    }
    fire(onClick);
}

void Button::click() {
    if (!isEnabled()) return;
    sink(area().cx(), area().cy());
    rise();
    activate();
}

void Button::tick(double dt) {
    Control::tick(dt);
    lit_.set(on_ ? 1.0f : 0.0f);
    animate(lit_, dt);
    if (!held_ || !repeats) return;
    requestFrame();
    untilRepeat_ -= dt;
    if (untilRepeat_ > 0.0) return;
    // Speeds up to twice the rate, so that long ways do not take forever.
    untilRepeat_ += ++repeated_ > 12 ? kNextRepeat * 0.5 : kNextRepeat;
    later([this] { if (held_ && press() > 0.5f && isEnabled()) activate(); });
}

void Button::mouseDown(const juce::MouseEvent& e) {
    if (!acceptPress(e)) return;
    clickMods = e.mods;
    held_ = true;
    untilRepeat_ = kFirstRepeat;
    repeated_ = 0;
    sink(mouseX(e), mouseY(e));
    if (fireOnPress || repeats) activate();
}

void Button::mouseDrag(const juce::MouseEvent& e) {
    if (!held_) return;
    const bool inside = area().contains(mouseX(e), mouseY(e));
    if (inside && press() < 0.5f) sinkWithoutRipple();
    else if (!inside && press() > 0.5f) rise();
}

void Button::mouseUp(const juce::MouseEvent& e) {
    if (!held_) return;
    held_ = false;
    rise();
    if (!fireOnPress && !repeats && isEnabled() && area().contains(mouseX(e), mouseY(e))) activate();
}

bool Button::keyPressed(const juce::KeyPress& key) {
    if (!isActivation(key) || !isEnabled()) return Control::keyPressed(key);
    clickMods = {};
    click();
    return true;
}

void Button::draw(Canvas& c) {
    const Theme& t = theme();
    const gfx::ScopedAlpha dim(c, fade());
    const Overdraw room(c, area());
    const RectF all = area();
    const float side = std::min(all.w, all.h);
    const RectF r = round ? RectF{all.cx() - side / 2.0f, all.cy() - side / 2.0f, side, side} : all;
    const float rad = round ? side / 2.0f : paint::radius(t, r.h), h = hover();
    const Color fill = look == Look::danger ? t.danger : tint.in(t);
    const float lit = look == Look::primary || look == Look::danger ? 1.0f : clamp01(lit_);
    RectF f = r;
    Color ink = t.text.mix(paint::onFill(t, fill), lit), iconInk;

    if (look == Look::flat) {
        const float show = std::max(lit, 0.7f * h);
        f = r.inset(1.0f * press());
        c.box(f, t.raised.mix(t.raisedHover, h * lit).withAlpha(clamp01(show)), rad);
        ink = t.textDim.mix(t.text, std::max(h, lit));
        iconInk = (iconTint ? iconTint->in(t) : ink).mix(fill, lit);
    } else {
        const Color base = paint::face(t, fill, lit, h, press());
        if (round) {
            const float drawn = paint::raisedDisc(c, t, r.cx(), r.cy(), rad, base, lit, h, press());
            f = {r.cx() - drawn, r.cy() - drawn, drawn * 2.0f, drawn * 2.0f};
        } else {
            f = paint::raised(c, t, r, base, rad, h, press());
        }
        const Color off = iconTint ? iconTint->in(t) : text_.empty() ? t.textDim.mix(t.text, h) : t.text;
        iconInk = off.mix(paint::onFill(t, fill), lit);
    }
    drawRipple(c, f, round ? f.w / 2.0f : rad, lit > 0.5f && look != Look::flat ? shine(t) : t.text);
    drawFocus(c, r, rad);
    drawContent(c, all, ink, iconInk);
}

void Button::drawContent(Canvas& c, RectF r, Color ink, Color iconInk) const {
    const auto& text = text_.in(ui);
    const float icon = icon_.empty() ? 0.0f : iconSize > 0.0f ? iconSize : autoIconSize();
    if (text.empty()) {
        if (icon > 0.0f) c.iconIn(icon_, r, icon, iconInk);
        return;
    }
    const float pad = std::min(10.0f, r.h * 0.36f), gap = icon > 0.0f ? 6.0f : 0.0f, room = std::max(0.0f, r.w - 2.0f * pad - icon - gap);
    const float w = std::min(room, c.measure(font, text)), all = icon + gap + w;
    const float x = align == Align::left ? r.x + pad : align == Align::right ? r.right() - pad - all : r.cx() - all / 2.0f;
    if (icon > 0.0f) c.icon(icon_, x, r.cy() - icon / 2.0f, icon, iconInk);
    c.textIn(font, {x + icon + gap, r.y, w + 0.5f, r.h}, text, ink);
}

// ------------------------------------------------------------------------------------ toggle pill
TogglePill::TogglePill(UiContext& context, std::string letter, Tint tint, Caption tip) : Control(context), letter_(std::move(letter)), tint_(tint) { setTip(std::move(tip)); }

void TogglePill::setOn(bool on) {
    if (on_ == on) return;
    on_ = on;
    requestFrame();
}

void TogglePill::setBlinking(bool blinking) {
    if (blinking_ == blinking) return;
    blinking_ = blinking;
    requestFrame();
}

void TogglePill::toggle() {
    on_ = !on_;
    if (on_) sparkle(area().cx(), area().cy(), tint_.in(theme()), 4);
    fire(onToggle, on_);
}

void TogglePill::tick(double dt) {
    Control::tick(dt);
    lit_.set(on_ ? 1.0f : 0.0f);
    animate(lit_, dt);
    if (on_ && blinking_ && !ui.reducedMotion) requestFrame();
}

void TogglePill::mouseDown(const juce::MouseEvent& e) {
    if (!acceptPress(e)) return;
    clickMods = e.mods;
    sink(mouseX(e), mouseY(e));
    toggle();
}

void TogglePill::mouseUp(const juce::MouseEvent&) { rise(); }

bool TogglePill::keyPressed(const juce::KeyPress& key) {
    if (!isActivation(key) || !isEnabled()) return Control::keyPressed(key);
    clickMods = {};
    sink(area().cx(), area().cy());
    rise();
    toggle();
    return true;
}

void TogglePill::draw(Canvas& c) {
    const Theme& t = theme();
    const gfx::ScopedAlpha dim(c, fade());
    const Overdraw room(c, area());
    const float h = std::min(area().h, faceHeight), lit = clamp01(lit_), g = hover();
    const RectF r{0.0f, area().cy() - h / 2.0f, area().w, h}, f = r.inset(press() * 0.9f);
    const float rad = paint::radius(t, h);
    const float breath = on_ && blinking_ && !ui.reducedMotion ? 0.78f + 0.22f * static_cast<float>(std::cos(c.time * 2.0 * std::numbers::pi)) : 1.0f;
    const Color off = t.inset.mix(t.raised, 0.75f * g), on = tint_.in(t).lighter(0.10f * g);
    c.setSnap(press() == 0.0f || press() == 1.0f);
    c.box(f, off.mix(on, lit * breath), rad);
    c.setSnap(true);
    drawRipple(c, f, rad, on_ ? shine(t) : t.text);
    drawFocus(c, r, rad);
    c.textIn(gfx::Font{gfx::Face::bold, h < 17.0f ? 9.5f : 10.0f}, r, letter_, t.textFaint.mix(t.text, 0.6f * g).mix(paint::onFill(t, on), lit), Align::center);
}

// ----------------------------------------------------------------------------------------- switch
namespace {
constexpr float kSwitchW = 34.0f, kSwitchH = 18.0f;
}

Switch::Switch(UiContext& context, Caption label) : Control(context), label_(std::move(label)) {}

std::string Switch::describe() const {
    const auto& name = tooltip.empty() ? label_.in(ui) : tooltip;
    return name.empty() ? std::string() : name + (on_ ? ui.tr(" · on", " · 已打开") : ui.tr(" · off", " · 已关闭"));
}

int Switch::idealWidth() const {
    const auto& text = label_.in(ui);
    return static_cast<int>(kSwitchW) + (text.empty() ? 0 : 9 + static_cast<int>(std::ceil(ui.gfx.text.measure(fonts::body, text))));
}

void Switch::setOn(bool on) {
    if (on_ == on) return;
    on_ = on;
    requestFrame();
}

RectF Switch::track() const { return {label_.in(ui).empty() ? std::max(0.0f, area().cx() - kSwitchW / 2.0f) : 0.0f, area().cy() - kSwitchH / 2.0f, kSwitchW, kSwitchH}; }

void Switch::toggle() {
    on_ = !on_;
    if (on_) sparkle(track().right() - 9.0f, area().cy(), tint.in(theme()));
    fire(onToggle, on_);
}

void Switch::tick(double dt) {
    Control::tick(dt);
    place_.set(on_ ? 1.0f : 0.0f);
    animate(place_, dt);
}

void Switch::mouseDown(const juce::MouseEvent& e) {
    if (!acceptPress(e)) return;
    sink(std::clamp(mouseX(e), track().x, track().right()), mouseY(e));
    toggle();
}

void Switch::mouseUp(const juce::MouseEvent&) { rise(); }

bool Switch::keyPressed(const juce::KeyPress& key) {
    if (!isActivation(key) || !isEnabled()) return Control::keyPressed(key);
    sink(track().cx(), area().cy());
    rise();
    toggle();
    return true;
}

void Switch::draw(Canvas& c) {
    const Theme& t = theme();
    const gfx::ScopedAlpha dim(c, fade());
    const Overdraw room(c, area());
    const auto& label = label_.in(ui);
    const float place = place_, on = clamp01(place), h = hover();
    const RectF r = track();
    c.box(r, t.inset.mix(t.raised, 0.75f * h).mix(tint.in(t).lighter(0.08f * h), on), kSwitchH / 2.0f);
    drawRipple(c, r, kSwitchH / 2.0f, on_ ? shine(t) : t.text);
    drawFocus(c, r, kSwitchH / 2.0f);
    paint::grip(c, t, r.x + 9.0f + (kSwitchW - 18.0f) * place, r.cy(), 7.0f - press());
    if (!label.empty()) c.textIn(fonts::body, {r.right() + 9.0f, 0.0f, area().w - r.right() - 9.0f, area().h}, label, t.textDim.mix(t.text, std::max(on, h)));
}

// -------------------------------------------------------------------------------------------- led
LedDot::LedDot(UiContext& context, Tint tint, Caption tip) : Control(context), tint_(tint) {
    focusable = false;
    setTip(std::move(tip));
}

void LedDot::setOn(bool on) {
    if (on_ == on) return;
    on_ = on;
    requestFrame();
}

void LedDot::toggle() {
    on_ = !on_;
    fire(onToggle, on_);
}

void LedDot::tick(double dt) {
    Control::tick(dt);
    lit_.set(on_ ? 1.0f : 0.0f);
    animate(lit_, dt);
    animate(flash_, dt);
}

void LedDot::mouseDown(const juce::MouseEvent& e) {
    if (!acceptPress(e) || !onToggle) return;
    sinkWithoutRipple();
    toggle();
}

void LedDot::mouseUp(const juce::MouseEvent&) { rise(); }

bool LedDot::keyPressed(const juce::KeyPress& key) {
    if (!isActivation(key) || !isEnabled() || !onToggle) return Control::keyPressed(key);
    sinkWithoutRipple();
    rise();
    toggle();
    return true;
}

void LedDot::draw(Canvas& c) {
    const Theme& t = theme();
    const gfx::ScopedAlpha dim(c, fade());
    const Overdraw room(c, area());
    const float x = area().cx(), y = area().cy(), h = onToggle || pose ? hover() : 0.0f;
    if (h > 0.01f) c.circle(x, y, radius + 3.0f, t.text.withAlpha(0.10f * h));
    paint::led(c, t, x, y, radius + 0.6f * h - 0.8f * press(), tint_.in(t), std::max(clamp01(lit_), flash_.value()));
    drawFocus(c, {x - radius, y - radius, radius * 2.0f, radius * 2.0f}, radius);
}

}  // namespace bitlody::ui
