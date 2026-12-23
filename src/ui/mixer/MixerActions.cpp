// The second half of MixerPanel: what happens when somebody clicks, drags, drops or presses a key.
#include "core/Edit.h"
#include "api/ErrorText.h"
#include "ui/controls/Paint.h"
#include "ui/mixer/Levels.h"
#include "ui/mixer/MixerPanel.h"
#include "ui/song/DragItems.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::ui::mixer {

namespace {

constexpr float kEdge = 20.0f;                   // units inside of the lane where dragging begins to scroll
constexpr double kNudgeEnd = 0.7;                // seconds after the last arrow key

Json idList(const std::vector<TrackId>& tracks) {
    Json ids = Json::array();
    for (const TrackId t : tracks) ids.push_back(t.str());
    return ids;
}

bool has(const std::vector<TrackId>& list, TrackId id) { return std::find(list.begin(), list.end(), id) != list.end(); }

// Is a track inside of a group, on any level?
bool isInside(const Project& song, const Track& track, TrackId group) {
    for (TrackId up = track.parent; up;) {
        if (up == group) return true;
        const Track* parent = song.findTrack(up);
        up = parent != nullptr ? parent->parent : TrackId();
    }
    return false;
}

MenuItem checkable(std::string text, bool on, std::function<void()> action) {
    MenuItem m = item(std::move(text), {}, std::move(action));
    m.checked = on;
    return m;
}

}  // namespace

// -------------------------------------------------------------------------------------- selection
TrackId MixerPanel::selectedTrack() const {
    const TrackId id = ui.editor().track;
    if (id && ui.project().findTrack(id) != nullptr) return id;
    return song_->tracks.empty() ? song_->master->id : song_->tracks.front()->id;
}

std::vector<TrackId> MixerPanel::selectedTracks(bool withMaster) const {
    std::vector<TrackId> tracks;
    for (const TrackId id : ui.editor().selectedTracks())
        if (ui.project().trackIndex(id) >= 0 || (withMaster && id == song_->master->id)) tracks.push_back(id);
    return tracks;
}

std::vector<TrackId> MixerPanel::meant(TrackId track) const {
    if (!ui.editor().isSelected(track)) return {track};
    auto tracks = selectedTracks(true);
    if (tracks.empty()) tracks.push_back(track);
    return tracks;
}

void MixerPanel::select(TrackId track, juce::ModifierKeys mods) {
    shownTrack_ = track;                         // the user has it under the pointer: nothing needs to scroll
    rangeEnd_ = track;
    ui::selectTrack(ui, track, mods);
    if (!mods.isAnyModifierKeyDown()) {
        ui.editor().device = {};
        ui.editor().notify();
    }
}

void MixerPanel::pressed(TrackId track) {
    if (!hasFocus()) takeFocus();
    if (!ui.editor().isSelected(track)) select(track);
}

void MixerPanel::clicked(TrackId track, juce::ModifierKeys mods) {
    if (!hasFocus()) takeFocus();
    select(track, mods);
}

void MixerPanel::moveSelection(int direction, bool extend) {
    std::vector<TrackId> order;
    for (const auto& ch : channels_)
        if (!ch->hidden && !ch->ghost) order.push_back(ch->id);
    order.push_back(song_->master->id);
    const TrackId from = extend && rangeEnd_ && ui.editor().isSelected(rangeEnd_) ? rangeEnd_ : ui.editor().track;
    const auto at = std::find(order.begin(), order.end(), from);
    const int last = static_cast<int>(order.size()) - (extend ? 2 : 1);      // the master is never part of a range
    const int next = at == order.end() ? 0 : std::clamp(static_cast<int>(at - order.begin()) + direction, 0, std::max(0, last));
    const TrackId id = order[static_cast<std::size_t>(next)];
    if (extend) {
        ui::selectTrack(ui, id, juce::ModifierKeys(juce::ModifierKeys::shiftModifier));
        rangeEnd_ = id;
    } else {
        select(id);
    }
    reveal(id, true);
}

void MixerPanel::reveal(TrackId track, bool smooth) {
    const Channel* ch = find(track);
    if (ch == nullptr || ch->hidden) return;
    scroller_.reveal(static_cast<double>(ch->x.target()), static_cast<double>(ch->x.target() + ch->width.target()), 24.0, smooth && !ui.reducedMotion);
    bar_.wake();
}

void MixerPanel::scrollTo(double position, bool smooth) {
    scroller_.moveTo(position, smooth && !ui.reducedMotion);
    requestFrame();
}

// ------------------------------------------------------------------------------------------- strips
MeterReading MixerPanel::level(TrackId track) {
    if (levels) return levels(track);
    return track == song_->master->id ? ui.engine().masterMeter() : ui.engine().meter(track);
}

void MixerPanel::resetAllPeaks() {
    for (const auto& ch : channels_) {
        ch->peaks.reset();
        if (ch->strip != nullptr) ch->strip->meter().reset();
    }
    master_->meter().reset();
    info_.restart();
    requestFrame();
}

void MixerPanel::openDevice(TrackId track, DeviceId device) {
    if (ui.editor().track != track) select(track);
    ui.editor().device = device;
    ui.editor().notify();
    // A plug-in has a window of its own, and the mixer stays where it is.
    if (const Device* d = device ? ui.project().findDevice(device) : nullptr; d != nullptr && d->isPlugin() && ui.window.onPluginWindow) ui.window.showPlugin(device);
    else ui.run("ui_show", {{"panel", "devices"}});
}

void MixerPanel::toggle(Switch what, TrackId track, bool on, juce::ModifierKeys mods) {
    if (!hasFocus()) takeFocus();
    const char* command = what == Switch::mute ? "track_mute" : what == Switch::solo ? "track_solo" : "track_arm";
    if (mods.isCommandDown()) {
        // Only this one. When it is the only one already, the same click ends it.
        const auto state = [what](const Track& t) { return what == Switch::mute ? t.mute : what == Switch::solo ? t.solo : t.armed; };
        const auto& tracks = ui.project().tracks;
        const bool alone = std::all_of(tracks.begin(), tracks.end(), [&](const auto& t) { return state(*t) == (t->id == track); });
        ui.run(command, {{"track", track.str()}, {"on", !alone}, {"exclusive", true}});
    } else {
        std::vector<TrackId> tracks = meant(track);
        tracks.erase(std::remove_if(tracks.begin(), tracks.end(), [&](TrackId id) {
            const Track* t = ui.project().findTrack(id);
            return t == nullptr || t->type == TrackType::master || (what == Switch::arm && t->type != TrackType::instrument && t->type != TrackType::audio);
        }), tracks.end());
        if (!tracks.empty()) ui.run(command, {{"track", idList(tracks)}, {"on", on}});
    }
    // The button has switched itself; when the song did not follow it goes back.
    stale_ = everything_ = true;
    requestFrame();
}

void MixerPanel::nudgeVolume(double by) {
    const auto tracks = selectedTracks(true);
    if (tracks.empty()) return;
    ui.edit(ui.tr("Volume", "音量"), "mixer.nudge", [&](Project& p) {
        for (const TrackId id : tracks)
            if (Track* t = p.editTrack(id)) {
                // Silence is right below the first level that one can hear.
                const double from = t->volumeDb <= kFirstLevel ? (by > 0.0 ? kFirstLevel - by : kSilenceDb) : t->volumeDb, to = std::round((from + by) * 100.0) / 100.0;
                t->volumeDb = to < kFirstLevel ? kSilenceDb : std::min(to, kTopDb);
            }
    });
    nudgeEnds_ = kNudgeEnd;
    if (Strip* s = strip(selectedTrack()); s != nullptr && s->isVisible() && ui.overlay != nullptr) {
        const double now = ui.project().findTrack(s->track())->volumeDb;
        const StripFader& f = s->fader();
        ui.overlay->showValue(s->fader(), {f.centreX() - Fader::kHandleWidth / 2.0f, f.yOf(now) - Fader::kHandleHeight / 2.0f, Fader::kHandleWidth, Fader::kHandleHeight}, levelText(now, true));
    }
    requestFrame();
}

// ------------------------------------------------------------------------------------ whole settings
void MixerPanel::copySettings(TrackId from) {
    const Track* track = ui.project().findTrack(from);
    if (track == nullptr) return;
    copied_ = std::make_shared<const Track>(*track);
    if (ui.overlay != nullptr) ui.overlay->toast(ui.tr("Copied the settings of ", "已复制通道设置：") + track->name);
}

void MixerPanel::pasteSettings(const std::vector<TrackId>& to) {
    if (copied_ == nullptr || to.empty()) return;
    const edit::RoleOf role = [this](const Device& d) {
        const DeviceKind kind = roleOf(ui, d);
        return kind == DeviceKind::instrument ? edit::DeviceRole::instrument : kind == DeviceKind::noteEffect ? edit::DeviceRole::noteEffect : edit::DeviceRole::audioEffect;
    };
    ui.edit(ui.tr("Paste channel settings", "粘贴通道设置"), {}, [&](Project& p) {
        for (const TrackId id : to) {
            Track* t = p.editTrack(id);
            if (t == nullptr) continue;
            t->volumeDb = copied_->volumeDb;
            t->pan = copied_->pan;
            t->sends.clear();
            if (t->type != TrackType::master)
                for (const Send& s : copied_->sends)
                    if (edit::canSendTo(p, id, s.target)) (void)edit::setSend(p, id, s);
            // The effects are replaced; instrument and note effects belong to the notes, not to the mix.
            std::vector<DeviceId> old;
            for (const auto& d : p.findTrack(id)->devices)
                if (role(*d) == edit::DeviceRole::audioEffect) old.push_back(d->id);
            for (const DeviceId d : old) (void)edit::removeDevice(p, d);
            for (const auto& d : copied_->devices)
                if (role(*d) == edit::DeviceRole::audioEffect) (void)edit::addDevice(p, id, *d, role);
        }
    });
}

void MixerPanel::resetMix(const std::vector<TrackId>& tracks) {
    ui.edit(ui.tr("Reset volume, pan and sends", "复位音量、声像和发送"), {}, [&](Project& p) {
        for (const TrackId id : tracks)
            if (Track* t = p.editTrack(id)) {
                t->volumeDb = 0.0;
                t->pan = 0.0;
                t->sends.clear();
            }
    });
}

void MixerPanel::removeTracks(const std::vector<TrackId>& tracks) {
    if (tracks.empty()) return;
    const Track* first = ui.project().findTrack(tracks.front());
    const std::string what = tracks.size() == 1 && first != nullptr ? first->name : std::to_string(tracks.size()) + ui.tr(" tracks", " 条轨道");
    if (!ui.run("track_remove", {{"track", idList(tracks)}}) || ui.overlay == nullptr) return;
    UiContext* u = &ui;
    ui.overlay->toast(ui.tr("Deleted ", "已删除 ") + what, Overlay::Tone::info, ui.tr("Undo", "撤销"), [u] { u->run("edit_undo"); });
}

// ------------------------------------------------------------------------------------------- menus
void MixerPanel::showMenu(TrackId track, View& owner, float x, float y) {
    if (ui.overlay == nullptr) return;
    pressed(track);
    const Track* t = ui.project().findTrack(track);
    if (t == nullptr) return;
    const auto tracks = meant(track);
    const juce::Component::SafePointer<MixerPanel> self(this);
    const auto mine = [&](const char* text, const char* zh, const char* icon, std::function<void(MixerPanel&)> action) {
        return item(ui.tr(text, zh), icon, [self, action = std::move(action)] { if (self != nullptr) action(*self); });
    };
    std::vector<MenuItem> own;
    if (t->type != TrackType::master && t->type != TrackType::fxReturn) own.push_back(submenu(ui.tr("Output", "输出"), "arrow-right", outputItems(*t)));
    if (t->type != TrackType::master) own.push_back(submenu(ui.tr("Add return", "添加返回轨"), "arrow-elbow-down-right", {
        commandItem(ui, "track_add", {{"type", "return"}, {"name", ui.tr("Reverb", "混响")}, {"sound", "reverb"}}, {}, ui.tr("With reverb", "带混响")),
        commandItem(ui, "track_add", {{"type", "return"}, {"name", ui.tr("Delay", "延迟")}, {"sound", "delay"}}, {}, ui.tr("With delay", "带延迟")),
        commandItem(ui, "track_add", {{"type", "return"}}, {}, ui.tr("Empty", "空的")),
    }));
    own.push_back(mine("Copy channel settings", "复制通道设置", "copy", [track](MixerPanel& m) { m.copySettings(track); }));
    own.back().shortcut = shortcuts(ui).text("edit.copy");
    own.push_back(mine("Paste channel settings", "粘贴通道设置", "clipboard", [tracks](MixerPanel& m) { m.pasteSettings(tracks); }));
    own.back().shortcut = shortcuts(ui).text("edit.paste");
    own.back().enabled = canPaste();
    own.push_back(mine("Reset volume, pan and sends", "复位音量、声像和发送", "arrow-counter-clockwise", [tracks](MixerPanel& m) { m.resetMix(tracks); }));

    // They go behind the first part of the menu that every track has.
    std::vector<MenuItem> items = trackMenu(ui, track);
    for (auto& m : items)
        if (m.icon == "pencil-simple") m.action = [self, track] { if (Strip* s = self != nullptr ? self->strip(track) : nullptr) s->rename(); };       // right in the strip
    const auto line = std::find_if(items.begin(), items.end(), [](const MenuItem& m) { return m.separator; });
    own.insert(own.begin(), MenuItem::line());
    items.insert(line, std::make_move_iterator(own.begin()), std::make_move_iterator(own.end()));
    ui.overlay->showContextMenu(std::move(items), owner, x, y);
}

// In Bitlody a track plays into its group or into the master, so its output is the group it belongs to.
std::vector<MenuItem> MixerPanel::outputItems(const Track& track) {
    UiContext* u = &ui;
    const auto tracks = meant(track.id);
    std::vector<MenuItem> items;
    const auto choose = [&](std::string text, TrackId group) {
        items.push_back(item(std::move(text), {}, [u, tracks, group] { u->run("track_set", {{"track", idList(tracks)}, {"group", group ? group.str() : std::string("none")}}); }));
        items.back().checked = track.parent == group;
    };
    choose(ui.tr("Master", "主输出"), {});
    if (track.type == TrackType::fxReturn) return items;     // returns always play into the master
    for (const auto& g : ui.project().tracks) {
        if (g->type != TrackType::group || has(tracks, g->id)) continue;
        if (std::any_of(tracks.begin(), tracks.end(), [&](TrackId id) { return isInside(ui.project(), *g, id); })) continue;      // a group in itself
        choose(g->name, g->id);
        items.back().swatch = theme().track(g->color).base;
    }
    items.push_back(MenuItem::line());
    items.push_back(commandItem(ui, "track_group", {{"track", idList(tracks)}}, "folder-plus", ui.tr("New group", "新建编组")));
    return items;
}

void MixerPanel::showOutputs(TrackId track, View& owner) {
    if (ui.overlay == nullptr) return;
    pressed(track);
    if (const Track* t = ui.project().findTrack(track)) ui.overlay->showMenu(outputItems(*t), owner, owner.area());
}

std::vector<MenuItem> MixerPanel::viewMenu() {
    const juce::Component::SafePointer<MixerPanel> self(this);
    const auto width = [&](const char* text, const char* zh, Width w) { return checkable(ui.tr(text, zh), width_ == w, [self, w] { if (self != nullptr) self->setWidth(w); }); };
    const auto part = [&](const char* text, const char* zh, bool Parts::* which) {
        return checkable(ui.tr(text, zh), parts_.*which, [self, which] {
            if (self == nullptr) return;
            Parts p = self->parts_;
            p.*which = !(p.*which);
            self->setParts(p);
        });
    };
    std::vector<MenuItem> items{
        width("Strips as wide as there is room", "通道宽度自动", Width::automatic), width("Narrow", "窄", Width::narrow), width("Normal", "标准", Width::normal), width("Wide", "宽", Width::wide),
        MenuItem::line(),
        part("Devices", "设备", &Parts::devices), part("Sends", "发送", &Parts::sends), part("Pan", "声像", &Parts::pan), part("Output", "输出", &Parts::output),
        checkable(ui.tr("Spectrum and loudness", "频谱和响度"), analysis_, [self] { if (self != nullptr) self->setAnalysis(!self->analysis_); }),
        MenuItem::line(),
        item(ui.tr("Reset all peaks", "清除所有峰值"), "arrow-counter-clockwise", [self] { if (self != nullptr) self->resetAllPeaks(); }),
        commandItem(ui, "track_unmute_all", Json::object(), {}, ui.tr("Unmute all", "取消所有静音")),
        commandItem(ui, "track_unsolo_all", Json::object(), {}, ui.tr("End all solos", "取消所有独奏")),
    };
    items[items.size() - 2].enabled = anyMuted();
    items[items.size() - 1].enabled = anySoloed();
    return items;
}

// ------------------------------------------------------------------------------------------- view
void MixerPanel::saveView() const {
    Json hidden = Json::array();
    if (!parts_.devices) hidden.push_back("devices");
    if (!parts_.sends) hidden.push_back("sends");
    if (!parts_.pan) hidden.push_back("pan");
    if (!parts_.output) hidden.push_back("output");
    if (!analysis_) hidden.push_back("analysis");
    auto& settings = ui.session.settings();
    settings.set("mixer.hidden", hidden);
    settings.set("mixer.width", width_ == Width::narrow ? "narrow" : width_ == Width::normal ? "normal" : width_ == Width::wide ? "wide" : "auto");
}

void MixerPanel::setWidth(Width width) {
    if (width_ == width) return;
    width_ = width;
    saveView();
    updateLayout();
    layOut(!ui.reducedMotion);
    if (const Channel* ch = find(ui.editor().track); ch != nullptr) reveal(ch->id, true);
}

void MixerPanel::setParts(Parts parts) {
    if (parts_ == parts) return;
    parts_ = parts;
    saveView();
    updateLayout();
    layOut(!ui.reducedMotion);
}

void MixerPanel::setAnalysis(bool shown) {
    if (analysis_ == shown) return;
    analysis_ = shown;
    saveView();
    updateLayout();
    layOut(!ui.reducedMotion);
}

// ----------------------------------------------------------------------------------- moving strips
void MixerPanel::headerDragged(Strip& strip, const juce::MouseEvent& e) {
    const float pointer = static_cast<float>(strip.getX()) + mouseX(e);
    if (!reorder_) {
        Channel* const held = find(strip.track());
        if (held == nullptr) return;
        Reorder r;
        r.returns = held->track->type == TrackType::fxReturn;
        // Together with the other selected ones of its kind. Members of a dragged group go with it.
        for (const TrackId id : meant(strip.track()))
            if (const Track* t = song_->findTrack(id); t != nullptr && t->type != TrackType::master && (t->type == TrackType::fxReturn) == r.returns) r.tracks.push_back(id);
        const auto all = r.tracks;
        r.tracks.erase(std::remove_if(r.tracks.begin(), r.tracks.end(), [&](TrackId id) { return std::any_of(all.begin(), all.end(), [&](TrackId other) { return isInside(*song_, *song_->findTrack(id), other); }); }), r.tracks.end());
        blockWidth_ = 0.0f;
        float left = 0.0f;
        const Channel* last = nullptr;
        for (const auto& ch : channels_) {
            ch->dragged = !ch->ghost && (has(r.tracks, ch->id) || std::any_of(r.tracks.begin(), r.tracks.end(), [&](TrackId id) { return isInside(*song_, *ch->track, id); }));
            if (!ch->dragged) continue;
            if (ch.get() == held) left = blockWidth_;
            if (!ch->hidden) blockWidth_ += static_cast<float>(layout_.width) + kGap;
            last = ch.get();
            if (ch->strip != nullptr) {
                ch->strip->toFront(false);
                ch->strip->setLifted(true);
            }
        }
        r.grab = left + e.mouseDownPosition.x;
        r.start = pointer;
        // It starts where it is: in front of what comes behind it.
        const auto next = std::find_if(channels_.begin(), channels_.end(), [&](const auto& ch) { return ch.get() == last; });
        for (auto it = next; it != channels_.end(); ++it)
            if (!(*it)->dragged && !(*it)->ghost) {
                r.before = (*it)->id;
                break;
            }
        r.parent = held->track->parent;
        reorder_ = std::move(r);
    }
    reorder_->pointer = pointer;
    updateReorder();
}

void MixerPanel::updateReorder() {
    if (!reorder_) return;
    const float left = reorder_->pointer - reorder_->grab + static_cast<float>(scroller_.position());
    layOut(true);                                // finds the places
    const Stop* best = nullptr;
    for (const Stop& s : stops_)
        if (best == nullptr || std::abs(s.place - left) < std::abs(best->place - left)) best = &s;
    if (best != nullptr && !(best->before == reorder_->before && best->parent == reorder_->parent)) {
        reorder_->before = best->before;
        reorder_->parent = best->parent;
        layOut(true);
    }
    // What is in the hand follows the pointer without delay.
    float x = left;
    for (const auto& ch : channels_) {
        if (!ch->dragged) continue;
        ch->x.snap(x);
        if (!ch->hidden) x += static_cast<float>(layout_.width) + kGap;
    }
    requestFrame();
}

void MixerPanel::headerReleased(Strip&, bool commit) { finishReorder(commit); }

void MixerPanel::finishReorder(bool commit) {
    if (!reorder_) return;
    const Reorder r = *std::exchange(reorder_, std::nullopt);
    for (const auto& ch : channels_) {
        ch->dragged = false;
        if (ch->strip != nullptr) ch->strip->setLifted(false);
    }
    if (commit) {
        const std::string label = r.tracks.size() > 1 ? ui.tr("Move tracks", "移动轨道") : ui.tr("Move track", "移动轨道");
        std::vector<TrackId> before, after;
        for (const auto& t : ui.project().tracks) before.push_back(t->id);
        Project result = ui.project();
        const auto moved = edit::moveTracks(result, r.tracks, r.before ? result.trackIndex(r.before) : -1, r.parent);
        for (const auto& t : result.tracks) after.push_back(t->id);
        const bool same = before == after && std::all_of(r.tracks.begin(), r.tracks.end(), [&](TrackId id) { const Track *a = ui.project().findTrack(id), *b = result.findTrack(id); return a != nullptr && b != nullptr && a->parent == b->parent; });
        if (!moved && ui.overlay != nullptr) ui.overlay->toast(errorText(moved.error(), ui.chinese), Overlay::Tone::error);
        if (moved && !same) ui.edit(label, {}, [&](Project& p) { (void)edit::moveTracks(p, r.tracks, r.before ? p.trackIndex(r.before) : -1, r.parent); });
    }
    layOut(!ui.reducedMotion);
    stale_ = true;
    requestFrame();
}

bool MixerPanel::cancelDrag() {
    auto* const held = dynamic_cast<Cancellable*>(ui.pressed.getComponent());
    return held != nullptr && held->cancelDrag();
}

// Scrolls while something is held at an edge of the lane, faster the further it is outside.
void MixerPanel::autoScroll(double dt) {
    std::optional<gfx::Point> pointer = over_;
    if (reorder_ && std::abs(reorder_->pointer - reorder_->start) >= 4.0f) pointer = gfx::Point{reorder_->pointer, 0.0f};
    if (!pointer || !scroller_.canScroll()) return;
    const float right = static_cast<float>(lane_->getWidth());
    const float deep = pointer->x < kEdge ? kEdge - pointer->x : pointer->x > right - kEdge ? pointer->x - (right - kEdge) : 0.0f;
    if (deep <= 0.0f) return;
    const double speed = 60.0 + 840.0 * std::min(1.0, static_cast<double>(deep) / 80.0), before = scroller_.position();
    scroller_.moveBy((pointer->x < kEdge ? -speed : speed) * dt, false);
    if (scroller_.position() == before) return;
    bar_.wake();
    requestFrame();
    if (reorder_ || ui.overlay == nullptr || ui.overlay->dragging() == nullptr) return;
    // Another strip has come under the pointer, which itself has not moved.
    placeStrips();
    const RectF lane = lane_->areaIn(*ui.overlay);
    ui.overlay->dragMoved(lane.x + pointer->x, lane.y + pointer->y);
}

// ------------------------------------------------------------------------------------------- drops
void MixerPanel::draggedOver(Strip& strip, std::optional<gfx::Point> at) {
    if (&strip == master_.get()) return;
    if (at) {
        over_ = gfx::Point{static_cast<float>(strip.getX()) + at->x, static_cast<float>(strip.getY()) + at->y};
        overStrip_ = &strip;
    } else if (overStrip_ == &strip) {
        over_.reset();
        overStrip_ = nullptr;
    }
    requestFrame();
}

bool MixerPanel::canDrop(const DragItem& item, float x, float y) {
    over_ = gfx::Point{x - static_cast<float>(lane_->getX()), y - static_cast<float>(lane_->getY())};
    overStrip_ = nullptr;
    dropping_ = canDropAsNewTrack(ui, item);
    requestFrame();
    return dropping_;
}

void MixerPanel::dragLeft() {
    dropping_ = false;
    if (overStrip_ == nullptr) over_.reset();                // otherwise it is over a strip now
    requestFrame();
}

void MixerPanel::drop(const DragItem& item, float, float) {
    dragLeft();
    dropAsNewTrack(ui, item, {}, static_cast<Tick>(ui.engine().transport().tick));
}

// ------------------------------------------------------------------------------------------- input
void MixerPanel::mouseDown(const juce::MouseEvent& e) {
    Control::finishTyping(ui);
    if (!hasFocus()) takeFocus();
    if (!e.mods.isPopupMenu() || ui.overlay == nullptr) return;
    std::vector<MenuItem> items = viewMenu();
    items.insert(items.begin(), {submenu(ui.tr("Add track", "添加轨道"), "plus", addTrackMenu(ui)), MenuItem::line()});
    ui.overlay->showContextMenu(std::move(items), *this, mouseX(e), mouseY(e));
}

void MixerPanel::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    if (e.mods.isCommandDown() || e.mods.isCtrlDown()) {
        // As everywhere: the wheel with this key zooms.
        if (wheel.isInertial || wheel.isSmooth) return;
        const float notches = wheelNotches(wheel);
        const int now = layout_.size == StripWidth::narrow ? 0 : layout_.size == StripWidth::normal ? 1 : 2, next = std::clamp(now + (notches > 0.0f ? 1 : -1), 0, 2);
        if (next != now) setWidth(next == 0 ? Width::narrow : next == 1 ? Width::normal : Width::wide);
        return;
    }
    // Up and down scroll sideways too: there is no other direction here.
    const float delta = std::abs(wheel.deltaX) > std::abs(wheel.deltaY) ? wheel.deltaX : wheel.deltaY, distance = wheelDistance(delta, wheel);
    if (distance == 0.0f || !scroller_.canScroll()) {
        View::mouseWheelMove(e, wheel);
        return;
    }
    scroller_.moveBy(-static_cast<double>(distance), !wheel.isSmooth && !ui.reducedMotion);
    bar_.wake();
    requestFrame();
}

bool MixerPanel::keyPressed(const juce::KeyPress& key) {
    if (key.isKeyCode(juce::KeyPress::escapeKey) && cancelDrag()) return true;
    if (runShortcut(ui, key, scope::mixer)) return true;
    const auto mods = key.getModifiers();
    if (mods.isCommandDown() || mods.isCtrlDown() || mods.isAltDown()) return false;
    const double step = mods.isShiftDown() ? 0.1 : 0.5;
    if (key.isKeyCode(juce::KeyPress::leftKey)) moveSelection(-1, mods.isShiftDown());
    else if (key.isKeyCode(juce::KeyPress::rightKey)) moveSelection(1, mods.isShiftDown());
    else if (key.isKeyCode(juce::KeyPress::upKey)) nudgeVolume(step);
    else if (key.isKeyCode(juce::KeyPress::downKey)) nudgeVolume(-step);
    else if (key.isKeyCode(juce::KeyPress::pageUpKey)) scrollTo(scroller_.target() - 0.8 * scroller_.view(), true);
    else if (key.isKeyCode(juce::KeyPress::pageDownKey)) scrollTo(scroller_.target() + 0.8 * scroller_.view(), true);
    else if (key.isKeyCode(juce::KeyPress::returnKey)) openDevice(selectedTrack(), {});
    else return false;
    return true;
}

std::function<void()> MixerPanel::actionFor(const std::string& id) {
    const auto tracks = selectedTracks();
    const auto run = [this, &tracks](const char* command) -> std::function<void()> {
        if (tracks.empty()) return {};
        return [this, command, ids = idList(tracks)] { ui.run(command, {{"track", ids}}); };
    };
    const auto flip = [&](Switch what, bool Track::* state) -> std::function<void()> {
        const Track* t = tracks.empty() ? nullptr : ui.project().findTrack(has(tracks, ui.editor().track) ? ui.editor().track : tracks.front());
        if (t == nullptr) return {};
        return [this, what, track = t->id, on = !(t->*state)] { toggle(what, track, on, {}); };
    };
    if (id == "track.mute") return flip(Switch::mute, &Track::mute);
    if (id == "track.solo") return flip(Switch::solo, &Track::solo);
    if (id == "track.arm") return flip(Switch::arm, &Track::armed);
    if (id == "track.group") return run("track_group");
    if (id == "track.ungroup") return run("track_ungroup");
    if (id == "edit.duplicate") return run("track_duplicate");
    if (id == "track.remove" || id == "edit.delete") return tracks.empty() ? std::function<void()>() : [this, tracks] { removeTracks(tracks); };
    if (id == "edit.copy") return [this] { copySettings(selectedTrack()); };
    if (id == "edit.paste") return canPaste() && !selectedTracks(true).empty() ? [this] { pasteSettings(selectedTracks(true)); } : std::function<void()>();
    if (id == "edit.rename" && !tracks.empty())
        return [this] {
            const TrackId track = selectedTrack();
            reveal(track, false);
            placeStrips();                       // it may have been out of view until now
            if (Strip* s = strip(track); s != nullptr && !s->isMaster()) s->rename();
        };
    if (id == "edit.select_all" && !channels_.empty())
        return [this] {
            auto& e = ui.editor();
            e.tracks.clear();
            for (const auto& t : ui.project().tracks) e.tracks.push_back(t->id);
            if (ui.project().trackIndex(e.track) < 0) e.track = shownTrack_ = e.tracks.front();
            e.notify();
        };
    if (id == "edit.select_none" && ui.editor().tracks.size() > 1)
        return [this] {
            ui.editor().tracks.clear();          // the last clicked one stays: its devices are on show
            ui.editor().notify();
        };
    if (id == "menu.context")
        return [this] {
            const TrackId track = selectedTrack();
            reveal(track, false);
            placeStrips();
            if (Strip* s = strip(track)) showMenu(track, *s, 20.0f, 24.0f);
        };
    return {};
}

std::string MixerPanel::hintText() {
    return ui.tr("Mixer · Wheel scrolls · Arrow keys change track and level · Right-click for the view", "混音台 · 滚轮左右滚动 · 方向键换通道、改音量 · 右键设置显示内容");
}

// ----------------------------------------------------------------------------------------- "show me"
std::optional<RectF> MixerPanel::locate(TrackId track, ClipId clip, DeviceId device, bool scrollThere) {
    if (stale_) sync();
    const Track* owner = nullptr;
    if (device) ui.project().findDevice(device, &owner);
    else if (clip) ui.project().findClip(clip, &owner);
    const TrackId id = owner != nullptr ? owner->id : track;
    const auto within = [&](const Strip* s, RectF whole) {
        const RectF row = s != nullptr && device ? s->deviceArea(device) : RectF{};
        return row.empty() ? whole : row.moved(whole.x, whole.y);
    };
    if (id == song_->master->id) return within(master_.get(), master_->areaIn(*this));
    Channel* ch = find(id);
    if (ch == nullptr) return std::nullopt;
    if (ch->hidden) {
        if (!scrollThere) return std::nullopt;
        // Inside of folded groups: they open.
        for (TrackId up = ch->track->parent; up;) {
            const Channel* group = find(up);
            if (group == nullptr) break;
            if (group->track->folded) ui.run("track_view", {{"track", up.str()}, {"folded", false}});
            up = group->track->parent;
        }
        sync();
        ch = find(id);
        if (ch == nullptr || ch->hidden) return std::nullopt;
    }
    if (scrollThere) reveal(id, true);
    const auto left = ch->x.target() - static_cast<float>(scrollThere ? scroller_.target() : scroller_.position());
    const RectF whole{static_cast<float>(lane_->getX()) + left, static_cast<float>(options_.getY()), static_cast<float>(layout_.width), static_cast<float>(layout_.height)};
    if (whole.right() <= static_cast<float>(lane_->getX()) || whole.x >= static_cast<float>(lane_->getRight())) return std::nullopt;
    if (ch->strip == nullptr && scrollThere) makeStrip(*ch);
    return within(ch->strip.get(), whole);
}

}  // namespace bitlody::ui::mixer
