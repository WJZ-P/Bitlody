#include "ui/mixer/DeviceSlots.h"

#include "ui/Overlay.h"
#include "ui/Particles.h"
#include "ui/controls/Paint.h"
#include "ui/mixer/StripControls.h"
#include "ui/song/DevicePicker.h"
#include "ui/song/DragItems.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::ui::mixer {

namespace fonts = gfx::fonts;

namespace {

constexpr float kLightX = 7.5f, kTextX = 13.5f, kTextEnd = 3.0f;
constexpr float kFullReduction = 18.0f;          // dB for the whole width

float clamp01(float v) noexcept { return std::clamp(v, 0.0f, 1.0f); }

}  // namespace

DeviceKind roleOf(UiContext& ui, const Device& device) {
    if (const auto* spec = findDeviceSpec(device.type)) return spec->kind;
    if (!device.isPlugin()) return DeviceKind::audioEffect;
    const auto* plugin = ui.engine().plugins().resolve(device.plugin);
    return plugin == nullptr ? DeviceKind::audioEffect : plugin->isInstrument ? DeviceKind::instrument : plugin->isNoteEffect ? DeviceKind::noteEffect : DeviceKind::audioEffect;
}

const std::string& titleOf(const UiContext& ui, const Device& device) {
    const auto* spec = findDeviceSpec(device.type);
    if (spec == nullptr) return device.name;
    const auto preset = std::find_if(spec->presets.begin(), spec->presets.end(), [&](const DevicePreset& p) { return p.name == device.name; });
    if (preset != spec->presets.end()) return ui.tr(preset->name, preset->nameZh);
    return device.name == spec->name ? ui.tr(spec->name, spec->nameZh) : device.name;
}

// -------------------------------------------------------------------------------------------- row
SlotRow::SlotRow(UiContext& context, Kind kind) : Control(context), kind_(kind) {
    focusable = false;
}

void SlotRow::show(const Device& d, Change change) {
    const std::string& name = titleOf(ui, d);
    if (device_ != d.id || name_ != name || enabled_ != d.enabled || change_ != change) requestFrame();
    const bool other = device_ != d.id;
    device_ = d.id;
    if (name_ != name) shownWidth_ = -1.0f;
    name_ = name;
    type_ = deviceKind(ui, d);
    enabled_ = d.enabled;
    change_ = change;
    id = "mixer." + d.id.str();
    tooltip = name_ == type_ ? name_ : name_ + "\n" + type_;
    if (other) {
        lit_.snap(enabled_ ? 1.0f : 0.0f);
        visuals_ = nullptr;
        lookAgain_ = 0.0;
    }
    refreshStatus();
}

void SlotRow::setCount(int hidden, bool all) {
    if (hidden_ != hidden || all_ != all) requestFrame();
    hidden_ = hidden;
    all_ = all;
}

void SlotRow::refreshStatus() {
    if (kind_ != Kind::device || isGhost()) return;
    const auto status = ui.engine().deviceStatus(device_);
    if (status.state != state_ || status.message != problem_) requestFrame();
    state_ = status.state;
    problem_ = status.message;
}

void SlotRow::tick(double dt) {
    Control::tick(dt);
    if (kind_ != Kind::device) return;
    lit_.set(enabled_ ? 1.0f : 0.0f);
    animate(lit_, dt);
    animate(appear_, dt);
    animate(y, dt);
    slideY = y.value() - static_cast<float>(getY());
    if (isGhost()) return;
    // The engine makes its devices in the background, so there may be nothing to look at yet.
    if (visuals_ == nullptr && ui.now >= lookAgain_) {
        visuals_ = ui.engine().visuals(device_);
        lookAgain_ = ui.now + 0.5;
    }
    const float now = visuals_ != nullptr && enabled_ ? visuals_->reductionDb.load(std::memory_order_relaxed) : 0.0f;
    const float before = reduction_;
    reduction_ = std::max(std::isfinite(now) ? now : 0.0f, reduction_ - 60.0f * static_cast<float>(std::min(dt, 0.1)));
    if (reduction_ < 0.05f) reduction_ = 0.0f;
    if (reduction_ != before) requestFrame();
}

void SlotRow::mouseMove(const juce::MouseEvent& e) {
    const bool over = onLight(mouseX(e));
    if (over == overLight_) return;
    overLight_ = over;
    requestFrame();
}

void SlotRow::mouseExit(const juce::MouseEvent& e) {
    overLight_ = false;
    Control::mouseExit(e);
}

void SlotRow::mouseDown(const juce::MouseEvent& e) {
    const juce::Component::SafePointer<juce::Component> alive(this);
    if (isGhost()) return;
    if (!fire(onPress)) return;
    if (!acceptPress(e)) return;
    sink(mouseX(e), mouseY(e));
    if (onLight(mouseX(e))) {
        rise();
        ui.run("device_bypass", {{"device", device_.str()}, {"on", enabled_}});
        return;
    }
    held_ = true;
    drag_.begin(e);
}

void SlotRow::mouseDrag(const juce::MouseEvent& e) {
    if (!held_ || kind_ != Kind::device || !drag_.update(e) || ui.overlay == nullptr) return;
    ui.overlay->dragFrom(*this, e, [this] { return chainDrag(ui, {device_}); });
}

void SlotRow::mouseUp(const juce::MouseEvent& e) {
    if (!std::exchange(held_, false)) return;
    rise();
    const bool dragged = drag_.finish(e);
    if (!dragged && area().inset(-2.0f).contains(mouseX(e), mouseY(e))) fire(onOpen);
}

std::string SlotRow::hintText() {
    switch (kind_) {
        case Kind::empty:
        case Kind::add: return ui.tr("Click to add a device, or drop one here", "点击添加设备，也可以拖到这里");
        case Kind::more: return ui.tr("Click to see the other devices", "点击查看其余设备");
        case Kind::device: break;
    }
    if (isGhost()) return name_ + ui.tr(" · proposed by the AI", " · AI 建议添加");
    if (overLight_) return name_ + (enabled_ ? ui.tr(" · Click to bypass", " · 点击旁通") : ui.tr(" · Bypassed, click to switch on", " · 已旁通，点击启用"));
    std::string text = name_;
    if (state_ == DeviceState::loading) text += ui.tr(" · loading", " · 加载中");
    else if (state_ != DeviceState::ready) text += " · " + problem_;
    else if (reduction_ > 0.0f) text += ui.tr("  reduces by ", "  压缩 ") + std::to_string(static_cast<int>(std::lround(reduction_))) + " dB";
    return text + ui.tr(" · Click opens · Drag to move, ", " · 点击打开 · 拖动换位，") + shortcutText("alt") + ui.tr(" copies", " 复制");
}

void SlotRow::drawDevice(Canvas& c, RectF r) {
    const Theme& t = theme();
    const float h = hover(), on = clamp01(lit_);
    const bool ghost = isGhost(), lifted = held_ && drag_.dragging();
    const gfx::ScopedAlpha dim(c, (ghost ? 0.8f : 1.0f) * (lifted ? 0.4f : 1.0f));
    const RectF f = r.inset(press() * 0.8f, press() * 0.5f);

    gfx::BoxStyle s;
    const Color face = t.inset.mix(t.raised, 0.35f + 0.65f * on).mix(t.raisedHover, 0.75f * h);
    s.fill = ghost ? t.ai.withAlpha(0.18f) : face;
    s.radius = t.controlRadius;
    s.highlight = ghost ? Color(0, 0, 0, 0) : t.highlight.fade(0.5f * on);
    if (ghost || change_ == Change::changed) s.border = t.ai.withAlpha(0.75f);
    else if (ui.editor().device == device_) s.border = t.accent.withAlpha(0.75f);
    c.box(f, s);

    // The light: bypass, or what is wrong with the device.
    const float y = f.cy();
    if (state_ == DeviceState::loading) {
        const auto turn = static_cast<float>(std::fmod(std::floor(ui.now * 12.0) * 30.0, 360.0));
        c.ring(kLightX, y, 3.6f, 1.4f, turn, turn + 250.0f, t.textDim);
    } else if (state_ != DeviceState::ready) {
        c.iconIn("warning", {kLightX - 5.0f, y - 5.0f, 10.0f, 10.0f}, 10.0f, state_ == DeviceState::failed ? t.danger : t.warn);
    } else {
        const Color light = ghost ? t.ai : t.textFaint.fade(0.6f).mix(t.good, on);
        if (overLight_) c.ring(kLightX, y, 5.2f, 1.0f, 0.0f, 360.0f, light.fade(0.7f * h));
        c.circle(kLightX, y, 2.2f + (overLight_ ? 0.5f * h : 0.0f), light);
    }

    const float width = f.right() - kTextX - kTextEnd;
    if (shownWidth_ != width) {
        shownWidth_ = width;
        shownName_ = cutTo(ui.gfx.text, name_, width);
    }
    const Color ink = ghost ? t.ai.mix(t.text, 0.4f) : t.textFaint.mix(t.text, on);
    c.text(fonts::tiny, kTextX, y + gfx::TextEngine::capHeight(fonts::tiny) / 2.0f, shownName_, ink);
    if (change_ == Change::removed) c.line(kTextX - 2.0f, y, std::min(f.right() - 3.0f, kTextX + c.measure(fonts::tiny, shownName_) + 2.0f), y, t.ai, 1.4f);

    if (reduction_ > 0.0f) {
        const float whole = f.w - 8.0f, length = std::max(2.0f, whole * clamp01(reduction_ / kFullReduction));
        c.setSnap(false);
        c.box({f.right() - 4.0f - length, f.bottom() - 2.6f, length, 1.8f}, t.warn, 0.9f);
        c.setSnap(true);
    }
    drawRipple(c, f, t.controlRadius, t.text.fade(0.5f));
}

void SlotRow::draw(Canvas& c) {
    const Theme& t = theme();
    const RectF r = area();
    const float h = hover();
    if (kind_ == Kind::device) {
        const Overdraw room(c, r);
        const bool appearing = !appear_.done();
        if (appearing) c.setDissolve(1.0f - appear_.easeOut());
        drawDevice(c, r);
        if (appearing) c.setDissolve(0.0f);      // not otherwise: the whole strip may be dissolving
        return;
    }
    if (kind_ == Kind::add) {
        // Only there while the pointer is in the strip.
        const auto* list = dynamic_cast<const View*>(getParentComponent());
        const auto* strip = list != nullptr ? dynamic_cast<const View*>(list->getParentComponent()) : nullptr;
        const float shown = std::max(h, strip != nullptr && strip->isHoveredWithin() ? 0.35f : 0.0f);
        if (shown <= 0.01f) return;
        const RectF bar{r.x, r.y + 1.0f, r.w, r.h - 2.0f};
        c.box(bar, t.inset.mix(t.accent, 0.8f * h).fade(shown), bar.h / 2.0f);
        const float x = bar.cx(), y = bar.cy();
        const Color ink = t.textDim.mix(t.textOnAccent, h).fade(shown);
        c.rect({x - 2.5f, y - 0.5f, 5.0f, 1.0f}, ink);
        c.rect({x - 0.5f, y - 2.5f, 1.0f, 5.0f}, ink);
        return;
    }
    const Color face = t.inset.mix(t.raised, 0.6f * h);
    c.box(r.inset(press() * 0.8f, press() * 0.5f), face.fade(std::max(brightness, h)), t.controlRadius);
    if (kind_ == Kind::more) {
        c.text(fonts::tiny, r.cx(), r.cy() + gfx::TextEngine::capHeight(fonts::tiny) / 2.0f, all_ ? std::to_string(hidden_) + ui.tr(" devices", " 个设备") : "+" + std::to_string(hidden_), t.textDim.mix(t.text, h), Align::center);
    } else if (h > 0.01f) {
        c.iconIn("plus", r, 10.0f, t.text.fade(h));
    }
    drawRipple(c, r, t.controlRadius, t.text.fade(0.5f));
}

// ------------------------------------------------------------------------------------------- list
void DeviceSlots::setTrack(const Track& track, const Track* proposed, bool animated) {
    track_ = track.id;
    playsNotes_ = track.type == TrackType::instrument;
    roles_.clear();
    ids_.clear();
    std::vector<std::unique_ptr<SlotRow>> old = std::move(devices_);
    devices_.clear();
    const auto rowOf = [&](DeviceId id) {
        for (auto& row : old)
            if (row != nullptr && row->device() == id) return std::move(row);
        auto row = std::make_unique<SlotRow>(ui, SlotRow::Kind::device);
        if (animated && placed_) row->appear();
        row->onPress = [this] { if (onPress) onPress(); };
        row->onOpen = [this, id] { if (onOpen) onOpen(id); };
        row->onMenu = [this, id, r = row.get()](float x, float y) {
            if (ui.overlay != nullptr) ui.overlay->showContextMenu(deviceMenu(ui, id), *r, x, y);
        };
        return row;
    };
    const auto find = [](const Track& t, DeviceId id) -> const Device* {
        for (const auto& d : t.devices)
            if (d->id == id) return &*d;
        return nullptr;
    };
    const auto add = [&](const Device& d, SlotRow::Change change) {
        auto row = rowOf(d.id);
        row->show(d, change);
        if (row->getParentComponent() == nullptr) addChildComponent(*row);
        devices_.push_back(std::move(row));
    };
    for (const auto& d : track.devices) {
        roles_.push_back(roleOf(ui, *d));
        ids_.push_back(d->id);
        const Device* then = proposed != nullptr ? find(*proposed, d->id) : nullptr;
        add(*d, proposed == nullptr || then == &*d ? SlotRow::Change::none : then == nullptr ? SlotRow::Change::removed : SlotRow::Change::changed);
    }
    if (proposed != nullptr)
        for (const auto& d : proposed->devices)
            if (find(track, d->id) == nullptr) add(*d, SlotRow::Change::added);
    // What is left over has been deleted, or moved to another strip.
    if (animated && placed_ && ui.particles != nullptr && !ui.reducedMotion)
        for (const auto& row : old)
            if (row != nullptr && row->isVisible() && !row->isGhost()) ui.particles->crumble(row->areaIn(*ui.particles), theme().raised);
    if (more_.getParentComponent() == nullptr) {
        addChildComponent(more_);
        addChildComponent(add_);
        more_.onOpen = [this] { showHidden(more_); };
        add_.onOpen = [this] { pickDevice(add_); };
        more_.onPress = add_.onPress = [this] { if (onPress) onPress(); };
    }
    const std::string name = "mixer." + track.id.str();
    more_.id = name + ".more_devices";
    add_.id = name + ".add_device";
    place(animated && placed_);
}

void DeviceSlots::setRows(int rows) {
    if (rows_ == rows) return;
    rows_ = rows;
    place(false);
}

void DeviceSlots::place(bool animated) {
    if (getWidth() <= 0) return;
    const int count = static_cast<int>(devices_.size());
    const int shown = count <= rows_ ? count : std::max(0, rows_ - 1), hidden = count - shown;
    for (int i = 0; i < count; ++i) {
        SlotRow& row = *devices_[static_cast<std::size_t>(i)];
        const auto y = static_cast<float>(i * kPitch);
        const bool wasVisible = row.isVisible();
        row.setVisible(i < shown);
        row.setBounds(0, i * kPitch, getWidth(), kRow);
        if (animated && wasVisible) row.y.set(y);
        else row.y.snap(y);
    }
    more_.setVisible(hidden > 0 && rows_ > 0);
    more_.setCount(hidden, shown == 0);
    more_.setBounds(0, shown * kPitch, getWidth(), kRow);
    // The places that are left over.
    const int free = hidden > 0 ? 0 : std::max(0, rows_ - count);
    while (static_cast<int>(empty_.size()) < free) {
        auto row = std::make_unique<SlotRow>(ui, SlotRow::Kind::empty);
        row->onPress = [this] { if (onPress) onPress(); };
        row->onOpen = [this, r = row.get()] { pickDevice(*r); };
        addChildComponent(*row);
        empty_.push_back(std::move(row));
    }
    for (int i = 0; i < static_cast<int>(empty_.size()); ++i) {
        SlotRow& row = *empty_[static_cast<std::size_t>(i)];
        row.id = i == 0 ? "mixer." + track_.str() + ".empty_device" : std::string();
        row.brightness = i == 0 ? 1.0f : i == 1 ? 0.4f : 0.0f;      // many empty places would only be noise
        row.setVisible(i < free);
        row.setBounds(0, (count + i) * kPitch, getWidth(), kRow);
    }
    add_.setVisible(rows_ > 0 && free == 0);
    add_.setBounds(0, rows_ * kPitch - 1, getWidth(), kAddBar);
    placed_ = true;
    requestFrame();
}

void DeviceSlots::refreshStatus(DeviceId device) {
    for (auto& row : devices_)
        if (!device || row->device() == device) row->refreshStatus();
}

bool DeviceSlots::isLoading() const {
    return std::any_of(devices_.begin(), devices_.end(), [](const auto& row) { return row->isLoading() && row->isVisible(); });
}

RectF DeviceSlots::rowArea(DeviceId device) const {
    for (const auto& row : devices_)
        if (row->device() == device && row->isVisible()) return {0.0f, static_cast<float>(row->getY()), area().w, static_cast<float>(kRow)};
    return {};
}

void DeviceSlots::pickDevice(View& owner) {
    std::vector<DeviceKind> kinds{DeviceKind::audioEffect};
    if (playsNotes_) kinds = {DeviceKind::audioEffect, DeviceKind::noteEffect, DeviceKind::instrument};
    UiContext* u = &ui;
    showDevicePicker(ui, owner, owner.area(), std::move(kinds), [u, track = track_](const PickedDevice& d) { u->run("device_add", d.params(track)); });
}

void DeviceSlots::showHidden(View& owner) {
    if (ui.overlay == nullptr) return;
    const Track* track = ui.project().findTrack(track_);
    if (track == nullptr) return;
    const juce::Component::SafePointer<DeviceSlots> self(this);              // the menu may outlive this strip
    std::vector<MenuItem> items;
    for (std::size_t i = static_cast<std::size_t>(std::max(0, rows_ - 1)); i < track->devices.size(); ++i) {
        const Device& d = *track->devices[i];
        items.push_back(item(titleOf(ui, d), deviceIcon(d), [self, id = d.id] { if (self != nullptr && self->onOpen) self->onOpen(id); }));
        items.back().checked = d.enabled;
    }
    items.push_back(MenuItem::line());
    items.push_back(item(ui.tr("Add a device…", "添加设备…"), "plus", [self] { if (self != nullptr) self->pickDevice(self->more_); }));
    ui.overlay->showMenu(std::move(items), owner, owner.area());
}

// ------------------------------------------------------------------------------------------ drops
std::optional<DeviceSlots::Gap> DeviceSlots::gapFor(const DragItem& item, float y) const {
    DeviceKind role = DeviceKind::audioEffect;
    switch (contentOf(item)) {
        case DragContent::noteEffect: role = DeviceKind::noteEffect; break;
        case DragContent::audioEffect: break;
        case DragContent::chain: {
            const auto it = item.data.find("devices");
            const auto first = it != item.data.end() && it->is_array() && !it->empty() && it->front().is_string() ? DeviceId::parse(it->front().get<std::string>()) : std::nullopt;
            const Device* device = first ? ui.project().findDevice(*first) : nullptr;
            if (device == nullptr) return std::nullopt;
            role = roleOf(ui, *device);
            break;
        }
        default: return std::nullopt;            // an instrument replaces the old one, whatever the place
    }
    if (role == DeviceKind::instrument) return std::nullopt;
    // Note effects come before the instrument, audio effects behind it.
    int from = 0, to = static_cast<int>(roles_.size());
    const auto first = [&](auto&& test) { return static_cast<int>(std::find_if(roles_.begin(), roles_.end(), test) - roles_.begin()); };
    if (role == DeviceKind::noteEffect) to = first([](DeviceKind k) { return k != DeviceKind::noteEffect; });
    else from = first([](DeviceKind k) { return k == DeviceKind::audioEffect; });
    const int index = std::clamp(static_cast<int>(std::lround(y / static_cast<float>(kPitch))), from, std::max(from, to));
    return Gap{index < static_cast<int>(ids_.size()) ? ids_[static_cast<std::size_t>(index)] : DeviceId(), index};
}

void DeviceSlots::showGap(std::optional<Gap> gap) {
    if (gap.has_value() == gap_.has_value() && (!gap || gap->index == gap_->index)) return;
    const float y = gap ? static_cast<float>(std::min(gap->index, rows_) * kPitch) - 1.0f : gapY_.target();
    if (gap_ && gap) gapY_.set(y);
    else gapY_.snap(y);
    gap_ = gap;
    requestFrame();
}

void DeviceSlots::tick(double dt) {
    gapShown_.set(gap_ ? 1.0f : 0.0f);
    for (Spring* s : {&gapY_, &gapShown_}) {
        if (ui.reducedMotion) s->snap(s->target());
        else if (s->step(dt)) requestFrame();
    }
}

void DeviceSlots::drawOver(Canvas& c) {
    if (gapShown_ < 0.02f) return;
    const Overdraw room(c, area());
    const Color ink = theme().accent.fade(clamp01(gapShown_));
    c.setSnap(false);
    c.box({-2.0f, gapY_ - 1.0f, area().w + 4.0f, 2.0f}, ink, 1.0f);
    c.circle(-2.0f, gapY_, 2.6f, ink);
    c.setSnap(true);
}

}  // namespace bitlody::ui::mixer
