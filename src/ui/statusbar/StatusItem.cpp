#include "ui/statusbar/StatusItem.h"

#include "ui/controls/Paint.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bitlody::ui::statusbar {

namespace fonts = gfx::fonts;

namespace {

constexpr float kPadding = 7.0f, kPicture = 11.0f, kGap = 5.0f, kLight = 2.75f;

}  // namespace

StatusItem::StatusItem(UiContext& context, std::string name) : Control(context) { id = std::move(name); }

void StatusItem::setLook(Look look) {
    if (look == look_) return;
    if (look.text != look_.text && !look_.text.empty()) change_.restart();
    look_ = std::move(look);
    requestFrame();
}

void StatusItem::setBusy(bool busy) {
    if (busy_ == busy) return;
    busy_ = busy;
    breath_.set(busy ? 1.0f : 0.0f);
    requestFrame();
}

void StatusItem::celebrate() {
    blink();
    sparkle(kPadding + kPicture / 2.0f, area().cy(), theme().good, 6);
}

const std::string& StatusItem::words() const noexcept {
    static const std::string none;
    return room_ == Room::full ? look_.text : room_ == Room::brief ? look_.brief : none;
}

void StatusItem::setRoom(Room room) {
    if (room_ == room) return;
    room_ = room;
    requestFrame();
}

int StatusItem::widthFor(Room room) const {
    const std::string& text = room == Room::full ? look_.text : look_.brief;
    if (room == Room::picture || text.empty()) return static_cast<int>(2.0f * kPadding + kPicture);
    return static_cast<int>(std::ceil(2.0f * kPadding + kPicture + kGap + ui.gfx.text.measure(fonts::small, text)));
}

void StatusItem::tick(double dt) {
    Control::tick(dt);
    animate(blink_, dt);
    animate(change_, dt);
    animate(breath_, dt);
    if (busy_ && !ui.reducedMotion) requestFrame();
}

void StatusItem::draw(Canvas& c) {
    const Theme& t = theme();
    const float h = std::max(hover(), 0.0f);
    const RectF face = area().inset(0.0f, 1.5f);
    if (h > 0.01f || press() > 0.01f) c.box(face, t.raised.mix(t.raisedPressed, std::clamp(press(), 0.0f, 1.0f)).withAlpha(0.75f * std::max(h, press())), paint::radius(t, face.h));
    drawRipple(c, face, paint::radius(t, face.h), t.text.fade(0.5f));

    const Color ink = look_.ink.in(t).mix(t.text, look_.mood == Look::Mood::worry ? 0.25f * h : 0.8f * h);
    const float breath = breath_ * (ui.reducedMotion ? 0.6f : 0.55f + 0.45f * static_cast<float>(std::sin(c.time * 5.0)));
    const float cx = kPadding + kPicture / 2.0f, cy = area().cy();
    if (look_.icon.empty()) {
        const float light = std::clamp(std::max({look_.light, blink_.value(), breath}), 0.0f, 1.0f);
        if (light > 0.0f) paint::led(c, t, cx, cy, kLight, look_.tint.in(t), light);
        // Straight on the window a light that is off would be nothing but a dark spot.
        if (light < 1.0f) c.circle(cx, cy, kLight - 0.25f, Color(0, 0, 0, 0), ink.fade(0.75f * (1.0f - light)), 1.0f);
    } else {
        const Color tint = look_.tint.in(t).mix(t.text, look_.mood == Look::Mood::worry ? 0.0f : 0.8f * h).mix(t.good, blink_.value());
        c.icon(look_.icon, kPadding, cy - kPicture / 2.0f, kPicture, tint);
    }
    if (const std::string& text = words(); !text.empty()) {
        const float x = kPadding + kPicture + kGap;
        c.textIn(fonts::small, {x, 0.0f, area().w - x - kPadding + 1.0f, area().h}, text, ink.fade(0.3f + 0.7f * change_.easeOut()));
    }
}

void StatusItem::mouseDown(const juce::MouseEvent& e) {
    if (!acceptPress(e)) return;
    held_ = true;
    sink(mouseX(e), mouseY(e));
}

void StatusItem::mouseUp(const juce::MouseEvent& e) {
    if (!std::exchange(held_, false)) return;
    rise();
    if (!area().contains(mouseX(e), mouseY(e))) return;
    startRipple(mouseX(e), mouseY(e));
    fire(onClick);
}

// Without a menu of its own the other mouse button does the same as the first.
void StatusItem::contextMenu(float x, float y) {
    if (onMenu) fire(onMenu, x, y);
    else fire(onClick);
}

}  // namespace bitlody::ui::statusbar
