#include "ui/browser/Catalogue.h"

#include "core/ProjectJson.h"
#include "engine/Engine.h"
#include "ui/song/DragItems.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <string_view>
#include <utility>

namespace bitlody::ui::browser {

namespace {

// ------------------------------------------------------------------------------------------- looks
struct Coloured { std::string_view name; int color; };

constexpr Coloured kDevices[] = {{"chip", 0}, {"fm", 1}, {"poly", 3}, {"drums", 12}, {"sampler", 7}, {"soundfont", 8}, {"pluck", 5}};
constexpr Coloured kEffectGroups[] = {{"EQ & Filter", 6}, {"Dynamics", 1}, {"Distortion", 0}, {"Delay & Reverb", 7}, {"Modulation", 10}, {"Utility", 14}, {"Note effects", 4}};
// Kinds of sounds, in the order of the presets tab. What is not listed here comes behind.
constexpr Coloured kSoundGroups[] = {{"Lead", 4}, {"Bass", 1}, {"Keys", 7}, {"Pad", 9}, {"Strings", 11}, {"Brass", 2}, {"Pluck", 5}, {"Guitar", 13}, {"Arp", 6}, {"Bell", 3},
                                     {"Mallet", 13}, {"Organ", 8}, {"World", 10}, {"Orchestral", 11}, {"Synth", 0}, {"Melodic", 8}, {"Texture", 6}, {"Drums", 12}, {"FX", 14}};

// The drum machine calls its presets kits, the sampler calls them drums. Somebody who looks for drums wants both.
std::string_view soundGroup(std::string_view category) { return category == "Kit" ? std::string_view("Drums") : category; }

template <std::size_t N>
int colorIn(const Coloured (&table)[N], std::string_view name, int fallback) {
    for (const auto& entry : table)
        if (entry.name == name) return entry.color;
    return fallback;
}
int soundRank(std::string_view category) {
    for (std::size_t i = 0; i < std::size(kSoundGroups); ++i)
        if (kSoundGroups[i].name == category) return static_cast<int>(i);
    return static_cast<int>(std::size(kSoundGroups));
}

// A device with many presets shows them under headings.
constexpr std::size_t kHeadingsFrom = 10;

bool isEffect(const DeviceSpec& spec) { return spec.kind != DeviceKind::instrument; }

bool endsWith(std::string_view text, std::string_view end) { return text.size() >= end.size() && text.substr(text.size() - end.size()) == end; }

// The shape of its first oscillator says more about a synthesiser sound than the picture of the synthesiser.
std::string iconOf(const DeviceSpec& spec, const DevicePreset& preset) {
    if (preset.category == "Kit") return "drum";
    for (const auto& p : spec.params) {
        if (!p.isChoice() || !(p.id == "wave" || p.id == "wave1" || endsWith(p.id, "1_wave"))) continue;
        const auto it = preset.params.find(p.id);
        const auto index = static_cast<std::size_t>(std::clamp(it != preset.params.end() ? it->second : p.def, 0.0, static_cast<double>(p.choices.size() - 1)));
        const std::string& wave = p.choices[index];
        if (wave.find("saw") != std::string::npos) return "wave-sawtooth";
        if (wave == "pulse" || wave == "square") return "wave-square";
        if (wave.find("triangle") != std::string::npos) return "wave-triangle";
        if (wave.find("noise") != std::string::npos) return "waves";
        if (wave == "wavetable") return "waveform";
        return "wave-sine";
    }
    return isEffect(spec) ? "sliders-horizontal" : spec.icon;
}

ListRow heading(std::string text) {
    ListRow row;
    row.text = std::move(text);
    row.header = true;
    return row;
}

std::string pluginKind(const UiContext& ui, const PluginInfo& p) { return p.isInstrument ? ui.tr("Instrument", "乐器") : p.isNoteEffect ? ui.tr("Note effect", "音符效果") : ui.tr("Effect", "效果器"); }
DeviceKind roleOf(const PluginInfo& p) { return p.isInstrument ? DeviceKind::instrument : p.isNoteEffect ? DeviceKind::noteEffect : DeviceKind::audioEffect; }

const DevicePreset* factoryPreset(const DeviceSpec& spec, std::string_view name) {
    const auto it = std::find_if(spec.presets.begin(), spec.presets.end(), [&](const DevicePreset& p) { return p.name == name; });
    return it == spec.presets.end() ? nullptr : &*it;
}

// What the keys of presets call the owner of a preset.
std::string keyOfOwner(const Device& device) { return device.isPlugin() ? device.plugin.identifier : device.type; }

}  // namespace

int Catalogue::colorOf(const DeviceSpec& spec) noexcept { return isEffect(spec) ? colorIn(kEffectGroups, spec.category, 14) : colorIn(kDevices, spec.type, 8); }

Catalogue::Catalogue(UiContext& context) : ui_(context) {
    if (const auto& dir = ui_.session.options().settingsDir; dir != juce::File()) folder_ = dir.getChildFile("Presets");
    plugins_ = ui_.engine().plugins().plugins();
    readPresets();
    pluginsChanged_ = ui_.engine().plugins().catalogChanged.connect([this] {
        plugins_ = ui_.engine().plugins().plugins();
        changed();
    });
}

// ----------------------------------------------------------------------------- presets of the user
// Written by the command preset_save, one file each.
void Catalogue::readPresets() {
    mine_.clear();
    if (folder_ == juce::File()) return;
    read_ = folder_.getLastModificationTime().toMilliseconds();
    for (const auto& file : folder_.findChildFiles(juce::File::findFiles, false, "*.json")) {
        const Json j = Json::parse(fromJuce(file.loadFileAsString()), nullptr, false);
        if (!j.is_object() || !j.contains("device") || !j.contains("name") || !j["name"].is_string()) continue;
        auto device = deviceFromJson(j["device"]);
        if (!device) continue;
        device->id = {};
        const auto category = j.find("category");
        mine_.push_back({j["name"].get<std::string>(), category != j.end() && category->is_string() ? category->get<std::string>() : std::string(), std::move(*device)});
    }
    std::stable_sort(mine_.begin(), mine_.end(), [](const UserPreset& a, const UserPreset& b) { return toJuce(a.name).compareNatural(toJuce(b.name)) < 0; });
}

void Catalogue::refresh() {
    if (folder_ == juce::File() || folder_.getLastModificationTime().toMilliseconds() == read_) return;
    readPresets();
    changed();
}

const UserPreset* Catalogue::userPreset(const Entry& e) const {
    if (e.kind != Entry::Kind::preset) return nullptr;
    const auto it = std::find_if(mine_.begin(), mine_.end(), [&](const UserPreset& p) { return p.name == e.preset && keyOfOwner(p.device) == e.id; });
    return it == mine_.end() ? nullptr : &*it;
}

bool Catalogue::isUserPreset(const Entry& entry) { return userPreset(entry) != nullptr; }

// -------------------------------------------------------------------------------------------- rows
TreeItem Catalogue::folderItem(std::string key, std::string text, int color, std::size_t count) const {
    TreeItem item;
    item.key = std::move(key);
    item.folder = true;
    item.row.text = std::move(text);
    item.row.icon = "folder.fill";
    item.row.iconTint = Tint::track(color);
    item.row.detail = std::to_string(count);
    return item;
}

TreeItem Catalogue::presetItem(const DeviceSpec& spec, const DevicePreset& preset) const {
    TreeItem item;
    item.key = Entry{Entry::Kind::preset, spec.type, preset.name}.key();
    item.row.text = ui_.tr(preset.name, preset.nameZh);
    item.row.icon = iconOf(spec, preset);
    item.row.iconTint = Tint::track(colorOf(spec));
    return item;
}

TreeItem Catalogue::userItem(const UserPreset& preset) const {
    TreeItem item;
    item.key = Entry{Entry::Kind::preset, keyOfOwner(preset.device), preset.name}.key();
    const auto* spec = findDeviceSpec(preset.device.type);
    item.row.text = preset.name;
    item.row.icon = "user";
    item.row.iconTint = Tint::track(spec != nullptr ? colorOf(*spec) : kPluginColor);
    return item;
}

TreeItem Catalogue::pluginItem(const PluginInfo& plugin) const {
    TreeItem item;
    item.key = Entry{Entry::Kind::plugin, plugin.ref.identifier, {}}.key();
    item.row.text = plugin.ref.name;
    item.row.icon = "plug";
    item.row.iconTint = Tint::track(kPluginColor);
    item.row.detail = plugin.ref.vendor;
    return item;
}

// Those of the user take the place of included ones with the same name, as they do for the commands.
std::size_t Catalogue::presetCount(const DeviceSpec& spec) const {
    std::size_t count = spec.presets.size();
    for (const auto& p : mine_)
        if (p.device.type == spec.type && factoryPreset(spec, p.name) == nullptr) ++count;
    return count;
}

void Catalogue::addPresetsOf(const DeviceSpec& spec, std::vector<TreeItem>& out) const {
    std::vector<const UserPreset*> own;
    for (const auto& p : mine_)
        if (p.device.type == spec.type) own.push_back(&p);
    std::vector<std::string_view> groups;
    for (const auto& p : spec.presets)
        if (std::find(groups.begin(), groups.end(), p.category) == groups.end()) groups.push_back(p.category);
    const bool headings = spec.presets.size() >= kHeadingsFrom && groups.size() > 1;
    const auto addHeading = [&](std::string name, std::string text) { out.push_back({"group:heading:" + spec.type + ":" + std::move(name), heading(std::move(text)), false}); };
    if (!own.empty()) {
        addHeading("mine", ui_.tr("Saved by you", "我保存的"));
        for (const auto* p : own) out.push_back(userItem(*p));
        if (!headings) addHeading("factory", ui_.tr("Included", "自带"));
    }
    for (const auto group : groups) {
        bool first = headings;
        for (const auto& p : spec.presets) {
            if (p.category != group) continue;
            if (std::any_of(own.begin(), own.end(), [&](const UserPreset* mine) { return mine->name == p.name; })) continue;
            if (std::exchange(first, false)) addHeading(p.category, ui_.tr(p.category, p.categoryZh));
            out.push_back(presetItem(spec, p));
        }
    }
}

std::vector<TreeItem> Catalogue::pluginItems(bool instruments) const {
    std::vector<TreeItem> out;
    for (const auto& p : plugins_)
        if (p.isInstrument == instruments) out.push_back(pluginItem(p));
    return out;
}

// -------------------------------------------------------------------------------------------- tabs
std::vector<TreeItem> Catalogue::instruments(const std::string& folder) {
    std::vector<TreeItem> out;
    if (folder.empty()) {
        for (const auto& spec : builtinDevices())
            if (!isEffect(spec)) out.push_back(folderItem(Entry{Entry::Kind::device, spec.type, {}}.key(), ui_.tr(spec.name, spec.nameZh), colorOf(spec), presetCount(spec)));
        if (const auto count = static_cast<std::size_t>(std::count_if(plugins_.begin(), plugins_.end(), [](const PluginInfo& p) { return p.isInstrument; })); count > 0)
            out.push_back(folderItem("group:plugins", ui_.tr("Plug-ins", "插件"), kPluginColor, count));
        return out;
    }
    if (folder == "group:plugins") return pluginItems(true);
    if (const auto* spec = findDeviceSpec(Entry::parse(folder).id)) addPresetsOf(*spec, out);
    return out;
}

std::vector<TreeItem> Catalogue::effects(const std::string& folder) {
    std::vector<TreeItem> out;
    if (folder.empty()) {
        for (const auto kind : {DeviceKind::audioEffect, DeviceKind::noteEffect})
            for (const auto& spec : builtinDevices()) {
                if (spec.kind != kind) continue;
                const std::string key = "group:fx:" + spec.category;
                if (std::any_of(out.begin(), out.end(), [&](const TreeItem& i) { return i.key == key; })) continue;
                const auto count = std::count_if(builtinDevices().begin(), builtinDevices().end(), [&](const DeviceSpec& s) { return isEffect(s) && s.category == spec.category; });
                out.push_back(folderItem(key, ui_.tr(spec.category, spec.categoryZh), colorOf(spec), static_cast<std::size_t>(count)));
            }
        if (auto found = pluginItems(false); !found.empty()) out.push_back(folderItem("group:plugins", ui_.tr("Plug-ins", "插件"), kPluginColor, found.size()));
        return out;
    }
    if (folder == "group:plugins") return pluginItems(false);
    const Entry e = Entry::parse(folder);
    if (e.kind == Entry::Kind::device) {
        if (const auto* spec = findDeviceSpec(e.id)) addPresetsOf(*spec, out);
        return out;
    }
    for (const auto& spec : builtinDevices()) {
        if (!isEffect(spec) || folder != "group:fx:" + spec.category) continue;
        TreeItem item;
        item.key = Entry{Entry::Kind::device, spec.type, {}}.key();
        item.row = *rowOf(Entry{Entry::Kind::device, spec.type, {}});
        item.folder = presetCount(spec) > 0;
        out.push_back(std::move(item));
    }
    return out;
}

std::vector<TreeItem> Catalogue::presets(const std::string& folder) {
    std::vector<TreeItem> out;
    if (folder.empty()) {
        if (!mine_.empty()) out.push_back(folderItem("group:mine", ui_.tr("Saved by you", "我保存的"), 2, mine_.size()));
        struct Group { std::string name, zh; std::size_t count = 0; };
        std::vector<Group> groups;
        std::size_t effects = 0;
        for (const auto& spec : builtinDevices()) {
            if (isEffect(spec)) {
                effects += presetCount(spec);
                continue;
            }
            for (const auto& p : spec.presets) {
                const std::string name(soundGroup(p.category));
                auto it = std::find_if(groups.begin(), groups.end(), [&](const Group& g) { return g.name == name; });
                if (it == groups.end()) it = groups.insert(groups.end(), Group{name, p.categoryZh});
                ++it->count;
            }
        }
        std::stable_sort(groups.begin(), groups.end(), [](const Group& a, const Group& b) { return soundRank(a.name) < soundRank(b.name); });
        for (const auto& g : groups) out.push_back(folderItem("group:sounds:" + g.name, ui_.tr(g.name, g.zh), colorIn(kSoundGroups, g.name, 8), g.count));
        if (effects > 0) out.push_back(folderItem("group:effects", ui_.tr("Effects", "效果器"), 14, effects));
        return out;
    }
    if (folder == "group:mine") {
        for (const auto& p : mine_) {
            out.push_back(userItem(p));
            const auto* spec = findDeviceSpec(p.device.type);
            out.back().row.detail = spec != nullptr ? ui_.tr(spec->name, spec->nameZh) : p.device.plugin.name;
        }
        return out;
    }
    if (folder == "group:effects") {
        for (const auto& spec : builtinDevices())
            if (const auto count = isEffect(spec) ? presetCount(spec) : 0; count > 0) out.push_back(folderItem(Entry{Entry::Kind::device, spec.type, {}}.key(), ui_.tr(spec.name, spec.nameZh), colorOf(spec), count));
        return out;
    }
    if (const Entry e = Entry::parse(folder); e.kind == Entry::Kind::device) {
        if (const auto* spec = findDeviceSpec(e.id)) addPresetsOf(*spec, out);
        return out;
    }
    for (const auto& spec : builtinDevices()) {
        if (isEffect(spec)) continue;
        for (const auto& p : spec.presets) {
            if (folder != "group:sounds:" + std::string(soundGroup(p.category))) continue;
            out.push_back(presetItem(spec, p));
            out.back().row.detail = ui_.tr(spec.name, spec.nameZh);
        }
    }
    return out;
}

std::vector<TreeItem> Catalogue::plugins(const std::string& folder) {
    std::vector<TreeItem> out;
    const auto status = ui_.engine().plugins().scanStatus();
    if (folder.empty()) {
        struct Group { const char *key, *en, *zh; bool (*holds)(const PluginInfo&); };
        static constexpr Group kGroups[] = {
            {"group:favourites", "Favourites", "收藏", [](const PluginInfo& p) { return p.favourite; }},
            {"group:instruments", "Instruments", "乐器", [](const PluginInfo& p) { return p.isInstrument; }},
            {"group:effects", "Effects", "效果器", [](const PluginInfo& p) { return !p.isInstrument && !p.isNoteEffect; }},
            {"group:notes", "Note effects", "音符效果", [](const PluginInfo& p) { return p.isNoteEffect; }}};
        for (const auto& g : kGroups)
            if (const auto n = static_cast<std::size_t>(std::count_if(plugins_.begin(), plugins_.end(), g.holds)); n > 0) {
                out.push_back(folderItem(g.key, ui_.tr(g.en, g.zh), kPluginColor, n));
                if (g.holds == kGroups[0].holds) out.back().row.icon = "star.fill";
            }
        if (!status.failed.empty()) {
            out.push_back(folderItem("group:failed", ui_.tr("Could not be loaded", "加载失败"), 0, status.failed.size()));
            out.back().row.icon = "warning";
            out.back().row.iconTint = Tint(&Theme::warn);
        }
        return out;
    }
    if (folder == "group:failed") {
        for (const auto& sentence : status.failed) {
            const Entry e{Entry::Kind::failed, sentence, {}};
            TreeItem item;
            item.key = e.key();
            item.row.text = failureOf(e).name;
            item.row.icon = "plug";
            item.row.dim = true;
            out.push_back(std::move(item));
        }
        return out;
    }
    for (const auto& p : plugins_) {
        const bool here = folder == "group:favourites" ? p.favourite : folder == "group:instruments" ? p.isInstrument : folder == "group:notes" ? p.isNoteEffect : !p.isInstrument && !p.isNoteEffect;
        if (!here) continue;
        out.push_back(pluginItem(p));
        if (folder == "group:favourites") out.back().key = placed("favourites", out.back().key);
    }
    return out;
}

// --------------------------------------------------------------------------------------- one thing
const PluginInfo* Catalogue::pluginOf(const Entry& e) const { return e.kind == Entry::Kind::plugin || e.kind == Entry::Kind::preset ? ui_.engine().plugins().find(e.id) : nullptr; }

std::optional<ListRow> Catalogue::rowOf(const Entry& e) {
    if (e.kind == Entry::Kind::plugin) {
        const auto* plugin = pluginOf(e);
        return plugin != nullptr ? std::optional<ListRow>(pluginItem(*plugin).row) : std::nullopt;
    }
    const auto* spec = findDeviceSpec(e.id);
    if (e.kind == Entry::Kind::device && spec != nullptr) {
        ListRow row;
        row.text = ui_.tr(spec->name, spec->nameZh);
        row.icon = spec->icon;
        row.iconTint = Tint::track(colorOf(*spec));
        return row;
    }
    if (e.kind != Entry::Kind::preset) return std::nullopt;
    if (const auto* mine = userPreset(e)) return userItem(*mine).row;
    const auto* preset = spec != nullptr ? factoryPreset(*spec, e.preset) : nullptr;
    return preset != nullptr ? std::optional<ListRow>(presetItem(*spec, *preset).row) : std::nullopt;
}

// The plug-in host reports "Name.vst3 crashed while it was loaded", always in English.
Catalogue::Failure Catalogue::failureOf(const Entry& e) const {
    struct Reason { std::string_view begins; const char* zh; };
    static constexpr Reason kReasons[] = {{" crashed", "加载时崩溃了"},
                                          {" did not finish", "加载太久，没有响应"},
                                          {" contains no usable", "里面没有能用的插件：可能已损坏、不完整，或者是给别的处理器用的"},
                                          {" reported an error", "加载时报告了错误"},
                                          {" is a ", "是这个版本不支持的格式"},
                                          {" could not be examined", "没能检查：启动扫描进程失败"}};
    for (const auto& r : kReasons) {
        const auto at = e.id.find(r.begins);
        if (at == std::string::npos || at == 0) continue;
        std::string reason = e.id.substr(at + 1);
        return {e.id.substr(0, at), ui_.chinese ? r.zh : "It " + reason + "."};
    }
    // Not about one plug-in: the program that looks at them does not run.
    if (e.id.rfind("The plug-in scanner", 0) == 0)
        return {ui_.tr("Scanner did not start", "扫描程序没能启动"), ui_.tr("Bitlody could not start the program that looks at plug-ins. A security program may have blocked it.", "Bitlody 没能启动检查插件的程序，可能被安全软件拦截了。")};
    return {e.id, e.id};
}

std::string Catalogue::ownerOf(const Entry& e) {
    const auto* spec = findDeviceSpec(e.id);
    const auto* plugin = pluginOf(e);
    if (e.kind == Entry::Kind::plugin) return plugin != nullptr ? plugin->ref.vendor : std::string();
    if (spec == nullptr) return plugin != nullptr ? plugin->ref.name : std::string();
    return e.kind == Entry::Kind::preset ? ui_.tr(spec->name, spec->nameZh) : ui_.tr(spec->category, spec->categoryZh);
}

std::string Catalogue::kindOf(const Entry& e) {
    const auto* plugin = pluginOf(e);
    if (e.kind == Entry::Kind::plugin) return plugin == nullptr ? std::string() : plugin->ref.format + " · " + pluginKind(ui_, *plugin) + (plugin->ref.vendor.empty() ? "" : " · " + plugin->ref.vendor);
    const auto* spec = findDeviceSpec(e.id);
    if (spec == nullptr) return plugin != nullptr ? plugin->ref.name : std::string();
    const std::string& name = ui_.tr(spec->name, spec->nameZh);
    if (e.kind == Entry::Kind::device) return ui_.tr(spec->category, spec->categoryZh);
    const auto* preset = factoryPreset(*spec, e.preset);
    return userPreset(e) != nullptr || preset == nullptr || preset->category == spec->category ? name : name + " · " + ui_.tr(preset->category, preset->categoryZh);
}

std::optional<DragItem> Catalogue::dragOf(const Entry& e) {
    if (const auto* spec = findDeviceSpec(e.id); spec != nullptr && (e.kind == Entry::Kind::device || e.kind == Entry::Kind::preset)) {
        DragItem item = deviceDrag(ui_, *spec, e.preset);
        item.color = ui_.theme->track(colorOf(*spec)).base;
        return item;
    }
    const auto* plugin = pluginOf(e);
    if (plugin == nullptr) return std::nullopt;
    DragItem item = pluginDrag(ui_, *plugin);
    item.color = ui_.theme->track(kPluginColor).base;
    if (e.kind == Entry::Kind::preset) {
        item.data["preset"] = e.preset;
        item.label = e.preset;
    }
    return item;
}

std::optional<Catalogue::Sound> Catalogue::soundOf(const Entry& e) {
    Sound s;
    const auto* spec = findDeviceSpec(e.id);
    if (spec != nullptr) {
        s.kind = spec->kind;
        s.type = spec->type;
        s.name = ui_.tr(spec->name, spec->nameZh);
    }
    if (const auto* mine = userPreset(e)) {
        s.device = mine->device;
        s.category = mine->category;
        s.name = mine->name;
        if (const auto* plugin = spec == nullptr ? ui_.engine().plugins().resolve(mine->device.plugin) : nullptr) s.kind = roleOf(*plugin);
        return s;
    }
    if (e.kind == Entry::Kind::plugin) {
        const auto* plugin = pluginOf(e);
        if (plugin == nullptr) return std::nullopt;
        s.device.type = "plugin";
        s.device.name = s.name = plugin->ref.name;
        s.device.plugin = plugin->ref;
        s.kind = roleOf(*plugin);
        return s;
    }
    if (spec == nullptr || (e.kind != Entry::Kind::device && e.kind != Entry::Kind::preset)) return std::nullopt;
    const DevicePreset* preset = nullptr;
    if (e.kind == Entry::Kind::preset) {
        preset = factoryPreset(*spec, e.preset);
        if (preset == nullptr) return std::nullopt;
        s.name = ui_.tr(preset->name, preset->nameZh);
    } else if (!spec->presets.empty()) {
        preset = &spec->presets.front();        // what a new device starts with
    }
    s.device = makeDevice(*spec, preset);
    if (preset != nullptr) s.category = preset->category;
    return s;
}

std::vector<Catalogue::Item> Catalogue::everything() {
    std::vector<Item> out;
    for (const auto& spec : builtinDevices()) {
        const std::string words = spec.name + " " + spec.nameZh + " " + spec.type + " ";
        const Entry device{Entry::Kind::device, spec.type, {}};
        Item item{device, *rowOf(device), ui_.chinese ? spec.name : spec.nameZh, spec.type + " " + spec.category + " " + spec.categoryZh, spec.kind};
        item.row.detail = ui_.tr(spec.category, spec.categoryZh);
        out.push_back(std::move(item));
        for (const auto& p : spec.presets) {
            const Entry entry{Entry::Kind::preset, spec.type, p.name};
            if (userPreset(entry) != nullptr) continue;
            Item preset{entry, presetItem(spec, p).row, ui_.chinese ? p.name : p.nameZh, words + p.category + " " + p.categoryZh, spec.kind};
            preset.row.detail = ui_.tr(spec.name, spec.nameZh);
            out.push_back(std::move(preset));
        }
    }
    for (const auto& p : mine_) {
        const auto* spec = findDeviceSpec(p.device.type);
        const std::string owner = spec != nullptr ? ui_.tr(spec->name, spec->nameZh) : p.device.plugin.name;
        Item item{Entry{Entry::Kind::preset, keyOfOwner(p.device), p.name}, userItem(p).row, {}, owner + " " + p.category, spec != nullptr ? spec->kind : DeviceKind::instrument};
        item.row.detail = owner;
        out.push_back(std::move(item));
    }
    for (const auto& p : plugins_) out.push_back({Entry{Entry::Kind::plugin, p.ref.identifier, {}}, pluginItem(p).row, {}, p.ref.vendor + " " + p.category + " " + p.ref.format, roleOf(p)});
    return out;
}

}  // namespace bitlody::ui::browser
