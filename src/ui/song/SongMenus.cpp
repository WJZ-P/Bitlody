#include "ui/song/SongMenus.h"

#include "devices/Device.h"
#include "engine/Engine.h"
#include "ui/overlay/Shortcuts.h"

#include <algorithm>
#include <utility>

namespace bitlody::ui {

namespace {

template <class AnyId>
Json idList(const std::vector<AnyId>& ids) {
    if (ids.size() == 1) return ids.front().str();
    Json list = Json::array();
    for (const auto id : ids) list.push_back(id.str());
    return list;
}

// The object itself, or the whole selection when it is part of one.
std::vector<TrackId> meant(const UiContext& ui, TrackId id) {
    const auto& e = ui.session.editor();
    return e.isSelected(id) ? e.selectedTracks() : std::vector<TrackId>{id};
}
std::vector<ClipId> meant(const UiContext& ui, ClipId id) {
    const auto& e = ui.session.editor();
    return e.isSelected(id) && !e.clips.empty() ? e.clips : std::vector<ClipId>{id};
}

MenuItem checked(MenuItem item, bool on) {
    item.checked = on;
    return item;
}
MenuItem dangerous(MenuItem item) {
    item.danger = true;
    return item;
}

void addAskAi(UiContext& ui, std::vector<MenuItem>& items, const std::string& id) {
    if (!ui.askAi) return;
    UiContext* u = &ui;
    items.push_back(MenuItem::line());
    items.push_back(item(ui.tr("Ask AI about this...", "问 AI…"), "sparkle", [u, id] { if (u->askAi) u->askAi({id}, {}); }));
}

void askName(UiContext& ui, const std::string& title, const std::string& name, const std::string& command, const char* key, const std::string& id) {
    if (ui.overlay == nullptr) return;
    UiContext* u = &ui;
    const std::string old = name;
    ui.overlay->askText(title, old, [u, command, key = std::string(key), id, old](std::string name) {
        if (!name.empty() && name != old) u->run(command, {{key, id}, {"name", name}});
    });
}

}  // namespace

// ------------------------------------------------------------------------------------------- looks
std::string deviceIcon(const Device& device) {
    const auto* spec = findDeviceSpec(device.type);
    return spec && !spec->icon.empty() ? spec->icon : "plug";
}

std::string deviceKind(const UiContext& ui, const Device& device) {
    if (const auto* spec = findDeviceSpec(device.type)) return ui.tr(spec->name, spec->nameZh);
    return device.plugin.name + (device.plugin.format.empty() ? "" : " · " + device.plugin.format);
}

std::string deviceTrouble(const UiContext& ui, const DeviceStatus& status) {
    if (status.state == DeviceState::ready) return {};
    if (status.state == DeviceState::loading) return ui.tr("loading", "加载中");
    if (!ui.chinese && !status.message.empty()) return status.message;
    return status.state == DeviceState::missing ? ui.tr("not installed", "没有安装") : ui.tr("could not be loaded", "加载失败");
}

const std::string& deviceName(const UiContext& ui, const Device& device) {
    const auto* spec = findDeviceSpec(device.type);
    if (spec == nullptr) return device.name;
    for (const auto& preset : spec->presets)
        if (preset.name == device.name) return ui.tr(preset.name, preset.nameZh);
    return device.name == spec->name ? ui.tr(spec->name, spec->nameZh) : device.name;
}

std::string trackIcon(const Track& track) {
    switch (track.type) {
        case TrackType::audio: return "waveform";
        case TrackType::group: return "folder-simple";
        case TrackType::fxReturn: return "arrow-elbow-down-right";
        case TrackType::master: return "speaker-high";
        case TrackType::instrument: break;
    }
    for (const auto& d : track.devices) {
        const auto* spec = findDeviceSpec(d->type);
        if (spec && spec->kind == DeviceKind::instrument) return deviceIcon(*d);
    }
    return "piano-keys";
}

std::string trackKind(const UiContext& ui, const Track& track) {
    switch (track.type) {
        case TrackType::audio: return ui.tr("Audio track", "音频轨");
        case TrackType::group: return ui.tr("Group", "编组");
        case TrackType::fxReturn: return ui.tr("Return", "返回轨");
        case TrackType::master: return ui.tr("Master", "主输出");
        case TrackType::instrument: break;
    }
    for (const auto& d : track.devices) {
        const auto* spec = findDeviceSpec(d->type);
        if (!spec || spec->kind == DeviceKind::instrument) return deviceKind(ui, *d);
    }
    return ui.tr("Instrument track", "乐器轨");
}

// ------------------------------------------------------------------------------------------- items
MenuItem item(std::string text, std::string icon, std::function<void()> action) {
    MenuItem m;
    m.text = std::move(text);
    m.icon = std::move(icon);
    m.action = std::move(action);
    return m;
}

MenuItem submenu(std::string text, std::string icon, std::vector<MenuItem> items) {
    MenuItem m;
    m.text = std::move(text);
    m.icon = std::move(icon);
    m.submenu = std::move(items);
    return m;
}

namespace {

// The key does to the selection what the menu item does to its target. Other parameters make another action of it.
std::string keyFor(UiContext& ui, const std::string& command, Json params) {
    if (ui.overlay == nullptr) return {};
    if (params.is_object())
        for (const char* which : {"track", "clip", "device", "notes", "lane", "on"}) params.erase(which);
    return shortcuts(ui).textForCommand(command, params);
}

}  // namespace

MenuItem commandItem(UiContext& ui, const std::string& name, Json params, std::string icon, std::string text) {
    const Command* command = ui.session.commands().find(name);
    if (text.empty()) text = command ? ui.tr(command->title, command->titleZh) : name;
    UiContext* u = &ui;
    MenuItem m = item(std::move(text), std::move(icon), [u, name, params] { u->run(name, params); });
    m.shortcut = keyFor(ui, name, params);
    m.enabled = command != nullptr;
    return m;
}

MenuItem colorItem(UiContext& ui, int current, std::function<void(int)> choose) {
    static constexpr std::pair<const char*, const char*> kNames[16] = {
        {"Red", "红"}, {"Orange", "橙"}, {"Yellow", "黄"}, {"Lime", "黄绿"}, {"Green", "绿"}, {"Teal", "青绿"}, {"Cyan", "青"}, {"Blue", "蓝"},
        {"Indigo", "靛"}, {"Violet", "紫"}, {"Magenta", "洋红"}, {"Pink", "粉"}, {"Rose", "玫红"}, {"Brown", "棕"}, {"Grey", "灰"}, {"White", "白"}};
    std::vector<MenuItem> items;
    for (int i = 0; i < 16; ++i) {
        MenuItem m = item(ui.tr(kNames[i].first, kNames[i].second), {}, [choose, i] { choose(i); });
        m.swatch = ui.theme->track(i).base;
        m.checked = i == (current & 15);
        items.push_back(std::move(m));
    }
    return submenu(ui.tr("Colour", "颜色"), "palette", std::move(items));
}

// ------------------------------------------------------------------------------------------- menus
std::vector<MenuItem> addTrackMenu(UiContext& ui) {
    std::vector<MenuItem> items = {
        commandItem(ui, "track_add", {{"type", "instrument"}}, "piano-keys", ui.tr("Instrument track", "乐器轨")),
        commandItem(ui, "track_add", {{"type", "instrument"}, {"sound", "drums"}, {"name", ui.tr("Drums", "鼓")}}, "drum", ui.tr("Drum track", "鼓轨")),
        commandItem(ui, "track_add", {{"type", "audio"}}, "waveform", ui.tr("Audio track", "音频轨")),
        MenuItem::line(),
        commandItem(ui, "track_add", {{"type", "group"}}, "folder-simple", ui.tr("Group", "编组")),
        commandItem(ui, "track_add", {{"type", "return"}, {"name", ui.tr("Reverb", "混响")}, {"sound", "reverb"}}, "arrow-elbow-down-right", ui.tr("Return with reverb", "带混响的返回轨")),
        commandItem(ui, "track_add", {{"type", "return"}, {"name", ui.tr("Delay", "延迟")}, {"sound", "delay"}}, "arrow-elbow-down-right", ui.tr("Return with delay", "带延迟的返回轨")),
    };
    items.front().shortcut = keyFor(ui, "track_add", Json::object());       // the key makes the first kind
    return items;
}

std::vector<MenuItem> trackMenu(UiContext& ui, TrackId id) {
    const Track* t = ui.project().findTrack(id);
    if (!t) return {};
    UiContext* u = &ui;
    const auto tracks = meant(ui, id);
    const Json target = {{"track", idList(tracks)}};
    const auto with = [target](Json more) { more["track"] = target["track"]; return more; };   // by value: it is called later, from the menu
    std::vector<MenuItem> items;
    if (t->type == TrackType::master) {
        items.push_back(item(ui.tr("Show devices", "显示设备链"), "sliders-horizontal", [u, id] { selectTrack(*u, id); u->run("ui_show", {{"panel", "devices"}}); }));
        addAskAi(ui, items, id.str());
        return items;
    }
    items.push_back(item(ui.tr("Rename...", "改名…"), "pencil-simple", [u, id] { renameTrack(*u, id); }));
    items.back().shortcut = ui.overlay != nullptr ? shortcuts(ui).text("edit.rename") : std::string();
    items.push_back(colorItem(ui, t->color, [u, with](int c) { u->run("track_set", with({{"color", c}})); }));
    items.push_back(item(ui.tr("Show devices", "显示设备链"), "sliders-horizontal", [u, id] { selectTrack(*u, id); u->run("ui_show", {{"panel", "devices"}}); }));
    items.push_back(MenuItem::line());
    items.push_back(checked(commandItem(ui, "track_mute", with({{"on", !t->mute}}), {}, ui.tr("Mute", "静音")), t->mute));
    items.push_back(checked(commandItem(ui, "track_solo", with({{"on", !t->solo}}), {}, ui.tr("Solo", "独奏")), t->solo));
    if (t->type == TrackType::instrument || t->type == TrackType::audio)
        items.push_back(checked(commandItem(ui, "track_arm", with({{"on", !t->armed}}), {}, ui.tr("Arm for recording", "待录")), t->armed));
    if (t->type == TrackType::instrument && tracks.size() == 1)
        items.push_back(commandItem(ui, t->frozenMedia ? "track_unfreeze" : "track_freeze", {{"track", id.str()}}, "waveform",
                                    t->frozenMedia ? ui.label("track.thaw") : ui.label("track.freeze")));
    items.push_back(checked(commandItem(ui, "track_lock", with({{"on", !t->locked}}), {}, ui.tr("Locked for AI", "锁定（AI 不能改）")), t->locked));
    items.push_back(MenuItem::line());
    items.push_back(submenu(ui.tr("Add track", "添加轨道"), "plus", addTrackMenu(ui)));
    items.push_back(commandItem(ui, "track_duplicate", target, "copy", ui.tr("Duplicate", "复制")));
    if (t->type == TrackType::group) items.push_back(commandItem(ui, "track_ungroup", target, "folder-open", ui.tr("Ungroup", "解散编组")));
    if (t->type != TrackType::fxReturn) items.push_back(commandItem(ui, "track_group", target, "folder-plus", ui.tr("Group", "编组")));
    items.push_back(item(ui.tr("Select all clips", "选中所有片段"), "selection-plus", [u, tracks] {
        auto& e = u->editor();
        e.clips.clear();
        for (const TrackId track : tracks)
            if (const Track* owner = u->project().findTrack(track))
                for (const auto& c : owner->clips) e.clips.push_back(c->id);
        e.notify();
    }));
    addAskAi(ui, items, id.str());
    items.push_back(MenuItem::line());
    items.push_back(dangerous(commandItem(ui, "track_remove", target, "trash", tracks.size() > 1 ? ui.tr("Delete tracks", "删除轨道") : t->type == TrackType::group ? ui.tr("Delete group with its tracks", "删除编组和其中的轨道") : ui.tr("Delete", "删除"))));
    return items;
}

std::vector<MenuItem> clipMenu(UiContext& ui, ClipId id) {
    const Track* owner = nullptr;
    const Clip* c = ui.project().findClip(id, &owner);
    if (!c) return {};
    UiContext* u = &ui;
    const auto clips = meant(ui, id);
    const Json target = {{"clip", idList(clips)}};
    const auto with = [target](Json more) { more["clip"] = target["clip"]; return more; };
    const bool midi = c->type == ClipType::midi;
    std::vector<MenuItem> items;
    const auto open = [u, id](const char* panel) {
        if (u->run("ui_select", {{"clip", id.str()}})) u->run("ui_show", {{"panel", panel}});
    };
    items.push_back(item(midi ? ui.tr("Open in the piano roll", "在钢琴卷帘中打开") : ui.tr("Open in the audio editor", "在音频编辑器中打开"), midi ? "piano-roll" : "waveform", [open, midi] { open(midi ? "piano_roll" : "audio_clip"); }));
    if (midi) items.push_back(item(ui.tr("Open in the step grid", "在步进格中打开"), "grid-four", [open] { open("step_grid"); }));
    items.push_back(MenuItem::line());
    items.push_back(item(ui.tr("Rename...", "改名…"), "pencil-simple", [u, id] { renameClip(*u, id); }));
    items.push_back(colorItem(ui, c->color >= 0 ? c->color : owner->color, [u, with](int color) { u->run("clip_set", with({{"color", color}})); }));
    items.push_back(checked(commandItem(ui, "clip_set", with({{"mute", !c->muted}}), {}, ui.tr("Muted", "静音")), c->muted));
    items.push_back(MenuItem::line());
    items.push_back(shortcutItem(ui, "edit.cut", "scissors"));
    items.push_back(shortcutItem(ui, "edit.copy", "copy"));
    items.push_back(commandItem(ui, "clip_duplicate", target, "copy", ui.tr("Duplicate", "复制到后面")));
    if (midi) items.push_back(commandItem(ui, "clip_duplicate", with({{"linked", true}}), "link-simple", ui.tr("Duplicate as a linked copy", "复制为链接片段")));
    items.push_back(commandItem(ui, "clip_split", target, "knife", ui.tr("Split at the playhead", "在播放头切开")));
    if (midi) {
        items.push_back(checked(commandItem(ui, "clip_loop", with({{"on", !c->loop}}), "repeat", ui.tr("Loop", "循环")), c->loop));
        if (clips.size() > 1 || c->loop) items.push_back(commandItem(ui, "clip_join", target, "arrows-merge", clips.size() > 1 ? ui.tr("Join", "合并") : ui.tr("Write the loop out as notes", "把循环展开成音符")));
        if (c->linkGroup != 0) items.push_back(commandItem(ui, "clip_make_unique", target, "link-break"));
    } else {
        items.push_back(checked(commandItem(ui, "clip_loop", with({{"on", !c->loop}}), "repeat", ui.label("audio.loop")), c->loop));
        if (clips.size() >= 2) {
            items.push_back(commandItem(ui, "audio_join", target, "arrows-merge", ui.label("audio.join")));
            items.push_back(commandItem(ui, "audio_join", with({{"crossfade_ms", 0}}), {}, ui.label("audio.concat")));
            if (clips.size() == 2) {
                std::vector<MenuItem> fades;
                for (const int ms : {5, 20, 50, 100, 250})
                    fades.push_back(commandItem(ui, "audio_join", with({{"crossfade_ms", ms}, {"keep_cut", true}}), {}, std::to_string(ms) + " ms"));
                items.push_back(submenu(ui.label("audio.fade"), "arrows-merge", std::move(fades)));
            }
        }
        items.push_back(checked(commandItem(ui, "clip_set", with({{"reverse", !c->audio.reversed}}), {}, ui.tr("Reversed", "倒放")), c->audio.reversed));
    }
    addAskAi(ui, items, id.str());
    items.push_back(MenuItem::line());
    items.push_back(dangerous(commandItem(ui, "clip_remove", target, "trash", ui.tr("Delete", "删除"))));
    return items;
}

std::vector<MenuItem> deviceMenu(UiContext& ui, DeviceId id) {
    const Track* owner = nullptr;
    const Device* d = ui.project().findDevice(id, &owner);
    if (!d) return {};
    UiContext* u = &ui;
    const Json target = {{"device", id.str()}};
    std::vector<MenuItem> items;
    items.push_back(checked(commandItem(ui, "device_bypass", {{"device", id.str()}, {"on", d->enabled}}, "power", ui.tr("Bypassed", "旁通")), !d->enabled));
    items.push_back(item(ui.tr("Rename...", "改名…"), "pencil-simple", [u, id] { renameDevice(*u, id); }));
    items.push_back(commandItem(ui, "device_duplicate", target, "stack-simple", ui.tr("Duplicate", "重复")));      // not "复制", which is "Copy"
    addAskAi(ui, items, id.str());
    items.push_back(MenuItem::line());
    items.push_back(dangerous(commandItem(ui, "device_remove", target, "trash", ui.tr("Delete", "删除"))));
    return items;
}

// ------------------------------------------------------------------------------------------ actions
void renameTrack(UiContext& ui, TrackId id) {
    if (const Track* t = ui.project().findTrack(id)) askName(ui, ui.tr("Name of the track", "轨道名称"), t->name, "track_set", "track", id.str());
}

void renameClip(UiContext& ui, ClipId id) {
    if (const Clip* c = ui.project().findClip(id)) askName(ui, ui.tr("Name of the clip", "片段名称"), c->name, "clip_set", "clip", id.str());
}

void renameDevice(UiContext& ui, DeviceId id) {
    if (const Device* d = ui.project().findDevice(id)) askName(ui, ui.tr("Name of the device", "设备名称"), deviceName(ui, *d), "device_set", "device", id.str());
}

void selectTrack(UiContext& ui, TrackId id, juce::ModifierKeys mods) {
    auto& e = ui.editor();
    auto selected = e.selectedTracks();
    if (mods.isCommandDown()) {
        const auto it = std::find(selected.begin(), selected.end(), id);
        if (it == selected.end()) {
            selected.push_back(id);
            e.track = id;
        } else if (selected.size() > 1) {               // one stays selected
            selected.erase(it);
            if (e.track == id) e.track = selected.back();
        }
        e.tracks = std::move(selected);
    } else if (mods.isShiftDown() && ui.project().trackIndex(e.track) >= 0 && ui.project().trackIndex(id) >= 0) {
        const int a = ui.project().trackIndex(e.track), b = ui.project().trackIndex(id);
        e.tracks.clear();
        for (int i = std::min(a, b); i <= std::max(a, b); ++i) e.tracks.push_back(ui.project().tracks[static_cast<std::size_t>(i)]->id);
        // `track` stays where the range began, so that another Shift click changes the same range.
    } else {
        e.track = id;
        e.tracks.clear();
    }
    e.notify();
}

}  // namespace bitlody::ui
