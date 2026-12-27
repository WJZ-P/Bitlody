#include "ui/browser/Shelves.h"

#include "engine/Engine.h"
#include "host/InstrumentFile.h"
#include "ui/browser/Format.h"
#include "ui/browser/Phrases.h"

#include <algorithm>
#include <cstddef>
#include <utility>

namespace bitlody::ui::browser {

namespace {

constexpr int kFolderColor = 5, kFileColor = 6;

struct Group { std::string_view key; const char *icon, *en, *zh; int color; };
constexpr Group kFavouriteGroups[] = {{"group:recent", "clock-counter-clockwise", "Used last", "最近使用", 6},
                                      {"group:sounds", "piano-keys", "Instruments and presets", "乐器和音色", 4},
                                      {"group:fx", "equalizer", "Effects", "效果器", 7},
                                      {"group:plugins", "plugs", "Plug-ins", "插件", 9},
                                      {"group:samples", "waveform", "Samples", "采样", 5}};

const char* iconOfFile(const std::string& path) { return isInstrumentFile(path) ? "piano-keys" : isMidiFile(path) ? "music-notes" : "file-audio"; }

}  // namespace

juce::File fileOf(UiContext& ui, const Entry& e) {
    switch (e.kind) {
        case Entry::Kind::file:
        case Entry::Kind::folder: return juce::File::isAbsolutePath(toJuce(e.id)) ? juce::File(toJuce(e.id)) : juce::File();
        case Entry::Kind::plugin: {
            const auto* plugin = ui.engine().plugins().find(e.id);
            return plugin != nullptr && juce::File::isAbsolutePath(toJuce(plugin->ref.path)) ? juce::File(toJuce(plugin->ref.path)) : juce::File();
        }
        case Entry::Kind::media: {
            const auto id = MediaId::parse(e.id);
            const Media* m = id ? ui.project().findMedia(*id) : nullptr;
            return m != nullptr ? ui.engine().media().fileOf(*m) : juce::File();
        }
        default: return {};
    }
}

bool Shelves::canListen(Entry::Kind k) noexcept { return k != Entry::Kind::none && k != Entry::Kind::group && k != Entry::Kind::folder && k != Entry::Kind::failed; }

std::string Shelves::presetProblem(const Entry& e) {
    const auto* preset = catalogue.userPreset(e);
    if (!preset) return {};
    juce::File file = preset->instrumentFile;
    if (preset->device.type == "soundfont" && preset->device.state->is_object()) {
        const auto& state = *preset->device.state;
        if (const auto it = state.find("file"); it != state.end() && it->is_string()) {
            const auto path = toJuce(it->get<std::string>());
            if (juce::File::isAbsolutePath(path)) file = juce::File(path);
        }
    }
    if (file != juce::File()) {
        const auto* facts = samples.facts(fromJuce(file.getFullPathName()));
        if (!facts) return ui_.tr("Checking", "检查中");
        if (facts->missing) return ui_.tr("Missing file", "文件缺失");
        if (facts->broken) return ui_.tr("Damaged file", "文件损坏");
    }
    if (preset->device.isPlugin() && !catalogue.pluginOf(e)) return ui_.tr("Missing plug-in", "插件缺失");
    return {};
}

InstrumentChoice Shelves::instrument(const Entry& e) {
    using State = InstrumentChoice::State;
    const auto* facts = samples.facts(e.id);
    if (!facts) return {State::checking, ui_.tr("Checking", "检查中"), ui_.tr("Checking the instrument file…", "正在检查音色文件…")};
    if (facts->missing) return {State::missing, ui_.tr("Missing", "文件缺失"), ui_.tr("File missing. Reconnect the drive and refresh.", "未找到文件。请接入磁盘后刷新。")};
    if (facts->broken) return {State::broken, ui_.tr("Damaged", "损坏"), ui_.tr("This instrument file cannot be read.", "无法读取这个音色文件。")};
    const auto file = fileOf(ui_, e);
    const Track* track = ui_.project().findTrack(ui_.editor().track);
    const Device* target = nullptr;
    const PluginInfo* plugin = nullptr;
    if (track && track->type == TrackType::instrument) {
        for (const auto& device : track->devices) {
            const auto* spec = findDeviceSpec(device->type);
            const auto* info = device->isPlugin() ? ui_.engine().plugins().resolve(device->plugin) : nullptr;
            if ((spec && spec->kind == DeviceKind::instrument) || (info && info->isInstrument)) {
                target = &*device;
                plugin = info;
                break;
            }
        }
    }
    if (file.hasFileExtension("sf2")) {
        if (!target) return {State::needsDevice, "SoundFont", ui_.tr("Select an instrument track to load this SoundFont.", "选中一条乐器轨即可载入 SoundFont。")};
        if (target->type != "soundfont")
            return {State::replace, "SoundFont", ui_.tr("Double-click to switch this track to SoundFont.", "双击将这条轨道的乐器换成 SoundFont。"), target->id};
        return {State::ready, ui_.tr("Ready", "可载入"), ui_.tr("Double-click to load on this track.", "双击载入选中轨道。"), target->id};
    }
    if (file.hasFileExtension("nki")) {
        if (plugin && host::isKontakt(plugin->ref)) {
            const auto linked = linkedInstrumentPreset(catalogue.userPresets(), plugin->ref, file);
            if (!linked) return {State::broken, ui_.tr("Bad link", "关联异常"), ui_.tr("Check the saved Kontakt preset.", "请检查保存的 Kontakt 机架音色。")};
            if (*linked) return {State::ready, ui_.tr("Linked", "已关联"), ui_.tr("Recall the linked rack · ", "载入已关联机架 · ") + (*linked)->name, target->id, *linked, plugin};
            return {State::needsLink, ui_.tr("Link first", "需关联"), ui_.tr("Load this file in Kontakt, then right-click to link its rack.", "先在 Kontakt 中载入，再右键关联机架。"), target->id, nullptr, plugin};
        }
        for (const auto& preset : catalogue.userPresets())
            if (preset.instrumentFile == file)
                return {State::needsDevice, ui_.tr("Select Kontakt", "选择 Kontakt"), ui_.tr("Select a track with ", "请选择装有以下插件的轨道 · ") + preset.device.plugin.name};
        return {State::needsLink, ui_.tr("Link first", "需关联"), ui_.tr("Select a Kontakt VST3 track to link a rack.", "请先选中 Kontakt VST3 轨道，再关联机架。")};
    }
    if (!plugin || plugin->ref.format != "VST3")
        return {State::needsDevice, ui_.tr("Select VST3", "选择 VST3"), ui_.tr("Select the matching VST3 instrument first.", "请先选中匹配的 VST3 乐器。")};
    return {State::verify, ui_.tr("Check VST3", "需验证"), ui_.tr("Preview or load to check compatibility with ", "试听或载入时验证是否匹配 · ") + plugin->ref.name, target->id, nullptr, plugin};
}

// -------------------------------------------------------------------------------------------- rows
std::vector<TreeItem> Shelves::children(int tab, const std::string& folder) {
    switch (tab) {
        case instrumentsTab: return catalogue.instruments(folder);
        case effectsTab: return catalogue.effects(folder);
        case presetsTab: return catalogue.presets(folder);
        case samplesTab: return sampleRows(folder);
        case pluginsTab: return catalogue.plugins(folder);
        case songTab: return song.children(folder);
        case favouritesTab: return folder.empty() ? favouriteGroups() : Entry::kindOf(folder) == Entry::Kind::folder ? sampleRows(folder) : favouritesIn(folder);
        default: return {};
    }
}

std::vector<TreeItem> Shelves::sampleRows(const std::string& key) {
    std::vector<TreeItem> out;
    const SampleSet& set = samples.set();
    const auto addFolder = [&](int index, bool root) {
        const auto& f = set.folders[static_cast<std::size_t>(index)];
        TreeItem item;
        item.key = Entry{Entry::Kind::folder, f.path, {}}.key();
        item.folder = f.total > 0;
        item.row.text = f.name;
        item.row.icon = f.missing ? "warning" : "folder.fill";
        item.row.iconTint = root ? Tint::track(kFolderColor) : Tint(&Theme::textDim);
        item.row.dim = f.missing;
        item.row.detail = f.missing ? ui_.tr("not there", "找不到") : grouped(static_cast<std::size_t>(f.total));
        out.push_back(std::move(item));
    };
    if (key.empty()) {
        for (const int root : set.roots) addFolder(root, true);
        return out;
    }
    const auto* folder = set.find(Entry::parse(key).id);
    if (folder == nullptr) return out;
    for (const int inside : folder->folders) addFolder(inside, false);
    for (int i = 0; i < folder->fileCount; ++i) {
        const auto& file = set.files[static_cast<std::size_t>(folder->firstFile + i)];
        TreeItem item;
        item.key = Entry{Entry::Kind::file, set.pathOf(file), {}}.key();
        item.row.text = file.name;
        item.row.icon = iconOfFile(file.name);
        item.row.iconTint = Tint::track(kFileColor);
        out.push_back(std::move(item));
    }
    return out;
}

std::string_view Shelves::groupOf(const Entry& e) {
    if (e.kind == Entry::Kind::plugin) return "group:plugins";
    if (e.kind == Entry::Kind::file || e.kind == Entry::Kind::folder) return "group:samples";
    const auto sound = catalogue.soundOf(e);
    return sound && sound->kind != DeviceKind::instrument ? "group:fx" : "group:sounds";
}

std::vector<TreeItem> Shelves::favouritesIn(std::string_view group) {
    std::vector<TreeItem> out;
    const bool recent = group == "group:recent";
    std::vector<std::string> keys = recent ? favourites.recent() : favourites.stars();
    if (group == "group:plugins")
        for (const auto& p : catalogue.allPlugins())
            if (p.favourite) keys.push_back(Entry{Entry::Kind::plugin, p.ref.identifier, {}}.key());
    for (const auto& key : keys) {
        const Entry e = Entry::parse(key);
        if (!recent && groupOf(e) != group) continue;
        auto row = rowOf(e);
        if (!row) continue;                                         // a preset or plug-in that is gone; it may come back
        TreeItem item;
        item.key = recent ? placed("recent", key) : key;
        item.folder = e.kind == Entry::Kind::folder;
        item.row = std::move(*row);
        if (e.kind != Entry::Kind::file && e.kind != Entry::Kind::folder) item.row.detail = catalogue.ownerOf(e);
        out.push_back(std::move(item));
    }
    return out;
}

std::vector<TreeItem> Shelves::favouriteGroups() {
    std::vector<TreeItem> out;
    for (const auto& g : kFavouriteGroups) {
        const auto count = favouritesIn(g.key).size();
        if (count == 0) continue;
        TreeItem item;
        item.key = g.key;
        item.folder = true;
        item.row.text = ui_.tr(g.en, g.zh);
        item.row.icon = g.icon;
        item.row.iconTint = Tint::track(g.color);
        item.row.detail = std::to_string(count);
        out.push_back(std::move(item));
    }
    return out;
}

std::optional<ListRow> Shelves::rowOf(const Entry& e) {
    switch (e.kind) {
        case Entry::Kind::file:
        case Entry::Kind::folder: {
            const bool folder = e.kind == Entry::Kind::folder;
            ListRow row;
            row.text = fromJuce(juce::File::createFileWithoutCheckingPath(toJuce(e.id)).getFileName());
            row.icon = folder ? "folder.fill" : iconOfFile(e.id);
            row.iconTint = Tint::track(folder ? kFolderColor : kFileColor);
            return row;
        }
        case Entry::Kind::media: {
            const auto id = MediaId::parse(e.id);
            return id ? song.rowOf(*id) : std::nullopt;
        }
        case Entry::Kind::clip: {
            const auto id = ClipId::parse(e.id);
            return id ? song.rowOf(*id) : std::nullopt;
        }
        default: return catalogue.rowOf(e);
    }
}

void Shelves::decorate(const TreeItem& item, ListRow& row) {
    const auto kind = Entry::kindOf(item.key);
    if (Favourites::canHold(kind)) {
        row.trailing = "star";
        row.trailingOn = favourites.contains(item.key);
    }
    if (kind == Entry::Kind::preset && catalogue.hasUserPresets()) {
        if (const auto problem = presetProblem(Entry::parse(item.key)); !problem.empty()) {
            row.icon = "warning";
            row.detail = problem;
            row.dim = true;
        }
    }
    if (kind != Entry::Kind::file || !row.detail.empty()) return;
    static constexpr std::size_t kPrefix = 5;                       // "file:"
    if (isInstrumentFile(bareKey(item.key).substr(kPrefix))) {
        const auto choice = instrument(Entry::parse(item.key));
        row.detail = choice.status;
        row.dim = choice.state == InstrumentChoice::State::missing || choice.state == InstrumentChoice::State::broken;
        if (row.dim) row.icon = "warning";
        return;
    }
    if (const auto* facts = samples.facts(std::string(bareKey(item.key).substr(kPrefix)))) {
        row.dim = facts->broken;
        row.detail = facts->broken ? ui_.tr("damaged", "损坏") : facts->bpm > 0.0 && !facts->midi ? tempoText(facts->bpm) : durationText(ui_, facts->seconds);
    }
}

// ---------------------------------------------------------------------------------------- in words
std::string Shelves::factsText(const SampleFacts& f, bool withChannels) const {
    if (f.broken) return ui_.tr("damaged", "损坏");
    std::string text = durationText(ui_, f.seconds);
    if (f.midi) return text + " · " + counted(ui_, static_cast<std::size_t>(f.channels), "part", "parts", "个声部");
    if (withChannels) text += f.channels == 1 ? ui_.tr(" mono", " 单声道") : ui_.tr(" stereo", " 立体声");
    if (f.bpm > 0.0) text += (withChannels ? " " : " · ") + tempoText(f.bpm);
    return text;
}

std::string Shelves::hintOf(const TreeItem& item, bool opensOnClick) {
    if (item.row.header) return {};
    const Entry e = Entry::parse(item.key);
    const std::string& name = item.row.text;
    const std::string listen = ui_.tr(" · Click to hear", " · 点击试听"), toTimeline = ui_.tr(" · Drag to the timeline · Double-click puts it at the playhead", " · 拖到时间线 · 双击放到播放头");
    switch (e.kind) {
        case Entry::Kind::file: {
            if (e.instrumentFile()) return name + " · " + instrument(e).hint;
            const auto* facts = samples.facts(e.id);
            return name + (facts != nullptr ? " " + factsText(*facts, true) : std::string()) + listen + toTimeline;
        }
        case Entry::Kind::media: return name + " " + item.row.detail + listen + toTimeline;
        case Entry::Kind::clip: return name + listen + ui_.tr(" · Double-click shows it in the arrangement", " · 双击在编曲区定位");
        case Entry::Kind::folder: {
            const auto* folder = samples.set().find(e.id);
            if (folder == nullptr) return name;
            if (folder->missing) return name + ui_.tr(" is not there now · Right-click to remove it", " 现在找不到 · 右键可以移除");
            return name + " " + counted(ui_, static_cast<std::size_t>(folder->total), "file", "files", "个文件") + ui_.tr(" · Click to open or close", " · 点击展开或收起");
        }
        case Entry::Kind::failed: return name + " · " + catalogue.failureOf(e).reason + ui_.tr(" · Right-click to try again", " · 右键可以重新扫描");
        case Entry::Kind::plugin: return name + " (" + catalogue.kindOf(e) + ")" + ui_.tr(" · Drag to a track · Double-click adds it", " · 拖到轨道 · 双击添加");
        case Entry::Kind::device:
        case Entry::Kind::preset: {
            if (const auto problem = presetProblem(e); !problem.empty()) return name + " · " + problem;
            const std::string what = name + " (" + catalogue.kindOf(e) + ")";
            if (item.folder && opensOnClick) return what + ui_.tr(" · Click to open or close · Drag to a track · Double-click adds it", " · 点击展开或收起 · 拖到轨道 · 双击添加");
            return what + listen + ui_.tr(" · Drag to a track · Double-click uses it", " · 拖到轨道 · 双击载入");
        }
        case Entry::Kind::group: return item.folder ? name + " " + item.row.detail + ui_.tr(" · Click to open or close", " · 点击展开或收起") : name;
        case Entry::Kind::none: break;
    }
    return {};
}

PreviewStrip::Subject Shelves::describe(const Entry& e) {
    PreviewStrip::Subject s;
    s.key = e.key();
    s.canPlay = canListen(e.kind);
    if (const auto row = rowOf(e)) s.title = row->text;
    switch (e.kind) {
        case Entry::Kind::file: {
            s.place = e.id;
            if (e.instrumentFile()) {
                const auto choice = instrument(e);
                s.note = choice.status;
                s.canPlay = choice.loadable() || (choice.state == InstrumentChoice::State::needsDevice && fileOf(ui_, e).hasFileExtension("sf2"));
                if (!s.canPlay) s.whyNot = choice.hint;
                break;
            }
            const auto* facts = samples.facts(e.id);
            if (facts != nullptr) {
                s.note = factsText(*facts, false);
                s.isLoop = facts->bpm > 0.0 && !facts->midi;
                if (facts->broken) {
                    s.canPlay = false;
                    s.whyNot = ui_.tr("This file cannot be read.", "这个文件读不了，可能已损坏。");
                }
            }
            if (!isMidiFile(e.id) && s.whyNot.empty()) s.audio = fileOf(ui_, e);
            break;
        }
        case Entry::Kind::media: {
            const auto id = MediaId::parse(e.id);
            if (const Media* m = id ? ui_.project().findMedia(*id) : nullptr) {
                s.note = durationText(ui_, m->seconds()) + (m->bpm > 0.0 ? " · " + tempoText(m->bpm) : std::string());
                s.audio = fileOf(ui_, e);
            }
            break;
        }
        case Entry::Kind::clip: s.note = ui_.tr("Clip", "片段"); break;
        case Entry::Kind::folder: {
            s.place = e.id;
            const auto* folder = samples.set().find(e.id);
            if (folder != nullptr) s.note = counted(ui_, static_cast<std::size_t>(folder->total), "file", "files", "个文件");
            s.whyNot = folder != nullptr && folder->missing ? ui_.tr("This folder is not there now. Perhaps a disk is missing.", "现在找不到这个文件夹，磁盘可能没有接上。") : e.id;
            break;
        }
        case Entry::Kind::failed:
            s.title = catalogue.failureOf(e).name;
            s.whyNot = catalogue.failureOf(e).reason;
            break;
        case Entry::Kind::plugin: s.note = catalogue.kindOf(e); break;
        default:
            if (const auto problem = presetProblem(e); !problem.empty()) {
                s.canPlay = false;
                s.whyNot = problem;
                break;
            }
            if (const auto sound = catalogue.soundOf(e)) s.note = phraseFor(*sound, ui_.project(), static_cast<Tick>(ui_.engine().transport().tick), ui_.chinese).note;
            break;
    }
    return s;
}

}  // namespace bitlody::ui::browser
