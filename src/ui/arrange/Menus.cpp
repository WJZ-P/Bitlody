// The context menus of the arrangement. What tracks and clips have in common everywhere comes from song/SongMenus.h.
#include "core/Edit.h"
#include "engine/Engine.h"
#include "ui/arrange/ArrangementView.h"
#include "ui/arrange/ParamPicker.h"
#include "ui/song/DragItems.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

namespace bitlody::ui::arrange {

namespace {

// In front of the last part of a menu, where things are deleted.
void insertBeforeEnd(std::vector<MenuItem>& items, std::vector<MenuItem> more) {
    if (more.empty()) return;
    const auto last = std::find_if(items.rbegin(), items.rend(), [](const MenuItem& i) { return i.separator; });
    const auto at = last == items.rend() ? items.end() : std::prev(last.base());
    more.insert(more.begin(), MenuItem::line());
    items.insert(at, std::make_move_iterator(more.begin()), std::make_move_iterator(more.end()));
}

MenuItem ticked(MenuItem item, bool on) {
    item.checked = on;
    return item;
}

}  // namespace

// ------------------------------------------------------------------------------------------ tracks
MenuItem ArrangementView::inputMenu(const Track& track, const Json& target) {
    std::vector<MenuItem> items;
    const auto choose = [&](std::string text, Json params, bool on) {
        params["track"] = target;
        items.push_back(ticked(commandItem(ui, "track_input", std::move(params), {}, std::move(text)), on));
    };
    if (track.type == TrackType::instrument) {
        choose(ui.tr("All MIDI inputs", "所有 MIDI 输入"), {{"midi_input", ""}}, track.midiInput.empty());
        for (const auto& input : ui.engine().midi().inputs()) choose(input.name, {{"midi_input", input.name}}, track.midiInput == input.name);
        std::vector<MenuItem> channels;
        std::swap(items, channels);
        choose(ui.tr("All channels", "所有通道"), {{"midi_channel", 0}}, track.midiChannel == 0);
        for (int i = 1; i <= 16; ++i) choose(ui.tr("Channel ", "通道 ") + std::to_string(i), {{"midi_channel", i}}, track.midiChannel == i);
        std::swap(items, channels);
        items.push_back(MenuItem::line());
        items.push_back(submenu(ui.tr("Channel", "通道"), {}, std::move(channels)));
    } else {
        const auto* device = ui.engine().audioDevices().getCurrentAudioDevice();
        const juce::StringArray names = device != nullptr ? const_cast<juce::AudioIODevice*>(device)->getInputChannelNames() : juce::StringArray();
        for (int i = 0; i < names.size(); ++i) choose(std::to_string(i + 1) + " · " + names[i].toStdString(), {{"audio_input", i + 1}, {"stereo", false}}, !track.audioStereo && track.audioInput == i);
        if (names.size() > 1) items.push_back(MenuItem::line());
        for (int i = 0; i + 1 < names.size(); i += 2)
            choose(std::to_string(i + 1) + "+" + std::to_string(i + 2) + " · " + ui.tr("stereo", "立体声"), {{"audio_input", i + 1}, {"stereo", true}}, track.audioStereo && track.audioInput == i);
        if (items.empty()) {
            UiContext* u = &ui;
            items.push_back(item(ui.tr("No audio input is open. Audio settings...", "没有打开音频输入，去音频设置…"), "gear-six", [u] { u->window.showSettings("audio"); }));
        }
    }
    return submenu(ui.tr("Input", "输入"), "microphone", std::move(items));
}

MenuItem ArrangementView::monitorMenu(const Track& track, const Json& target) {
    std::vector<MenuItem> items;
    const std::pair<MonitorMode, const char*> modes[] = {{MonitorMode::automatic, ui.tr("Automatic: while armed", "自动：待录时能听到")}, {MonitorMode::on, ui.tr("Always", "始终")}, {MonitorMode::off, ui.tr("Never", "从不")}};
    for (const auto& [mode, text] : modes) items.push_back(ticked(commandItem(ui, "track_input", {{"track", target}, {"monitor", toString(mode)}}, {}, text), track.monitor == mode));
    return submenu(ui.tr("Monitoring", "监听"), "headphones", std::move(items));
}

std::vector<MenuItem> ArrangementView::headerMenu(TrackId id) {
    auto items = trackMenu(ui, id);
    const Track* t = ui.project().findTrack(id);
    if (t == nullptr) return items;
    const Json target = id.str();
    const juce::Component::SafePointer<ArrangementView> self(this);

    std::vector<MenuItem> automation;
    for (const auto& lane : t->automation) {
        const LaneInfo& info = stage_.lanes.of(stage_.index, *t, *lane);
        Json params = {{"track", target}, {"param", lane->target.param}, {"visible", !lane->visible}};
        if (lane->target.device) params["device"] = lane->target.device.str();
        automation.push_back(ticked(commandItem(ui, "automation_lane_set", std::move(params), {}, info.name + (lane->target.device ? " · " + info.detail : std::string())), lane->visible));
    }
    if (!automation.empty()) automation.push_back(MenuItem::line());
    automation.push_back(item(ui.tr("Another parameter...", "其他参数…"), "plus", [self, id] {
        if (self == nullptr) return;
        const Row* row = self->stage_.rows.find(id);
        if (row != nullptr) self->chooseParam(id, {}, self->headers_, self->headers_.areaOf(*row));
    }));
    std::vector<MenuItem> more;
    more.push_back(submenu(ui.tr("Show automation", "显示自动化"), "bezier-curve", std::move(automation)));
    if (t->type == TrackType::instrument || t->type == TrackType::audio) {
        more.push_back(inputMenu(*t, target));
        more.push_back(monitorMenu(*t, target));
    }
    if (t->type == TrackType::group) more.push_back(shortcutItem(ui, "track.fold", t->folded ? "caret-down" : "caret-right"));
    if (t->type == TrackType::master) {
        items.push_back(MenuItem::line());
        for (MenuItem& m : more) items.push_back(std::move(m));
    } else {
        insertBeforeEnd(items, std::move(more));
    }
    return items;
}

void ArrangementView::showHeaderMenu(TrackId track, LaneId lane, View& owner, float x, float y) {
    if (ui.overlay == nullptr) return;
    ui.overlay->showContextMenu(lane ? laneMenu(track, lane, -1, 0) : track ? headerMenu(track) : addTrackMenu(ui), owner, x, y);
}

// --------------------------------------------------------------------------------------- automation
void ArrangementView::chooseParam(TrackId track, LaneId lane, View& owner, RectF anchor) {
    const juce::Component::SafePointer<ArrangementView> self(this);
    const AutomationLane* shown = lane ? ui.project().findLane(lane) : nullptr;
    showParamPicker(ui, owner, anchor, track, lastMoved_, shown != nullptr ? std::optional(shown->target) : std::nullopt, [self, track, lane](const ParamRef& target) {
        if (self == nullptr) return;
        UiContext& u = self->ui;
        const Track* t = u.project().findTrack(track);
        if (t == nullptr) return;
        const AutomationLane* old = lane ? u.project().findLane(lane) : nullptr;
        if (old != nullptr && old->target == target) return;
        Json params = {{"track", track.str()}, {"param", target.param}};
        if (target.device) params["device"] = target.device.str();
        // The row shows another parameter now: the old lane steps back, and goes when there was nothing on it.
        const auto exists = std::find_if(t->automation.begin(), t->automation.end(), [&](const auto& l) { return l->target == target; });
        if (exists != t->automation.end()) {
            params["visible"] = true;
            if (!u.run("automation_lane_set", std::move(params))) return;
        } else if (!u.run("automation_lane_add", std::move(params))) return;
        if (old == nullptr) return;
        (void) u.doc().edit(EditInfo(u.tr("Hide automation", "隐藏自动化"), Actor::user(), {}, false), [lane](Project& p) -> Result<void> {
            if (AutomationLane* l = p.editLane(lane)) l->visible = false;
            return {};
        });
    });
}

void ArrangementView::addPointItems(std::vector<MenuItem>& items, TrackId track, LaneId id, int point) {
    const Track* t = ui.project().findTrack(track);
    const AutomationLane* lane = ui.project().findLane(id);
    if (t == nullptr || lane == nullptr || point < 0 || point >= static_cast<int>(lane->points.size())) return;
    const LaneInfo info = stage_.lanes.of(stage_.index, *t, *lane);
    const AutomationPoint now = lane->points[static_cast<std::size_t>(point)];
    const juce::Component::SafePointer<ArrangementView> self(this);
    UiContext* u = &ui;
    const std::vector<int> chosen = stage_.pointsOf == id && !stage_.points.empty() ? stage_.points : std::vector<int>{point};
    // All chosen points; checked again, because the song may have changed while the menu was open.
    const auto change = [u, id, chosen](const char* english, const char* chinese, const std::function<void(AutomationPoint&)>& fn) {
        (void) u->doc().edit({u->tr(english, chinese)}, [&](Project& p) -> Result<void> {
            AutomationLane* l = p.editLane(id);
            if (l == nullptr) return {};
            for (const int i : chosen)
                if (i < static_cast<int>(l->points.size())) fn(l->points[static_cast<std::size_t>(i)]);
            return {};
        });
    };
    items.push_back(item(ui.tr("Type a value...", "输入数值…"), "keyboard", [u, change, info, now] {
        if (u->overlay == nullptr) return;
        u->overlay->askText(info.name, info.text(now.value, u->chinese), [u, change, info](std::string text) {
            const auto value = info.spec.parse(text);
            if (value) change("Change automation points", "修改自动化点", [&](AutomationPoint& p) { p.value = info.spec.clamp(*value); });
            else u->overlay->toast(u->tr("That is not a value for this parameter", "这个参数不能用这个值"), Overlay::Tone::warning);
        });
    }));
    items.push_back(item(ui.tr("Copy value", "复制值"), "copy", [self, info, now] { if (self != nullptr) self->copiedValue_ = info.normal(now.value); }));
    items.push_back(item(ui.tr("Paste value", "粘贴值"), "clipboard", [self, change, info] {
        if (self != nullptr && self->copiedValue_) change("Change automation points", "修改自动化点", [&](AutomationPoint& p) { p.value = info.value(*self->copiedValue_); });
    }));
    items.back().enabled = copiedValue_.has_value();
    if (!info.isStepped() && point + 1 < static_cast<int>(lane->points.size())) {
        items.push_back(MenuItem::line());
        const auto shape = [&](const char* english, const char* chinese, bool hold, double curve, bool on) {
            items.push_back(ticked(item(ui.tr(english, chinese), {}, [change, hold, curve] {
                change("Shape of the curve", "曲线形状", [&](AutomationPoint& p) {
                    p.hold = hold;
                    p.curve = curve;
                });
            }), on));
        };
        shape("Straight", "直线", false, 0.0, !now.hold && now.curve == 0.0);
        shape("Hold", "保持", true, 0.0, now.hold);
        shape("Starts slowly", "慢进", false, 0.5, !now.hold && now.curve > 0.0);
        shape("Starts fast", "快进", false, -0.5, !now.hold && now.curve < 0.0);
    }
    items.push_back(MenuItem::line());
    items.push_back(item(chosen.size() > 1 ? ui.tr("Delete points", "删除这些点") : ui.tr("Delete point", "删除这个点"), "trash", [self, id, chosen] {
        if (self == nullptr) return;
        self->stage_.pointsOf = id;
        self->stage_.points = chosen;
        self->removePoints();
    }));
    items.back().danger = true;
}

std::vector<MenuItem> ArrangementView::laneMenu(TrackId track, LaneId id, int point, Tick at) {
    std::vector<MenuItem> items;
    const Track* t = ui.project().findTrack(track);
    const AutomationLane* lane = ui.project().findLane(id);
    if (t == nullptr || lane == nullptr) return items;
    addPointItems(items, track, id, point);
    const juce::Component::SafePointer<ArrangementView> self(this);
    const auto run = [&](const char* english, const char* chinese, const char* icon, std::function<void(ArrangementView&)> fn, bool enabled = true) {
        items.push_back(item(ui.tr(english, chinese), icon, [self, fn = std::move(fn)] { if (self != nullptr) fn(*self); }));
        items.back().enabled = enabled;
    };
    Json target = {{"track", track.str()}, {"param", lane->target.param}};
    if (lane->target.device) target["device"] = lane->target.device.str();
    if (!items.empty()) items.push_back(MenuItem::line());
    const bool any = !lane->points.empty();
    if (point < 0) run("Add point here", "在这里加一个点", "plus", [id, at](ArrangementView& v) {
        const Track* owner = nullptr;
        const AutomationLane* l = v.ui.project().findLane(id, &owner);
        if (l == nullptr) return;
        const auto scale = v.stage_.lanes.of(v.stage_.index, *owner, *l).scale();
        (void) v.ui.doc().edit({v.ui.tr("Add automation point", "添加自动化点")}, [&](Project& p) -> Result<void> {
            const auto made = edit::addPointOnCurve(p, id, at, scale);
            if (!made) return made.error();
            return {};
        });
    }, any);
    run("Select all points", "选中所有点", "selection-plus", [id](ArrangementView& v) {
        const AutomationLane* l = v.ui.project().findLane(id);
        if (l == nullptr) return;
        v.stage_.pointsOf = id;
        v.stage_.points.resize(l->points.size());
        for (std::size_t i = 0; i < l->points.size(); ++i) v.stage_.points[i] = static_cast<int>(i);
        v.requestFrame();
    }, any);
    items.push_back(commandItem(ui, "automation_simplify", target, "path", ui.tr("Fewer points for the same curve", "精简点，形状不变")));
    items.back().enabled = lane->points.size() > 2;
    items.push_back(commandItem(ui, "automation_lane_clear", target, "eraser", ui.tr("Clear", "清空")));
    items.back().enabled = any;
    items.push_back(MenuItem::line());
    Json onOff = target;
    onOff["on"] = !lane->enabled;
    items.push_back(ticked(commandItem(ui, "automation_lane_set", std::move(onOff), {}, ui.tr("Automation on", "自动化生效")), lane->enabled));
    run("Show another parameter...", "再显示一个参数…", "bezier-curve", [track](ArrangementView& v) {
        if (const Row* row = v.stage_.rows.find(track)) v.chooseParam(track, {}, v.headers_, v.headers_.areaOf(*row));
    });
    Json hidden = target;
    hidden["visible"] = false;
    items.push_back(commandItem(ui, "automation_lane_set", std::move(hidden), "eye-slash", ui.tr("Hide this lane", "隐藏这一行")));
    if (ui.askAi) {
        UiContext* u = &ui;
        items.push_back(MenuItem::line());
        items.push_back(item(ui.tr("Ask AI about this...", "问 AI…"), "sparkle", [u, track, id] { if (u->askAi) u->askAi({track.str(), id.str()}, {}); }));
    }
    items.push_back(MenuItem::line());
    items.push_back(commandItem(ui, "automation_lane_remove", target, "trash", ui.tr("Delete this automation", "删除这条自动化")));
    items.back().danger = true;
    return items;
}

// ----------------------------------------------------------------------------------------- timeline
void ArrangementView::showTimelineMenu(float x, float y) {
    if (ui.overlay == nullptr) return;
    const Timeline::Target target = timeline_.menuTarget();
    std::vector<MenuItem> items;
    if (target.clip) {
        items = clipMenu(ui, target.clip);
        const Clip* clip = ui.project().findClip(target.clip);
        std::vector<MenuItem> more;
        if (clip != nullptr && clip->type == ClipType::midi) {
            Json ids = Json::array();
            for (const ClipId id : stage_.selectedClips()) ids.push_back(id.str());
            const auto by = [&](int semitones, const char* english, const char* chinese) { return commandItem(ui, "notes_transpose", {{"clip", ids}, {"semitones", semitones}}, {}, ui.tr(english, chinese)); };
            more.push_back(shortcutItem(ui, "edit.quantize", "magnet-straight"));
            more.push_back(submenu(ui.tr("Transpose", "移调"), "arrows-down-up", {by(12, "Octave up", "升八度"), by(1, "Semitone up", "升半音"), by(-1, "Semitone down", "降半音"), by(-12, "Octave down", "降八度")}));
        }
        more.push_back(shortcutItem(ui, "view.zoom_selection", "magnifying-glass-plus"));
        insertBeforeEnd(items, std::move(more));
    } else if (target.lane) {
        items = laneMenu(target.track, target.lane, target.point, target.at);
    } else if (const Track* t = ui.project().findTrack(target.track)) {
        const juce::Component::SafePointer<ArrangementView> self(this);
        UiContext* u = &ui;
        const std::string at = barBeat(ui.project(), target.at);
        const TrackId track = target.track;
        if (t->type == TrackType::instrument) {
            const TempoMap& tempo = stage_.index.tempo();
            const Tick bar = tempo.barStart(tempo.barIndexAt(target.at));
            items.push_back(item(ui.tr("New clip here", "在这里新建片段"), "plus", [self, track, bar] {
                if (self == nullptr) return;
                UiContext& c = self->ui;
                const Track* owner = c.project().findTrack(track);
                if (owner == nullptr) return;
                const auto made = c.doc().editWith<ClipId>({c.tr("New clip", "新建片段")}, [&](Project& p) { return edit::addMidiClip(p, track, bar, self->stage_.index.tempo().barLengthAt(bar) * 4, owner->name); });
                if (!made) return;
                self->stage_.refresh();
                self->stage_.selectOnly(*made);
            }));
        }
        items.push_back(commandItem(ui, "edit_paste", {{"what", "clips"}, {"at", at}}, "clipboard", ui.tr("Paste here", "粘贴到这里")));
        items.push_back(item(ui.tr("Play from here", "从这里播放"), "play", [u, tick = target.at] { u->engine().playFrom(tick); }));
        items.push_back(MenuItem::line());
        items.push_back(shortcutItem(ui, "edit.select_all", "selection-plus"));
        items.push_back(shortcutItem(ui, "view.zoom_all", "arrows-out-simple"));
        items.push_back(MenuItem::line());
        items.push_back(submenu(ui.tr("Track ", "轨道 ") + ("“" + t->name + "”"), trackIcon(*t), headerMenu(track)));
        if (t->type == TrackType::master) {
            items.erase(items.begin());                     // nothing can be pasted there
        }
    } else {
        items = addTrackMenu(ui);
    }
    if (!items.empty()) ui.overlay->showContextMenu(std::move(items), timeline_, x, y);
}

void ArrangementView::openContextMenu() {
    const auto clips = stage_.selectedClips();
    if (area_ == Area::timeline && !clips.empty()) {
        const auto place = stage_.index.find(clips.back());
        const Row* row = stage_.rows.find(place.track->id);
        if (row != nullptr) {
            revealClip(clips.back());
            const RectF r = timeline_.areaOf(*row, place.clip->start, place.clip->end()).intersect(timeline_.area());
            timeline_.targetForKeyboard({place.track->id, place.clip->id, {}, -1, place.clip->start});
            showTimelineMenu(r.x + std::min(16.0f, r.w / 2.0f), r.cy());
            return;
        }
    }
    const TrackId track = ui.editor().track;
    revealTrack(track);
    if (const Row* row = stage_.rows.find(track)) showHeaderMenu(track, {}, headers_, 40.0f, headers_.areaOf(*row).cy());
}

}  // namespace bitlody::ui::arrange
