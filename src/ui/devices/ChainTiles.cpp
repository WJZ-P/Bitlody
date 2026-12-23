#include "ui/devices/ChainTiles.h"

#include "engine/Engine.h"
#include "ui/Overlay.h"
#include "ui/controls/Paint.h"
#include "ui/devices/DeviceActions.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>

namespace bitlody::ui {

namespace fonts = gfx::fonts;

namespace {

// The face of a tile at the end of the chain.
void tile(Canvas& c, const Theme& t, RectF r) {
    c.shadow({r.x + 1.0f, r.y + 2.0f, r.w - 2.0f, r.h - 1.0f}, t.panelRadius, 6.0f, t.shadow.fade(0.45f));
    gfx::BoxStyle face;
    face.fill = t.panel;
    face.radius = t.panelRadius;
    face.highlight = t.highlight.fade(0.6f);
    c.box(r, face);
}

}  // namespace

float StackedText::draw(Canvas& c, const std::string& text, float cx, float top, float width, float bottom, Color color) {
    auto& type = c.resources().text;
    if (text != text_ || width != width_) {
        text_ = text;
        width_ = width;
        lines_ = type.wrap(fonts::small, text, width);
        for (auto& line : lines_) line = type.elide(fonts::small, line, width + 2.0f);       // a word that is too long for a line
    }
    for (const auto& line : lines_) {
        if (top + kLine > bottom) break;
        c.text(fonts::small, cx, top + 11.0f, line, color, Align::center);
        top += kLine;
    }
    return top;
}

// ------------------------------------------------------------------------------------------ source
SourceTile::SourceTile(UiContext& context) : Control(context), up_(context, "caret-up", {"Track above", "上一轨"}, Button::Look::flat), down_(context, "caret-down", {"Track below", "下一轨"}, Button::Look::flat) {
    id = "devices.track";
    up_.id = "devices.track.previous";
    down_.id = "devices.track.next";
    up_.onClick = [this] { step(-1); };
    down_.onClick = [this] { step(1); };
    addAndMakeVisible(up_);
    addAndMakeVisible(down_);
    setMouseCursor(juce::MouseCursor::PointingHandCursor);
}

void SourceTile::setTrack(TrackId track) {
    if (track_ == track) return;
    track_ = track;
    notes_ = ui.engine().noteCounter(track_);
    requestFrame();
}

std::string SourceTile::describe() const {
    const Track* t = ui.project().findTrack(track_);
    return (t != nullptr ? t->name + "  ·  " + trackKind(ui, *t) + "   ·   " : std::string()) + ui.tr("Click to choose another track", "点击选择其他轨道");
}

void SourceTile::contextMenu(float x, float y) {
    if (ui.overlay != nullptr) ui.overlay->showContextMenu(trackMenu(ui, track_), *this, x, y);
}

void SourceTile::step(int by) {
    const auto& tracks = ui.project().tracks;
    const int count = static_cast<int>(tracks.size()), now = ui.project().trackIndex(track_) < 0 ? count : ui.project().trackIndex(track_);        // the master comes last
    const int next = std::clamp(now + by, 0, count);
    if (next != now) selectTrack(ui, next == count ? ui.project().master->id : tracks[static_cast<std::size_t>(next)]->id);
}

void SourceTile::resized() {
    const int w = getWidth(), h = getHeight();
    up_.setBounds(w / 2 - 22, h - 26, 21, 20);
    down_.setBounds(w / 2 + 1, h - 26, 21, 20);
}

void SourceTile::tick(double dt) {
    Control::tick(dt);
    if (const auto now = ui.engine().noteCounter(track_); now != notes_) {
        notes_ = now;
        note_.trigger();
    }
    animate(note_, dt);
}

void SourceTile::mouseDown(const juce::MouseEvent& e) {
    if (!acceptPress(e)) return;
    sink(mouseX(e), mouseY(e));
    if (ui.overlay == nullptr) return;
    std::vector<MenuItem> items;
    UiContext* context = &ui;
    const auto add = [&](const Track& t) {
        MenuItem m = item(t.name, {}, [context, id = t.id] { selectTrack(*context, id); });
        m.swatch = theme().track(t.color).base;
        m.checked = t.id == track_;
        items.push_back(std::move(m));
    };
    for (const auto& t : ui.project().tracks) add(*t);
    items.push_back(MenuItem::line());
    add(*ui.project().master);
    ui.overlay->showMenu(std::move(items), *this, area());
}

void SourceTile::mouseUp(const juce::MouseEvent& e) {
    rise();
    Control::mouseUp(e);
}

void SourceTile::draw(Canvas& c) {
    const Track* track = ui.project().findTrack(track_);
    if (track == nullptr) return;
    const Theme& t = theme();
    const Overdraw room(c, area());
    const RectF r = area();
    const Color color = track->type == TrackType::master ? t.textDim : t.track(track->color).base;
    tile(c, t, r);
    if (hover() > 0.01f) c.box(r, t.raised.withAlpha(0.35f * hover()), t.panelRadius);
    gfx::BoxStyle strip;
    strip.fill = color;
    strip.radius = t.panelRadius;
    strip.corners = gfx::topCorners;
    c.box({r.x, r.y, r.w, 5.0f}, strip);
    if (note_.value() > 0.01f) c.glow({r.cx() - 8.0f, 20.0f, 16.0f, 16.0f}, 8.0f, 12.0f, color.withAlpha(0.7f * note_.value() * t.glow));
    c.iconIn(trackIcon(*track), {0.0f, 14.0f, r.w, 28.0f}, 22.0f, color.lighter(0.25f * note_.value()));
    name_.draw(c, track->name, r.cx(), 46.0f, r.w - 8.0f, std::min(r.h - 30.0f, 46.0f + 4.0f * StackedText::kLine), t.text);
    drawRipple(c, r, t.panelRadius, t.text);
}

// -------------------------------------------------------------------------------------------- link
ChainLink::ChainLink(UiContext& context) : Control(context) {
    setMouseCursor(juce::MouseCursor::PointingHandCursor);
    setTip({"Add a device here", "在这里添加设备"});
}

void ChainLink::connect(TrackId track, DeviceId from, Signal signal) {
    if (track_ != track) notes_ = ui.engine().noteCounter(track);
    if (from_ != from) left_ = right_ = 0.0f;
    track_ = track;
    from_ = from;
    signal_ = signal;
}

void ChainLink::tick(double dt) {
    Control::tick(dt);
    if (signal_ == Signal::notes) {
        if (const auto now = ui.engine().noteCounter(track_); now != notes_) {
            notes_ = now;
            note_.trigger();
        }
        animate(note_, dt);
        return;
    }
    const auto v = from_ ? ui.engine().visuals(from_) : nullptr;
    const float fall = static_cast<float>(dt) * 1.3f;
    const auto take = [&](float& level, float peak) { level = std::max(LedMeter::place(peak), std::max(0.0f, level - fall)); };
    take(left_, v != nullptr ? v->peakL.load(std::memory_order_relaxed) : 0.0f);
    take(right_, v != nullptr ? v->peakR.load(std::memory_order_relaxed) : 0.0f);
    if (left_ > 0.0f || right_ > 0.0f) requestFrame();
}

void ChainLink::mouseDown(const juce::MouseEvent& e) {
    if (!acceptPress(e)) return;
    sink(area().cx(), area().cy());
    fire(onAdd);
}

void ChainLink::mouseUp(const juce::MouseEvent& e) {
    rise();
    Control::mouseUp(e);
}

void ChainLink::draw(Canvas& c) {
    const Theme& t = theme();
    const float x = area().cx(), y = area().cy(), h = hover();
    const Overdraw room(c, area());
    constexpr int kLights = 14;
    constexpr float kPitch = 6.0f;
    const float top = y - kPitch * kLights / 2.0f, away = 0.85f * h;
    if (signal_ == Signal::notes) {
        // Notes: a row of dots like a pattern, lit when one passes.
        for (int i = 0; i < 5; ++i) {
            const float at = y + (static_cast<float>(i) - 2.0f) * 8.0f, lit = note_.value() * (1.0f - 0.18f * std::abs(static_cast<float>(i) - 2.0f));
            if (lit > 0.02f) c.glow({x - 2.0f, at - 2.0f, 4.0f, 4.0f}, 2.0f, 6.0f, t.accent.withAlpha(0.6f * lit * (1.0f - away) * t.glow));
            c.box({x - 2.0f, at - 2.0f, 4.0f, 4.0f}, t.meterOff.mix(t.accent, lit).fade(1.0f - away), 1.0f);
        }
    } else {
        for (int side = 0; side < 2; ++side) {
            const float level = side == 0 ? left_ : right_, lx = x + (side == 0 ? -4.5f : 1.0f);
            for (int i = 0; i < kLights; ++i) {
                const float place = static_cast<float>(i) / kLights;
                const Color on = place > 0.93f ? t.meterHigh : place > 0.78f ? t.meterMid : t.meterLow;
                c.box({lx, top + kPitch * static_cast<float>(kLights - 1 - i), 3.5f, 4.0f}, (level > place + 0.004f ? on : t.meterOff).fade(1.0f - away), 1.0f);
            }
        }
    }
    if (h < 0.01f) return;
    const gfx::ScopedAlpha fade(c, h);
    paint::raisedDisc(c, t, x, y, 9.5f, t.accent, 0.6f * h, h, press());
    c.iconIn("plus", {x - 8.0f, y - 8.0f, 16.0f, 16.0f}, 11.0f, paint::onFill(t, t.accent));
}

// --------------------------------------------------------------------------------------------- add
AddTile::AddTile(UiContext& context, std::string icon, Caption title, Caption text) : Control(context), icon_(std::move(icon)), title_(std::move(title)), text_(std::move(text)) {
    setTip(title_);
    setMouseCursor(juce::MouseCursor::PointingHandCursor);
}

void AddTile::setInviting(bool inviting) {
    const float now = inviting ? 1.0f : 0.0f;
    if (inviting_.target() == now) return;                  // asked with every frame
    inviting_.set(now);
    requestFrame();
}

void AddTile::tick(double dt) {
    Control::tick(dt);
    animate(inviting_, dt);
}

void AddTile::mouseDown(const juce::MouseEvent& e) {
    if (!acceptPress(e)) return;
    sink(mouseX(e), mouseY(e));
    fire(onAdd);
}

void AddTile::mouseUp(const juce::MouseEvent& e) {
    rise();
    Control::mouseUp(e);
}

void AddTile::draw(Canvas& c) {
    const Theme& t = theme();
    const RectF r = area();
    const Overdraw room(c, r);
    const float h = std::max(hover(), inviting_.value());
    if (inviting_ > 0.01f) c.glow(r, t.panelRadius, 10.0f, t.accent.withAlpha(0.3f * inviting_ * t.glow));
    c.box(r, t.panel.withAlpha(0.35f + 0.4f * h), t.panelRadius);
    c.outline(r, t.textFaint.mix(t.accent, h).withAlpha(0.35f + 0.5f * h), t.panelRadius, 1.0f + 0.5f * inviting_);
    drawRipple(c, r, t.panelRadius, t.text);
    const float disc = 12.0f + 1.5f * h - press();
    if (!large_) {
        paint::raisedDisc(c, t, r.cx(), r.cy(), disc, t.raised.mix(t.accent, h), 0.4f * h, h, press());
        c.iconIn("plus", {r.cx() - 10.0f, r.cy() - 10.0f, 20.0f, 20.0f}, 13.0f, t.textDim.mix(paint::onFill(t, t.accent), h));
        return;
    }
    const float middle = r.cy() - 26.0f;
    c.iconIn(icon_, {r.cx() - 18.0f, middle - 18.0f, 36.0f, 36.0f}, 30.0f, t.textFaint.mix(t.accent, h));
    paint::raisedDisc(c, t, r.cx() + 15.0f, middle + 13.0f, 8.0f, t.raised.mix(t.accent, h), 0.3f * h, h, press());
    c.iconIn("plus", {r.cx() + 7.0f, middle + 5.0f, 16.0f, 16.0f}, 10.0f, t.text.mix(paint::onFill(t, t.accent), h));
    c.textIn(fonts::strong, {r.x + 6.0f, middle + 28.0f, r.w - 12.0f, 18.0f}, title_.in(ui), t.textDim.mix(t.text, h), Align::center);
    words_.draw(c, text_.in(ui), r.cx(), middle + 48.0f, r.w - 20.0f, r.h - 2.0f, t.textFaint);
}

// ------------------------------------------------------------------------------------------ output
OutputTile::OutputTile(UiContext& context) : Control(context), meter_(context) {
    id = "devices.output";
    meter_.showsClip = true;
    meter_.source = [this] {
        const auto m = ui.engine().meter(track_);
        return LedMeter::Levels{m.peakL, m.peakR};
    };
    meter_.id = "devices.output.meter";
    addAndMakeVisible(meter_);
}

void OutputTile::resized() { meter_.setBounds(getWidth() / 2 - 9, 28, 18, std::max(10, getHeight() - 54)); }

void OutputTile::draw(Canvas& c) {
    const Theme& t = theme();
    const Overdraw room(c, area());
    const RectF r = area();
    tile(c, t, r);
    c.textIn(fonts::small, {0.0f, 6.0f, r.w, 16.0f}, ui.tr("Out", "输出"), t.textDim, Align::center);
    const auto m = ui.engine().meter(track_);
    const float peak = std::max(m.peakL, m.peakR), db = peak > 1.0e-4f ? 20.0f * std::log10(peak) : -100.0f;
    c.textIn(fonts::tiny, {0.0f, r.h - 22.0f, r.w, 14.0f}, db < -60.0f ? std::string("-∞") : juce::String(db, 1).toStdString(), t.textDim, Align::center);
}

// ------------------------------------------------------------------------------------------- ghost
GhostTile::GhostTile(UiContext& context, Device device) : Control(context), device_(std::move(device)), chinese_(!context.chinese) {
    id = "device." + device_.id.str() + ".proposed";
    there_.set(1.0f);
    if (ui.reducedMotion) there_.snap(1.0f);
}

void GhostTile::follow(const Device& device) {
    device_ = device;
    readValues();
    requestFrame();
}

void GhostTile::vanish() {
    leaving_ = true;
    there_.set(0.0f);
    if (ui.reducedMotion) there_.snap(0.0f);
    setInterceptsMouseClicks(false, false);
    requestFrame();
}

void GhostTile::readValues() {
    values_.clear();
    const auto* spec = findDeviceSpec(device_.type);
    if (spec == nullptr) return;
    for (const auto& s : spec->params) {
        const auto it = device_.params.find(s.id);
        if (it == device_.params.end() || std::abs(s.toNormal(s.clamp(it->second)) - s.toNormal(s.def)) < 1.0e-5) continue;
        values_.emplace_back(ui.tr(s.name, s.nameZh), s.format(s.clamp(it->second), ui.chinese));
    }
}

void GhostTile::tick(double dt) {
    Control::tick(dt);
    if (chinese_ != ui.chinese) {
        chinese_ = ui.chinese;
        readValues();
    }
    if (there_.step(dt)) requestFrame();
}

void GhostTile::draw(Canvas& c) {
    const Theme& t = theme();
    const Overdraw room(c, area());
    const RectF r = area();
    const float there = std::clamp(there_.value(), 0.0f, 1.0f);
    c.setDissolve(1.0f - there);
    c.glow(r, t.panelRadius, 10.0f, t.ai.withAlpha(0.25f * t.glow));
    c.box(r, t.aiSoft.withAlpha(0.55f), t.panelRadius);
    c.outline(r, t.ai.withAlpha(0.9f), t.panelRadius, 1.5f);
    c.iconIn(deviceIcon(device_), {6.0f, 0.0f, 22.0f, 30.0f}, 15.0f, t.ai);
    c.textIn(fonts::strong, {30.0f, 0.0f, r.w - 38.0f, 30.0f}, devices::nameFor(ui, device_), t.text);
    c.textIn(fonts::small, {10.0f, 28.0f, r.w - 20.0f, 16.0f}, ui.tr("The AI proposes to add this", "AI 建议添加"), t.ai);
    float y = 54.0f;
    std::size_t shown = 0;
    for (const auto& [name, text] : values_) {
        if (y > r.h - 34.0f) break;
        c.textIn(fonts::small, {10.0f, y, r.w * 0.55f - 10.0f, 16.0f}, name, t.textDim);
        c.textIn(fonts::small, {r.w * 0.5f, y, r.w * 0.5f - 10.0f, 16.0f}, text, t.text, Align::right);
        y += 17.0f;
        ++shown;
    }
    if (shown < values_.size()) c.textIn(fonts::small, {10.0f, y, r.w - 20.0f, 16.0f}, "+ " + std::to_string(values_.size() - shown), t.textFaint);
    c.setDissolve(0.0f);
}

}  // namespace bitlody::ui
