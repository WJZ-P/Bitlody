#include "ui/devices/DeviceChain.h"

#include "core/Document.h"
#include "engine/Engine.h"
#include "host/PluginWindow.h"
#include "ui/controls/Paint.h"
#include "ui/song/DevicePicker.h"
#include "ui/song/DragItems.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

namespace bitlody::ui {

namespace {

using Role = edit::DeviceRole;
constexpr float kMargin = 6.0f, kEdge = 7.0f, kGapOpen = 16.0f;

// The part of the view state of a song that belongs to this panel: {"folded": ["d12"]}.
constexpr const char* kViewKey = "devices";

constexpr std::pair<const char*, const char*> kEdits[] = {{"edit.cut", "scissors"}, {"edit.copy", "copy"}, {"edit.paste", "clipboard"}};      // shortcut, icon

// The devices that a drag carries, when it has begun at a card.
devices::Ids cardsIn(const DragItem& item) {
    devices::Ids ids;
    if (item.kind != "chain" || !item.data.is_object()) return ids;
    if (const auto list = item.data.find("devices"); list != item.data.end() && list->is_array())
        for (const auto& d : *list)
            if (const auto id = DeviceId::parse(d.is_string() ? d.get<std::string>() : std::string())) ids.push_back(*id);
    return ids;
}

std::vector<DeviceKind> kindsBefore(Role role) { return role == Role::audioEffect ? std::vector<DeviceKind>{DeviceKind::audioEffect} : std::vector<DeviceKind>{DeviceKind::noteEffect}; }

}  // namespace

DeviceChain::DeviceChain(UiContext& context)
    : View(context), lane_(*this), source_(context), tail_(context),
      instrument_(context, "piano-keys", {"Add an instrument", "添加乐器"}, {"Click to choose one, or drop a sound or a sample here", "点击选择，或把音色、采样拖到这里"}),
      more_(context, "sliders-horizontal", {"Add a device", "添加设备"}, {"Effects shape the sound from left to right", "效果从左到右依次处理声音"}), output_(context),
      empty_(context, "plugs-connected", {"No track selected", "没有选中轨道"}, {"Select a track to see its instrument and effects", "选中一条轨道，这里会显示它的乐器和效果"}), comparisons_(context) {
    id = "devices";
    setWantsKeyboardFocus(true);
    lane_.id = "devices.lane";
    instrument_.id = "devices.add_instrument";
    more_.id = "devices.add";
    instrument_.setLarge(true);
    instrument_.onAdd = [this] { add(instrument_, {DeviceKind::instrument}, {}); };
    more_.onAdd = [this] {
        // Everything that can go into this track; an effect where it belongs, not only at the end.
        std::vector<DeviceKind> kinds{DeviceKind::audioEffect};
        if (isInstrumentTrack()) kinds.push_back(DeviceKind::noteEffect);
        add(more_, std::move(kinds), {});
    };
    tail_.id = "devices.link.end";
    tail_.onAdd = [this] { more_.onAdd(); };
    addAndMakeVisible(lane_);
    for (View* v : {static_cast<View*>(&source_), static_cast<View*>(&tail_), static_cast<View*>(&instrument_), static_cast<View*>(&more_), static_cast<View*>(&output_)}) lane_.addAndMakeVisible(*v);
    addAndMakeVisible(bar_);
    addChildComponent(empty_);
    bar_.onMove = [this] { requestFrame(); };

    connections_.push_back(ui.editor().changed.connect([this] { editorChanged(); }));
    connections_.push_back(ui.watch->songChanged.connect([this](const DocumentChange& change, const ProjectDiff* diff) { songChanged(change, diff); }));
    connections_.push_back(ui.watch->proposalChanged.connect([this] { sync(true); }));
    connections_.push_back(ui.engine().deviceChanged.connect([this](DeviceId device) {
        if (auto* card = cardOf(device)) card->statusChanged();
    }));
    connections_.push_back(ui.engine().plugins().catalogChanged.connect([this] {
        for (auto& i : items_)
            if (i.card != nullptr && i.card->model().isPlugin()) i.card->statusChanged();
    }));
    sync(false);
    primary_ = ui.editor().device;
    if (primary_) selected_ = {primary_};
}

DeviceChain::~DeviceChain() = default;

// --------------------------------------------------------------------------------- following the song
bool DeviceChain::isInstrumentTrack() const {
    const Track* t = ui.project().findTrack(track_);
    return t != nullptr && t->type == TrackType::instrument;
}

bool DeviceChain::hasInstrument() const {
    return std::any_of(items_.begin(), items_.end(), [](const Item& i) { return !i.isLeaving() && i.role == Role::instrument; });
}

void DeviceChain::songChanged(const DocumentChange& change, const ProjectDiff* diff) {
    if (windows_)
        for (const auto& track : change.after->tracks)
            if (track->frozenMedia)
                for (const auto& d : track->devices)
                    if (d->isPlugin() && isPluginWindowOpen(d->id)) closePluginWindow(d->id);
    if (change.kind == DocumentChange::Kind::load || diff == nullptr) {
        comparisons_.clear();
        retire(std::exchange(items_, {}));
        track_ = {};
    }
    sync(diff != nullptr);
    if (diff != nullptr && (change.kind == DocumentChange::Kind::undo || change.kind == DocumentChange::Kind::redo))
        for (const auto* list : {&diff->devicesChanged, &diff->devicesAdded})
            for (const DeviceId device : *list)
                if (auto* card = cardOf(device)) card->flash();
}

void DeviceChain::editorChanged() {
    const DeviceId wanted = ui.editor().device;
    if (ui.editor().track != track_) sync(false);
    if (wanted != primary_) {
        primary_ = anchor_ = wanted;
        const bool known = std::find(selected_.begin(), selected_.end(), wanted) != selected_.end();
        if (!known) selected_ = wanted ? devices::Ids{wanted} : devices::Ids{};
        revealNext_ = wanted;
    }
    requestFrame();
}

void DeviceChain::sync(bool animated) {
    const Track* track = ui.project().findTrack(ui.editor().track);
    const TrackId wanted = track != nullptr ? track->id : TrackId{};
    if (wanted != track_) {
        track_ = wanted;
        retire(std::exchange(items_, {}));
        animated = false;
        scroll_.moveTo(0.0, false);
        swap_.restart();
    }
    comparisons_.forgetMissing();
    empty_.setVisible(track == nullptr);
    lane_.setVisible(track != nullptr);
    if (track != nullptr) {
        source_.setTrack(track_);
        output_.setTrack(track_);
        buildItems(*track, animated);
        connectLinks(*track);
    }
    // Forget what is gone.
    selected_.erase(std::remove_if(selected_.begin(), selected_.end(), [this](DeviceId d) { return cardOf(d) == nullptr; }), selected_.end());
    requestFrame();
}

void DeviceChain::buildItems(const Track& track, bool animated) {
    struct Wanted { DeviceId id; const Cow<Device>* now = nullptr; const Device* ghost = nullptr; };
    std::vector<Wanted> wanted;
    for (const auto& d : track.devices) wanted.push_back({d->id, &d, nullptr});
    // What a proposal adds stands behind the device that would be in front of it.
    const Project* proposed = ui.watch->proposed();
    const Track* later = proposed != nullptr ? proposed->findTrack(track.id) : nullptr;
    if (later != nullptr) {
        auto at = wanted.begin();
        for (const auto& d : later->devices) {
            const auto known = std::find_if(wanted.begin(), wanted.end(), [&](const Wanted& w) { return w.id == d->id; });
            at = known != wanted.end() ? known + 1 : wanted.insert(at, {d->id, nullptr, &*d}) + 1;
        }
    }

    place(true);                                            // where everything is now, for the way to the new places
    auto old = std::exchange(items_, {});
    const auto folded = foldedNow();
    const Tint tint = track.type == TrackType::master ? Tint(&Theme::accent) : Tint::track(track.color);
    std::vector<std::pair<DeviceId, Item>> leaving;         // with the device in front of it
    DeviceId last;
    for (const auto& w : wanted) {
        const auto it = std::find_if(old.begin(), old.end(), [&](const Item& i) { return i.id == w.id && !i.isLeaving() && (i.card != nullptr) == (w.now != nullptr); });
        if (it != old.end()) {
            items_.push_back(std::move(*it));
            old.erase(it);
        } else {
            Item item;
            item.id = w.id;
            item.link = std::make_unique<ChainLink>(ui);
            item.link->id = "devices.link." + w.id.str();
            lane_.addAndMakeVisible(*item.link);
            if (w.now != nullptr) {
                item.card = std::make_unique<DeviceCard>(ui, static_cast<CardOwner&>(*this), track.id, *w.now, std::find(folded.begin(), folded.end(), w.id.str()) != folded.end());
                lane_.addAndMakeVisible(*item.card);
                if (animated) item.card->assemble();
            } else {
                item.ghost = std::make_unique<GhostTile>(ui, *w.ghost);
                lane_.addAndMakeVisible(*item.ghost);
            }
            items_.push_back(std::move(item));
        }
        Item& now = items_.back();
        if (now.card != nullptr) {
            now.card->follow(*w.now);
            now.card->setTint(tint);
            now.card->setFolded(std::find(folded.begin(), folded.end(), w.id.str()) != folded.end(), animated);
            const Device* change = later != nullptr ? proposed->findDevice(w.id) : nullptr;
            now.card->setMark(proposed != nullptr && proposed->findDevice(w.id) == nullptr ? DeviceCard::Mark::removed
                              : change != nullptr && ui.watch->isProposed(w.id) ? DeviceCard::Mark::changed : DeviceCard::Mark::none);
            now.role = devices::roleOf(ui, **w.now);
        } else {
            now.ghost->follow(*w.ghost);
            now.role = devices::roleOf(ui, *w.ghost);
        }
        last = w.id;
    }
    // What is no longer there crumbles where it was.
    if (animated && !ui.reducedMotion) {
        DeviceId before;
        for (auto& item : old) {
            if (!item.isLeaving()) {
                if (item.card != nullptr) item.card->vanish(laneHeight());
                else item.ghost->vanish();
            }
            const DeviceId id = item.id;
            leaving.emplace_back(before, std::move(item));
            before = id;
        }
        for (auto& [front, item] : leaving) {
            // Its former neighbour may be anywhere now; the place on the screen counts.
            const float x = item.x;
            auto at = std::find_if(items_.begin(), items_.end(), [&](const Item& i) { return i.x > x; });
            items_.insert(at, std::move(item));
        }
    } else {
        retire(std::move(old));
    }
    // Whatever moved to another place glides there.
    std::vector<std::pair<DeviceId, float>> before;
    for (const auto& i : items_) before.emplace_back(i.id, i.x + i.shift.value());
    place(true);
    for (std::size_t i = 0; i < items_.size(); ++i) {
        auto& item = items_[i];
        const float way = before[i].second - item.x;
        if (!animated || ui.reducedMotion || before[i].second == 0.0f || std::abs(way) < 1.0f) continue;
        item.shift.snap(way);
        item.shift.set(0.0f);
    }
}

void DeviceChain::retire(std::vector<Item> items) {
    for (auto& i : items) {
        for (View* v : {static_cast<View*>(i.card.get()), static_cast<View*>(i.ghost.get()), static_cast<View*>(i.link.get())})
            if (v != nullptr) v->setVisible(false);
        retired_.push_back(std::move(i));
    }
}

void DeviceChain::connectLinks(const Track& track) {
    const bool plays = track.type == TrackType::instrument;
    DeviceId from;
    bool sounds = !plays;                                   // behind the instrument there is audio
    for (auto& i : items_) {
        if (i.isLeaving()) continue;
        i.link->connect(track.id, from, sounds ? ChainLink::Signal::audio : ChainLink::Signal::notes);
        const DeviceId before = i.id;
        const Role role = i.role;
        ChainLink* link = i.link.get();
        link->onAdd = [this, link, before, role] { add(*link, kindsBefore(role), before); };
        if (i.card != nullptr) from = i.id;
        sounds = sounds || role == Role::instrument;
    }
    tail_.connect(track.id, from, sounds ? ChainLink::Signal::audio : ChainLink::Signal::notes);
    const bool needsInstrument = plays && !hasInstrument();
    instrument_.setVisible(needsInstrument);
    more_.setLarge(items_.empty() && !needsInstrument);
}

// ------------------------------------------------------------------------------------------ layout
float DeviceChain::laneHeight() const noexcept { return std::max(20.0f, static_cast<float>(lane_.getHeight()) - 2.0f * kEdge); }

DeviceCard* DeviceChain::cardOf(DeviceId device) const {
    for (const auto& i : items_)
        if (i.id == device && i.card != nullptr && !i.isLeaving()) return i.card.get();
    return nullptr;
}

// On whole physical pixels, or text would shimmer while it moves. Views have integer positions; the rest is a slide.
void DeviceChain::put(View& view, float x, int width) {
    const double px = std::round((static_cast<double>(x) - scroll_.position()) * scale_) / scale_, whole = std::floor(px);
    view.setBounds(static_cast<int>(whole), juce::roundToInt(kEdge), std::max(1, width), juce::roundToInt(laneHeight()));
    view.slideX = static_cast<float>(px - whole);
}

// Works out where everything is. measureOnly: does not move the views.
void DeviceChain::place(bool measureOnly) {
    const float h = laneHeight();
    float x = kEdge;
    if (!measureOnly) put(source_, x, SourceTile::kWidth);
    x += static_cast<float>(SourceTile::kWidth);
    const bool needsInstrument = instrument_.isVisible();
    bool instrumentPlaced = !needsInstrument;
    const auto placeInstrument = [&] {
        instrumentPlaced = true;
        x += static_cast<float>(ChainLink::kWidth) * 0.4f;
        if (!measureOnly) put(instrument_, x, instrument_.idealWidth());
        x += static_cast<float>(instrument_.idealWidth());
    };
    for (auto& i : items_) {
        if (!instrumentPlaced && i.role == Role::audioEffect) placeInstrument();
        const float full = i.card != nullptr ? i.card->widthFor(h) : static_cast<float>(GhostTile::kWidth);
        const float final = i.card != nullptr ? std::max(1.0f, i.card->finalWidth(h)) : full;
        const float part = i.card != nullptr && !i.card->isFolded() && !i.card->isChangingWidth() ? std::clamp(full / final, 0.0f, 1.0f) : 1.0f;
        const float link = static_cast<float>(ChainLink::kWidth) * (i.isLeaving() ? std::clamp(full / 40.0f, 0.0f, 1.0f) : part);
        x += i.gap.value();
        if (!measureOnly) put(*i.link, x + i.shift.value(), juce::roundToInt(link));
        x += link;
        i.x = x;
        i.width = full;
        if (!measureOnly) {
            View& view = i.card != nullptr ? static_cast<View&>(*i.card) : static_cast<View&>(*i.ghost);
            put(view, x + i.shift.value(), juce::roundToInt(full));
        }
        x += full;
    }
    if (!instrumentPlaced) placeInstrument();
    x += tailGap_.value();
    tailX_ = x;
    if (!measureOnly) put(tail_, x, ChainLink::kWidth);
    x += static_cast<float>(ChainLink::kWidth);
    if (!measureOnly) put(more_, x, more_.idealWidth());
    x += static_cast<float>(more_.idealWidth()) + 10.0f;
    if (!measureOnly) put(output_, x, OutputTile::kWidth);
    x += static_cast<float>(OutputTile::kWidth) + kEdge;
    scroll_.setExtent(x, lane_.getWidth());
}

void DeviceChain::resized() {
    const int m = juce::roundToInt(kMargin);
    lane_.setBounds(m, 1, std::max(1, getWidth() - 2 * m), std::max(1, getHeight() - m - 1));
    bar_.setBounds(lane_.getX(), lane_.getBottom() - ScrollBar::kThickness, lane_.getWidth(), ScrollBar::kThickness);
    empty_.setBounds(getLocalBounds());
    place();
    requestFrame();
}

void DeviceChain::reveal(DeviceId device, bool smooth) {
    for (const auto& i : items_)
        if (i.id == device && !i.isLeaving()) {
            const float w = i.card != nullptr ? i.card->finalWidth(laneHeight()) : i.width;
            scroll_.setExtent(std::max(scroll_.content(), static_cast<double>(i.x + w + 40.0f)), scroll_.view());
            scroll_.reveal(i.x, i.x + w, 34.0, smooth && !ui.reducedMotion);
            bar_.wake();
        }
}

void DeviceChain::tick(double dt) {
    retired_.clear();
    keyboard_ = hasFocus() || (ui.focused != nullptr && isParentOf(ui.focused));
    const bool dragging = ui.overlay != nullptr && ui.overlay->dragging() != nullptr;
    const auto lifted = dragging ? draggedDevices() : devices::Ids{};
    if (dragging || wasDragging_)
        for (auto& i : items_)
            if (i.card != nullptr) i.card->setLifted(std::find(lifted.begin(), lifted.end(), i.id) != lifted.end());
    wasDragging_ = dragging;
    if (!dragging && dropping_) dragLeft();

    // Near an edge the chain goes along with what is being dragged.
    if (dropping_ && scroll_.canScroll()) {
        const float w = static_cast<float>(lane_.getWidth()), edge = 46.0f;
        const float push = dropX_ < edge ? -(edge - dropX_) : dropX_ > w - edge ? dropX_ - (w - edge) : 0.0f;
        if (push != 0.0f) {
            scroll_.moveBy(static_cast<double>(push) * dt * 14.0, false);
            requestFrame();
        }
    }
    if (revealNext_) reveal(std::exchange(revealNext_, DeviceId{}), true);

    bool moving = scroll_.step(dt);
    const auto move = [&](Spring& s) {
        if (ui.reducedMotion) s.snap(s.target());
        else moving = s.step(dt) || moving;
    };
    std::size_t place = 0;
    for (auto& i : items_) {
        const bool open = !i.isLeaving() && drop_.kind == Drop::Kind::gap && place == drop_.index;
        i.gap.set(open ? kGapOpen : 0.0f);
        if (!i.isLeaving()) ++place;
        move(i.gap);
        move(i.shift);
        moving = moving || i.isLeaving() || (i.card != nullptr && (i.card->isChangingWidth() || i.card->widthFor(laneHeight()) != i.width));
    }
    tailGap_.set(drop_.kind == Drop::Kind::gap && drop_.index == place ? kGapOpen : 0.0f);
    dropLight_.set(drop_.kind == Drop::Kind::gap || drop_.kind == Drop::Kind::instrument ? 1.0f : 0.0f);
    move(tailGap_);
    move(dropLight_);
    if (ui.reducedMotion) swap_.finish();
    else moving = swap_.step(dt) || moving;
    instrument_.setInviting(drop_.kind == Drop::Kind::instrument);
    // Cards that have crumbled away are gone now.
    const auto gone = [](const Item& i) { return i.card != nullptr ? i.card->isGone() : i.ghost->isGone(); };
    if (std::any_of(items_.begin(), items_.end(), gone)) {
        items_.erase(std::remove_if(items_.begin(), items_.end(), gone), items_.end());
        moving = true;
    }
    this->place();
    if (drop_.kind == Drop::Kind::gap) {                    // the line stands in the middle of the gap while that opens
        lineX_ = tailX_ + (static_cast<float>(ChainLink::kWidth) - tailGap_.value()) / 2.0f;
        std::size_t at = 0;
        for (const auto& i : items_) {
            if (i.isLeaving() || at++ != drop_.index) continue;
            lineX_ = i.x - (static_cast<float>(ChainLink::kWidth) + i.gap.value()) / 2.0f;
            break;
        }
    }
    lane_.opacity = swap_.easeOut();
    lane_.slideX = (1.0f - swap_.easeOut()) * 14.0f;
    // What is out of sight does not have to work.
    for (auto& i : items_) {
        if (i.card == nullptr) continue;
        const float x = i.x + i.shift.value() - static_cast<float>(scroll_.position());
        const bool inSight = x + i.width > -20.0f && x < static_cast<float>(lane_.getWidth()) + 20.0f;
        const bool held = ui.pressed != nullptr && (ui.pressed == i.card.get() || i.card->isParentOf(ui.pressed));
        const bool typing = ui.focused != nullptr && i.card->isParentOf(ui.focused);
        i.card->setVisible(inSight || held || typing);
    }
    if (moving) requestFrame();
}

// ----------------------------------------------------------------------------------------- drawing
void DeviceChain::draw(Canvas& c) {
    if (scale_ != c.scale()) {
        scale_ = c.scale();
        requestFrame();
    }
    const auto b = lane_.getBounds().toFloat();
    c.box({b.getX(), b.getY(), b.getWidth(), b.getHeight()}, theme().inset, theme().panelRadius);
}

void DeviceChain::drawLane(Canvas&) {}

void DeviceChain::drawLaneOver(Canvas& c) {
    const Theme& t = theme();
    const RectF r = lane_.area();
    // There is more on this side.
    const auto fade = [&](double more, bool left) {
        const float strength = std::clamp(static_cast<float>(more / 24.0), 0.0f, 1.0f);
        if (strength <= 0.0f) return;
        const Color solid = t.inset.fade(0.9f * strength), clear = t.inset.withAlpha(0.0f);
        c.gradient(left ? RectF{r.x, r.y, 14.0f, r.h} : RectF{r.right() - 14.0f, r.y, 14.0f, r.h}, left ? solid : clear, left ? clear : solid, true);
    };
    fade(scroll_.position(), true);
    fade(scroll_.limit() - scroll_.position(), false);

    const float light = dropLight_;
    if (light < 0.01f) return;
    if (drop_.kind == Drop::Kind::instrument || (drop_.kind == Drop::Kind::none && lineX_ < 0.0f)) {
        // The instrument is about to be replaced.
        for (const auto& i : items_) {
            if (i.role != Role::instrument || i.card == nullptr || i.isLeaving()) continue;
            const auto b = i.card->getBounds().toFloat();
            const RectF face{b.getX(), b.getY(), b.getWidth(), b.getHeight()};
            c.box(face, t.accent.withAlpha(0.14f * light), t.panelRadius);
            c.outline(face, t.accent.withAlpha(light), t.panelRadius, 2.0f);
            const std::string text = ui.tr("Replace the instrument", "替换乐器");
            const float w = c.measure(gfx::fonts::strong, text) + 26.0f;
            c.box({face.cx() - w / 2.0f, face.cy() - 14.0f, w, 28.0f}, t.accent.fade(light), 14.0f);
            c.textIn(gfx::fonts::strong, {face.cx() - w / 2.0f, face.cy() - 14.0f, w, 28.0f}, text, paint::onFill(t, t.accent).fade(light), Align::center);
        }
        return;
    }
    const float x = lineX_ - static_cast<float>(scroll_.position());
    c.setSnap(false);
    c.glow({x - 1.5f, r.y + 14.0f, 3.0f, r.h - 28.0f}, 1.5f, 9.0f, t.accent.withAlpha(0.5f * light * t.glow));
    c.box({x - 1.5f, r.y + 12.0f, 3.0f, r.h - 24.0f}, t.accent.fade(light), 1.5f);
    c.circle(x, r.y + 12.0f, 4.0f, t.accent.fade(light));
    if (isCopying()) {
        c.circle(x, r.cy(), 9.0f, t.accent.fade(light));
        c.iconIn("plus", {x - 8.0f, r.cy() - 8.0f, 16.0f, 16.0f}, 11.0f, paint::onFill(t, t.accent).fade(light));
    }
    c.setSnap(true);
}

std::string DeviceChain::hintText() { return ui.tr("Devices from left to right: note effects, instrument, audio effects · Wheel scrolls · Right-click for more", "设备从左到右依次处理：音符效果、乐器、音频效果 · 滚轮左右滚动 · 右键更多"); }

// ------------------------------------------------------------------------------------------- mouse
void DeviceChain::mouseDown(const juce::MouseEvent& e) {
    Control::finishTyping(ui);
    takeFocus();
    if (e.mods.isPopupMenu()) {
        if (ui.overlay != nullptr && track_) ui.overlay->showContextMenu(chainMenu(), *this, mouseX(e), mouseY(e));
        return;
    }
    select({}, {});
}

void DeviceChain::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    const float distance = wheelDistance(std::abs(wheel.deltaX) > std::abs(wheel.deltaY) ? wheel.deltaX : wheel.deltaY, wheel);
    if (e.mods.isCtrlDown() || e.mods.isCommandDown() || distance == 0.0f || !scroll_.canScroll()) {
        View::mouseWheelMove(e, wheel);
        return;
    }
    scroll_.moveBy(-distance, !wheel.isSmooth && !ui.reducedMotion);
    bar_.wake();
    requestFrame();
}

bool DeviceChain::isSelected(DeviceId device) const { return std::find(selected_.begin(), selected_.end(), device) != selected_.end(); }

void DeviceChain::select(devices::Ids ids, DeviceId first) {
    selected_ = std::move(ids);
    primary_ = first;
    if (ui.editor().device != first) {
        ui.editor().device = first;
        ui.editor().notify();
    }
    requestFrame();
}

// Runs something that may add several devices, and selects all of them afterwards.
void DeviceChain::selectAdded(const std::function<void()>& run) {
    const auto all = [this] {
        devices::Ids ids;
        if (const Track* t = ui.project().findTrack(track_))
            for (const auto& d : t->devices) ids.push_back(d->id);
        return ids;
    };
    const devices::Ids before = all();
    run();
    devices::Ids added = all();
    added.erase(std::remove_if(added.begin(), added.end(), [&](DeviceId id) { return std::find(before.begin(), before.end(), id) != before.end(); }), added.end());
    if (added.empty()) return;
    anchor_ = added.front();
    const DeviceId last = added.back();
    select(std::move(added), last);
}

void DeviceChain::press(DeviceCard& card, juce::ModifierKeys mods) {
    takeFocus();
    collapseOnRelease_ = false;
    const DeviceId device = card.device();
    if (mods.isPopupMenu()) {
        if (!isSelected(device)) select({device}, anchor_ = device);
        return;
    }
    if (mods.isCommandDown()) {
        auto ids = selected_;
        if (const auto it = std::find(ids.begin(), ids.end(), device); it != ids.end()) ids.erase(it);
        else ids.push_back(device);
        const DeviceId first = ids.empty() ? DeviceId{} : ids.back();
        anchor_ = device;
        select(std::move(ids), first);
        return;
    }
    if (mods.isShiftDown() && anchor_ && cardOf(anchor_) != nullptr) {
        devices::Ids ids;
        bool inside = false;
        for (const auto& i : items_) {
            if (i.card == nullptr || i.isLeaving()) continue;
            const bool end = i.id == anchor_ || i.id == device;
            if (end || inside) ids.push_back(i.id);
            if (end && anchor_ != device) inside = !inside;
        }
        select(std::move(ids), device);
        return;
    }
    if (isSelected(device) && selected_.size() > 1) {
        collapseOnRelease_ = true;                          // unless it becomes a drag of all of them
        return;
    }
    select({device}, anchor_ = device);
}

void DeviceChain::release(DeviceCard& card, juce::ModifierKeys) {
    if (std::exchange(collapseOnRelease_, false)) select({card.device()}, anchor_ = card.device());
}

devices::Ids DeviceChain::actingOn(DeviceId device) const { return isSelected(device) ? selected_ : devices::Ids{device}; }

// ----------------------------------------------------------------------------------------- folding
std::vector<std::string> DeviceChain::foldedNow() const {
    std::vector<std::string> out;
    const Json& view = *ui.project().viewState;
    if (!view.is_object()) return out;
    const auto mine = view.find(kViewKey);
    if (mine == view.end() || !mine->is_object()) return out;
    const auto list = mine->find("folded");
    if (list == mine->end() || !list->is_array()) return out;
    for (const auto& id : *list)
        if (id.is_string()) out.push_back(id.get<std::string>());
    return out;
}

void DeviceChain::setFolded(const devices::Ids& ids, bool folded) {
    auto list = foldedNow();
    for (const DeviceId id : ids) {
        list.erase(std::remove(list.begin(), list.end(), id.str()), list.end());
        if (folded) list.push_back(id.str());
    }
    // Devices that are gone for good need no entry; those that undo could bring back keep theirs.
    static_cast<void>(ui.doc().edit(EditInfo(ui.tr("Fold device", "折叠设备"), Actor::user(), {}, false), [&](Project& p) -> Result<void> {
        Json& view = p.viewState.edit();
        if (!view.is_object()) view = Json::object();
        view[kViewKey]["folded"] = list;
        return {};
    }));
    sync(true);
    if (!folded && !ids.empty()) revealNext_ = ids.back();
}

// ---------------------------------------------------------------------------------------- plug-ins
bool DeviceChain::isPluginWindowOpen(DeviceId device) const { return windows_ != nullptr && windows_->find(device) != nullptr; }

void DeviceChain::closePluginWindow(DeviceId device) {
    if (windows_ != nullptr) windows_->close(device);
}

void DeviceChain::openPluginWindow(DeviceId device) {
    const Track* owner = nullptr;
    const Device* d = ui.project().findDevice(device, &owner);
    if (d == nullptr || !d->isPlugin()) return;
    if (owner->frozenMedia) {
        if (ui.overlay) ui.overlay->toast(ui.tr("Unfreeze this track to open the plug-in", "请先解冻轨道，再打开插件窗口"));
        return;
    }
    PluginProcessor* plugin = ui.engine().plugin(device);
    if (plugin == nullptr) {
        const auto status = ui.engine().deviceStatus(device);
        if (ui.overlay != nullptr) ui.overlay->toast(status.state == DeviceState::loading ? ui.tr("The plug-in is still loading", "插件还在加载") : status.message.empty() ? ui.tr("The plug-in is not running", "插件没有运行") : ui.tr("The plug-in: ", "插件") + deviceTrouble(ui, status), Overlay::Tone::warning);
        return;
    }
    if (windows_ == nullptr) {
        windows_ = std::make_unique<PluginWindows>(getTopLevelComponent());
        windows_->onKey = [this](const juce::KeyPress& key) { return runShortcut(ui, key, scope::everywhere); };
        connections_.push_back(windows_->changed.connect([this](DeviceId id) {
            if (auto* card = cardOf(id)) card->link().touch();
            requestFrame();
        }));
    }
    const Theme& t = theme();
    const auto colour = [](Color c) { return juce::Colour(c.r, c.g, c.b, c.a); };
    PluginWindowOptions options;
    options.title = d->plugin.name.empty() ? d->name : d->plugin.name;
    options.subtitle = owner->name;
    options.colour = owner->type == TrackType::master ? juce::Colour() : colour(t.track(owner->color).base);
    options.style.bar = colour(t.panelHeader);
    options.style.barInactive = colour(t.panel);
    options.style.line = colour(t.line);
    options.style.raised = colour(t.raised);
    options.style.text = colour(t.text);
    options.style.textDim = colour(t.textDim);
    options.style.accent = colour(t.accent);
    options.style.danger = colour(t.danger);
    options.style.panel = colour(t.panel);
    options.style.inset = colour(t.inset);
    options.style.radius = t.controlRadius;
    options.style.chinese = ui.chinese;
    options.style.shown = [u = &ui](const std::string& text) { return u->shown(text); };
    options.style.reducedMotion = ui.reducedMotion;
    windows_->show(device, *plugin, std::move(options));
}

// ------------------------------------------------------------------------------------------- menus
void DeviceChain::add(View& owner, std::vector<DeviceKind> kinds, DeviceId before) {
    if (!track_) return;
    UiContext* context = &ui;
    showDevicePicker(ui, owner, owner.area(), std::move(kinds), [context, track = track_, before](const PickedDevice& d) {
        Json params = d.params(track);
        if (before && context->project().findDevice(before) != nullptr) params["before"] = before.str();
        context->run("device_add", params);
    });
}

std::vector<MenuItem> DeviceChain::chainMenu() {
    std::vector<MenuItem> items;
    items.push_back(item(ui.tr("Add a device…", "添加设备…"), "plus", [safe = juce::Component::SafePointer<DeviceChain>(this)] { if (safe != nullptr) safe->more_.onAdd(); }));
    if (isInstrumentTrack()) items.push_back(item(ui.tr("Choose an instrument…", "选择乐器…"), "piano-keys", [safe = juce::Component::SafePointer<DeviceChain>(this)] { if (safe != nullptr) safe->add(safe->more_, {DeviceKind::instrument}, {}); }));
    items.push_back(MenuItem::line());
    items.push_back(shortcutItem(ui, "edit.paste", "clipboard"));
    items.push_back(shortcutItem(ui, "edit.select_all", "selection-plus"));
    devices::Ids all;
    bool anyOpen = false;
    for (const auto& i : items_)
        if (i.card != nullptr && !i.isLeaving()) {
            all.push_back(i.id);
            anyOpen |= !i.card->isFolded();
        }
    if (!all.empty()) items.push_back(item(anyOpen ? ui.tr("Fold all", "全部折叠") : ui.tr("Unfold all", "全部展开"), anyOpen ? "arrows-in-simple" : "arrows-out-simple", [safe = juce::Component::SafePointer<DeviceChain>(this), all, anyOpen] { if (safe != nullptr) safe->setFolded(all, anyOpen); }));
    return items;
}

std::vector<MenuItem> DeviceChain::menuFor(DeviceId device) {
    auto* card = cardOf(device);
    if (card == nullptr) return {};
    const juce::Component::SafePointer<DeviceChain> safe(this);
    UiContext* context = &ui;
    std::vector<MenuItem> items;
    const auto ids = actingOn(device);
    if (ids.size() > 1) {
        const bool anyOn = std::any_of(ids.begin(), ids.end(), [this](DeviceId id) { const Device* d = ui.project().findDevice(id); return d != nullptr && d->enabled; });
        items.push_back(item(anyOn ? ui.tr("Bypass all", "全部旁通") : ui.tr("Switch all on", "全部启用"), "power", [context, ids, anyOn] { devices::setBypassed(*context, ids, anyOn); }));
        items.push_back(item(card->isFolded() ? ui.tr("Unfold", "展开") : ui.tr("Fold", "折叠"), card->isFolded() ? "arrows-out-simple" : "arrows-in-simple", [safe, ids, folded = card->isFolded()] { if (safe != nullptr) safe->setFolded(ids, !folded); }));
        items.push_back(MenuItem::line());
        for (const auto& [id, icon] : kEdits) items.push_back(shortcutItem(ui, id, icon));
        items.push_back(shortcutItem(ui, "edit.duplicate", "stack-simple"));
        items.push_back(MenuItem::line());
        items.push_back(shortcutItem(ui, "edit.delete", "trash"));
        items.back().danger = true;
        return items;
    }
    const Device& d = card->model();
    if (d.isPlugin()) {
        items.push_back(item(ui.tr("Open the window of the plug-in", "打开插件窗口"), "arrow-square-out", [safe, device] { if (safe != nullptr) safe->openPluginWindow(device); }));
        items.back().enabled = ui.engine().plugin(device) != nullptr;
        items.push_back(MenuItem::line());
    }
    std::vector<MenuItem> presets;
    presets.push_back(commandItem(ui, "preset_apply", {{"device", device.str()}, {"step", 1}}, "caret-right", ui.tr("Next preset", "下一个预设")));
    presets.push_back(commandItem(ui, "preset_apply", {{"device", device.str()}, {"step", -1}}, "caret-left", ui.tr("Previous preset", "上一个预设")));
    presets.push_back(item(ui.tr("All presets…", "预设列表…"), "list", [safe, device] { if (safe != nullptr) if (auto* c = safe->cardOf(device)) c->openPresets(); }));
    presets.push_back(MenuItem::line());
    presets.push_back(item(ui.tr("Save as preset…", "保存为预设…"), "floppy-disk", [context, device] { devices::savePreset(*context, device); }));
    items.push_back(submenu(ui.tr("Presets", "预设"), "star", std::move(presets)));

    const bool b = comparisons_.isB(device);
    std::vector<MenuItem> compare;
    compare.push_back(item(b ? ui.tr("Listen to A", "切换到 A") : ui.tr("Listen to B", "切换到 B"), "arrows-left-right", [safe, device] { if (safe != nullptr) safe->comparisons_.toggle(device); }));
    compare.push_back(item(b ? ui.tr("Copy B to A", "把 B 复制到 A") : ui.tr("Copy A to B", "把 A 复制到 B"), "copy", [safe, device] { if (safe != nullptr) safe->comparisons_.copyToOther(device); }));
    items.push_back(submenu(ui.tr("Compare A/B", "A/B 对比"), "scales", std::move(compare)));
    if (!d.isPlugin()) items.push_back(item(ui.tr("Randomise a little", "随机微调"), "dice-five", [context, device] { devices::randomise(*context, device); }));
    items.push_back(item(ui.tr("Reset", "恢复默认"), "arrow-counter-clockwise", [context, device] { devices::reset(*context, device); }));
    items.push_back(item(card->isFolded() ? ui.tr("Unfold", "展开") : ui.tr("Fold", "折叠"), card->isFolded() ? "arrows-out-simple" : "arrows-in-simple", [safe, device, folded = card->isFolded()] { if (safe != nullptr) safe->setFolded({device}, !folded); }));
    items.push_back(MenuItem::line());
    for (const auto& [id, icon] : kEdits) items.push_back(shortcutItem(ui, id, icon));
    items.push_back(MenuItem::line());
    for (auto& m : deviceMenu(ui, device)) items.push_back(std::move(m));
    return items;
}

// -------------------------------------------------------------------------------------------- keys
void DeviceChain::selectNext(int by) {
    devices::Ids all;
    for (const auto& i : items_)
        if (i.card != nullptr && !i.isLeaving()) all.push_back(i.id);
    if (all.empty()) return;
    const auto it = std::find(all.begin(), all.end(), primary_);
    const int now = it == all.end() ? (by > 0 ? -1 : static_cast<int>(all.size())) : static_cast<int>(it - all.begin());
    const DeviceId next = all[static_cast<std::size_t>(std::clamp(now + by, 0, static_cast<int>(all.size()) - 1))];
    select({next}, anchor_ = next);
    revealNext_ = next;
}

void DeviceChain::moveSelected(int by) {
    if (selected_.size() == 1) ui.run("device_move", {{"device", selected_.front().str()}, {"by", by}});
}

bool DeviceChain::keyPressed(const juce::KeyPress& key) {
    const auto mods = key.getModifiers();
    const bool left = key.isKeyCode(juce::KeyPress::leftKey), right = key.isKeyCode(juce::KeyPress::rightKey);
    if ((left || right) && !mods.isShiftDown() && !mods.isCommandDown() && !mods.isCtrlDown()) {
        if (mods.isAltDown()) moveSelected(left ? -1 : 1);
        else selectNext(left ? -1 : 1);
        return true;
    }
    if (key.isKeyCode(juce::KeyPress::returnKey) && !mods.isAnyModifierKeyDown() && selected_.size() == 1) {
        if (auto* card = cardOf(selected_.front())) {
            if (card->model().isPlugin() && !card->isFolded()) openPluginWindow(card->device());
            else setFolded({card->device()}, !card->isFolded());
            return true;
        }
    }
    return runShortcut(ui, key, scope::everywhere | (ui.watch->proposal() != nullptr ? scope::proposal : 0u));
}

std::function<void()> DeviceChain::actionFor(const std::string& action) {
    if (!track_) return {};
    if (action == "edit.paste") return devices::canPaste(ui) ? std::function<void()>([this] { selectAdded([this] { devices::paste(ui, track_, [this] {
        // Behind the selected device.
        bool found = false;
        for (const auto& i : items_) {
            if (found && !i.isLeaving() && i.card != nullptr) return i.id;
            found = found || (i.id == primary_ && !i.isLeaving());
        }
        return DeviceId{};
    }()); }); }) : std::function<void()>();
    if (action == "edit.select_all") return [this] {
        devices::Ids all;
        for (const auto& i : items_)
            if (i.card != nullptr && !i.isLeaving()) all.push_back(i.id);
        const DeviceId first = all.empty() ? DeviceId{} : all.front();
        anchor_ = first;
        select(std::move(all), first);
    };
    if (selected_.empty()) return {};
    if (action == "edit.select_none") return [this] { select({}, {}); };
    if (action == "edit.copy") return [this] { devices::copy(ui, selected_); };
    if (action == "edit.cut") return [this] { const auto ids = selected_; devices::copy(ui, ids); devices::remove(ui, ids); };
    if (action == "edit.delete") return [this] { devices::remove(ui, devices::Ids(selected_)); };
    if (action == "edit.duplicate") return [this] { selectAdded([this] { devices::duplicate(ui, devices::Ids(selected_)); }); };
    if (action == "edit.rename" && selected_.size() == 1) return [this] { renameDevice(ui, selected_.front()); };
    if (action == "menu.context") return [this] { if (auto* card = cardOf(primary_)) card->showMenu(20.0f, 26.0f); };
    return {};
}

// ------------------------------------------------------------------------------------------- drops
devices::Ids DeviceChain::draggedDevices() const {
    const DragItem* item = ui.overlay != nullptr ? ui.overlay->dragging() : nullptr;
    return item != nullptr ? cardsIn(*item) : devices::Ids{};
}

bool DeviceChain::isCopying() const { return !draggedDevices().empty() && (juce::ModifierKeys::currentModifiers.isAltDown() || dragMods_.isAltDown()); }

DeviceChain::Drop DeviceChain::dropFor(const DragItem& item, float x) const {
    if (!track_ || !canDropOnTrack(ui, item, track_)) return {Drop::Kind::nowhere, 0};
    const DragContent content = contentOf(item);
    Role role = content == DragContent::instrument ? Role::instrument : content == DragContent::noteEffect ? Role::noteEffect : Role::audioEffect;
    if (content == DragContent::audio) {
        if (!isInstrumentTrack()) return {Drop::Kind::nowhere, 0};       // an audio track plays files on the timeline, not here
        role = Role::instrument;
    }
    devices::Ids moving;
    if (content == DragContent::chain) {
        moving = cardsIn(item);
        if (const Device* first = moving.empty() ? nullptr : ui.project().findDevice(moving.front())) role = devices::roleOf(ui, *first);
    }
    if (role == Role::instrument) return {Drop::Kind::instrument, 0};
    // The gap that is closest, among those where this kind may stand.
    std::vector<const Item*> cards;
    for (const auto& i : items_)
        if (!i.isLeaving()) cards.push_back(&i);
    std::size_t first = 0, last = cards.size();
    for (std::size_t i = 0; i < cards.size(); ++i) {
        if (role == Role::audioEffect && cards[i]->role != Role::audioEffect) first = i + 1;
        if (role == Role::noteEffect && cards[i]->role != Role::noteEffect) {
            last = i;
            break;
        }
    }
    const float at = x - lane_.getX() + static_cast<float>(scroll_.position());
    std::size_t index = first;
    while (index < last && at > cards[index]->x + cards[index]->width / 2.0f) ++index;
    // Next to itself nothing would change.
    if (moving.size() == 1 && !isCopying())
        if ((index < cards.size() && cards[index]->id == moving.front()) || (index > 0 && cards[index - 1]->id == moving.front())) return {Drop::Kind::none, index};
    return {Drop::Kind::gap, index};
}

bool DeviceChain::canDrop(const DragItem& item, float x, float) {
    drop_ = dropFor(item, x);
    dropping_ = drop_.kind != Drop::Kind::nowhere;
    dropX_ = x - static_cast<float>(lane_.getX());
    if (drop_.kind == Drop::Kind::instrument) lineX_ = -1.0f;
    requestFrame();
    return dropping_;
}

void DeviceChain::dragLeft() {
    drop_ = {};
    dropping_ = false;
    dragMods_ = {};
    requestFrame();
}

void DeviceChain::drop(const DragItem& item, float x, float) {
    const Drop where = dropFor(item, x);
    const bool copying = juce::ModifierKeys::currentModifiers.isAltDown() || dragMods_.isAltDown();
    dragLeft();
    if (where.kind == Drop::Kind::nowhere || where.kind == Drop::Kind::none) return;
    DeviceId before;
    if (where.kind == Drop::Kind::gap) {
        std::size_t place = 0;
        for (const auto& i : items_) {
            if (i.isLeaving()) continue;
            if (place++ >= where.index && i.card != nullptr) {
                before = i.id;
                break;
            }
        }
    }
    takeFocus();
    if (contentOf(item) != DragContent::chain) {
        dropOnTrack(ui, item, track_, before);
        return;
    }
    selectAdded([&] { devices::move(ui, cardsIn(item), track_, before, copying); });
}

// ----------------------------------------------------------------------------------------- locator
std::optional<RectF> DeviceChain::locate(TrackId track, ClipId, DeviceId device, bool scrollThere) {
    if (device) {
        const Track* owner = nullptr;
        if (ui.project().findDevice(device, &owner) == nullptr) return std::nullopt;
        if (owner->id != track_) {
            if (!scrollThere) return std::nullopt;
            ui.editor().track = owner->id;
            ui.editor().notify();
        }
        for (const auto& i : items_) {
            if (i.id != device || i.card == nullptr || i.isLeaving()) continue;
            if (scrollThere) reveal(device, true);
            const float x = i.x - static_cast<float>(scrollThere ? scroll_.target() : scroll_.position()) + static_cast<float>(lane_.getX());
            const RectF there{x, static_cast<float>(lane_.getY()) + kEdge, i.card->finalWidth(laneHeight()), laneHeight()};
            return there.right() > 0.0f && there.x < area().w ? std::optional<RectF>(there) : std::nullopt;
        }
        return std::nullopt;
    }
    if (track && track == track_) return RectF{static_cast<float>(source_.getX() + lane_.getX()), static_cast<float>(lane_.getY() + source_.getY()), static_cast<float>(source_.getWidth()), static_cast<float>(source_.getHeight())};
    return std::nullopt;
}

std::unique_ptr<View> createDeviceChain(UiContext& ui) { return std::make_unique<DeviceChain>(ui); }

}  // namespace bitlody::ui
