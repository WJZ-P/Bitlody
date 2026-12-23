#include "ui/devices/DeviceActions.h"

#include "core/ProjectJson.h"
#include "devices/Device.h"
#include "dsp/Oscillator.h"
#include "engine/Engine.h"
#include "ui/Overlay.h"
#include "ui/controls/TextField.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <set>
#include <string_view>
#include <utility>

namespace bitlody::ui::devices {

namespace {

constexpr const char* kClipboardKey = "bitlody_devices";

void complain(UiContext& ui, const Error& e) {
    if (ui.overlay != nullptr) ui.overlay->toast(e.message, Overlay::Tone::error);
}

// One undo step that fails as a whole.
bool attempt(UiContext& ui, const std::string& label, const std::function<Result<void>(Project&)>& fn) {
    const auto r = ui.doc().edit(EditInfo(label), fn);
    if (!r) complain(ui, r.error());
    return r.ok();
}

void select(UiContext& ui, TrackId track, DeviceId device) {
    auto& e = ui.editor();
    e.track = track;
    e.device = device;
    e.notify();
}

std::string labelFor(UiContext& ui, const Ids& devices, const char* one, const char* oneZh, const char* many, const char* manyZh) {
    if (devices.size() == 1) return ui.tr(one, oneZh);
    return ui.tr(std::string(many) + " (" + std::to_string(devices.size()) + ")", std::string(manyZh) + "（" + std::to_string(devices.size()) + "）");
}

// In the order of their chains, without those that are gone.
Ids sorted(UiContext& ui, const Ids& devices) {
    Ids out;
    const auto visit = [&](const Track& t) {
        for (const auto& d : t.devices)
            if (std::find(devices.begin(), devices.end(), d->id) != devices.end()) out.push_back(d->id);
    };
    for (const auto& t : ui.project().tracks) visit(*t);
    visit(*ui.project().master);
    return out;
}

int indexOf(const Track& track, DeviceId device) {
    for (std::size_t i = 0; i < track.devices.size(); ++i)
        if (track.devices[i]->id == device) return static_cast<int>(i);
    return -1;
}

// The state without what does not belong to the sound: which track it listens to, and files, which get another
// name when they are copied into the song.
Json soundOf(const Json& state) {
    if (!state.is_object()) return Json::object();
    Json out = Json::object();
    for (auto it = state.begin(); it != state.end(); ++it) {
        if (it.key() == "sidechain" || it.key() == "sample" || it.key() == "file" || it->is_null()) continue;
        if (it->is_object()) {
            Json inner = soundOf(*it);
            if (!inner.empty()) out[it.key()] = std::move(inner);
        } else {
            out[it.key()] = *it;
        }
    }
    return out;
}

}  // namespace

// ------------------------------------------------------------------------------------------- roles
edit::DeviceRole roleOf(UiContext& ui, const Device& d) {
    using Role = edit::DeviceRole;
    if (const auto* spec = findDeviceSpec(d.type)) return spec->kind == DeviceKind::instrument ? Role::instrument : spec->kind == DeviceKind::noteEffect ? Role::noteEffect : Role::audioEffect;
    if (d.isPlugin())
        if (const auto* info = ui.engine().plugins().resolve(d.plugin)) return info->isInstrument ? Role::instrument : info->isNoteEffect ? Role::noteEffect : Role::audioEffect;
    // Nobody knows what a plug-in is that is not installed. Where the instrument should be, it is the instrument.
    const Track* owner = nullptr;
    if (!d.isPlugin() || ui.project().findDevice(d.id, &owner) == nullptr || owner->type != TrackType::instrument) return Role::audioEffect;
    for (const auto& other : owner->devices) {
        if (other->id == d.id) continue;
        const auto* spec = findDeviceSpec(other->type);
        const auto* info = other->isPlugin() ? ui.engine().plugins().resolve(other->plugin) : nullptr;
        if ((spec != nullptr && spec->kind == DeviceKind::instrument) || (info != nullptr && info->isInstrument)) return Role::audioEffect;
    }
    for (const auto& other : owner->devices) {              // the first of the unknown ones, when no effect is in front of it
        if (other->id == d.id) return Role::instrument;
        const auto* spec = findDeviceSpec(other->type);
        if (spec == nullptr || spec->kind != DeviceKind::noteEffect) return Role::audioEffect;
    }
    return Role::audioEffect;
}

edit::RoleOf roles(UiContext& ui) {
    return [&ui](const Device& d) { return roleOf(ui, d); };
}

const DevicePreset* factoryPresetOf(const Device& device) {
    const auto* spec = findDeviceSpec(device.type);
    if (spec == nullptr) return nullptr;
    const auto it = std::find_if(spec->presets.begin(), spec->presets.end(), [&](const DevicePreset& p) { return p.name == device.name; });
    return it != spec->presets.end() ? &*it : nullptr;
}

std::string nameFor(const UiContext& ui, const Device& device) {
    if (const auto* p = factoryPresetOf(device)) return ui.tr(p->name, p->nameZh);
    if (const auto* spec = findDeviceSpec(device.type); spec != nullptr && device.name == spec->name) return ui.tr(spec->name, spec->nameZh);
    return device.name;
}

// ----------------------------------------------------------------------------------- whole devices
void setBypassed(UiContext& ui, const Ids& devices, bool bypassed) {
    if (devices.empty()) return;
    if (devices.size() == 1) {
        ui.run("device_bypass", {{"device", devices.front().str()}, {"on", bypassed}});
        return;
    }
    attempt(ui, bypassed ? ui.tr("Bypass devices", "旁通设备") : ui.tr("Switch devices on", "启用设备"), [&](Project& p) -> Result<void> {
        for (const DeviceId id : devices)
            if (auto* d = p.editDevice(id)) d->enabled = !bypassed;
        return {};
    });
}

void toggleSolo(UiContext& ui, DeviceId device) {
    const Track* owner = nullptr;
    if (ui.project().findDevice(device, &owner) == nullptr) return;
    Ids others;
    bool anyOn = false;
    for (const auto& d : owner->devices) {
        if (d->id == device || roleOf(ui, *d) == edit::DeviceRole::instrument) continue;       // without its instrument there is nothing to hear
        others.push_back(d->id);
        anyOn |= d->enabled;
    }
    if (others.empty()) return;
    attempt(ui, anyOn ? ui.tr("Bypass all others", "旁通其他设备") : ui.tr("Switch all others on", "启用其他设备"), [&](Project& p) -> Result<void> {
        for (const DeviceId id : others) p.editDevice(id)->enabled = !anyOn;
        p.editDevice(device)->enabled = true;
        return {};
    });
}

void remove(UiContext& ui, const Ids& wanted) {
    const Ids devices = sorted(ui, wanted);
    if (devices.empty()) return;
    if (devices.size() == 1) {
        ui.run("device_remove", {{"device", devices.front().str()}});
        return;
    }
    const Track* owner = nullptr;
    ui.project().findDevice(devices.back(), &owner);
    const TrackId track = owner->id;
    // The one behind the last, so that deleting can go on.
    DeviceId next;
    for (std::size_t i = static_cast<std::size_t>(indexOf(*owner, devices.back())) + 1; i < owner->devices.size() && !next; ++i) next = owner->devices[i]->id;
    for (std::size_t i = owner->devices.size(); i-- > 0 && !next;)
        if (std::find(devices.begin(), devices.end(), owner->devices[i]->id) == devices.end()) next = owner->devices[i]->id;
    if (attempt(ui, labelFor(ui, devices, "Delete device", "删除设备", "Delete devices", "删除设备"), [&](Project& p) -> Result<void> {
            for (const DeviceId id : devices)
                if (auto r = edit::removeDevice(p, id); !r) return r;
            return {};
        }))
        select(ui, track, next);
}

void duplicate(UiContext& ui, const Ids& wanted) {
    const Ids devices = sorted(ui, wanted);
    if (devices.empty()) return;
    if (devices.size() == 1) {
        ui.run("device_duplicate", {{"device", devices.front().str()}});
        return;
    }
    const Track* owner = nullptr;
    ui.project().findDevice(devices.back(), &owner);
    const std::size_t behind = static_cast<std::size_t>(indexOf(*owner, devices.back())) + 1;
    Ids effects;                                            // a track has only one instrument
    for (const DeviceId id : devices)
        if (roleOf(ui, *ui.project().findDevice(id)) != edit::DeviceRole::instrument) effects.push_back(id);
    move(ui, effects, owner->id, behind < owner->devices.size() ? owner->devices[behind]->id : DeviceId{}, true);
}

void replace(UiContext& ui, DeviceId old, Json added) {
    const Track* owner = nullptr;
    if (ui.project().findDevice(old, &owner) == nullptr) return;
    added["track"] = owner->id.str();
    ui.doc().beginGroup(EditInfo(ui.tr("Replace device", "替换设备")));
    // A new instrument takes the place of the old one by itself.
    const bool instrument = roleOf(ui, *ui.project().findDevice(old)) == edit::DeviceRole::instrument;
    if (!instrument) added["before"] = old.str();
    bool done = ui.run("device_add", std::move(added));
    if (done && ui.project().findDevice(old) != nullptr) done = ui.run("device_remove", {{"device", old.str()}});
    if (done) ui.doc().endGroup();
    else ui.doc().cancelGroup();
}

void reload(UiContext& ui, DeviceId device) {
    const Device* d = ui.project().findDevice(device);
    if (d == nullptr || !d->isPlugin()) return;
    // The engine loads a plug-in when a device begins to use it. So the device uses none for a moment.
    const auto use = [&](const std::string& identifier) {
        static_cast<void>(ui.doc().edit(EditInfo(ui.tr("Reload plug-in", "重新加载插件"), Actor::user(), {}, false), [&](Project& p) -> Result<void> {
            p.editDevice(device)->plugin.identifier = identifier;
            return {};
        }));
    };
    const std::string identifier = d->plugin.identifier;
    use({});
    use(identifier);
}

bool move(UiContext& ui, const Ids& wanted, TrackId track, DeviceId before, bool copying) {
    const Ids devices = sorted(ui, wanted);
    if (devices.empty()) return false;
    // In front of one of themselves means in front of whatever comes behind it.
    if (const Track* target = ui.project().findTrack(track); target != nullptr && before && !copying) {
        std::size_t i = static_cast<std::size_t>(std::max(0, indexOf(*target, before)));
        while (i < target->devices.size() && std::find(devices.begin(), devices.end(), target->devices[i]->id) != devices.end()) ++i;
        before = i < target->devices.size() ? target->devices[i]->id : DeviceId{};
    }
    DeviceId last;
    const auto label = copying ? labelFor(ui, devices, "Copy device", "复制设备", "Copy devices", "复制设备") : labelFor(ui, devices, "Move device", "移动设备", "Move devices", "移动设备");
    const bool done = attempt(ui, label, [&](Project& p) -> Result<void> {
        for (const DeviceId id : devices) {
            const Track* target = p.findTrack(track);
            if (target == nullptr) return makeError("not_found", ui.tr("The track is gone.", "轨道已不存在。"));
            const int index = before ? indexOf(*target, before) : static_cast<int>(target->devices.size());
            if (copying) {
                const auto made = edit::duplicateDevice(p, id, roles(ui), track, index);
                if (!made) return made.error();
                last = *made;
            } else {
                if (auto r = edit::moveDevice(p, id, roles(ui), track, index); !r) return r;
                last = id;
            }
        }
        return {};
    });
    if (done) select(ui, track, last);
    return done;
}

// --------------------------------------------------------------------------------------- clipboard
void copy(UiContext& ui, const Ids& wanted) {
    const Ids devices = sorted(ui, wanted);
    if (devices.empty()) return;
    if (std::any_of(devices.begin(), devices.end(), [&](DeviceId id) { return ui.project().findDevice(id)->isPlugin(); })) ui.engine().capturePluginStates();
    Json list = Json::array();
    Json files = Json::object();                            // for pasting into another song, where the ids mean something else
    for (const DeviceId id : devices) {
        Json one = deviceToJson(*ui.project().findDevice(id));
        const std::string text = one.dump();
        for (const auto& m : ui.project().media)
            if (text.find("\"" + m.id.str() + "\"") != std::string::npos) files[m.id.str()] = juce::File::isAbsolutePath(toJuce(m.file)) ? m.file : fromJuce(ui.engine().media().folder().getChildFile(toJuce(m.file)).getFullPathName());
        list.push_back(std::move(one));
    }
    Json text = Json::object();
    text[kClipboardKey] = std::move(list);
    if (!files.empty()) text["files"] = std::move(files);
    clipboard().write(text.dump());
    if (ui.overlay != nullptr) ui.overlay->toast(devices.size() == 1 ? ui.tr("Copied: ", "已复制：") + nameFor(ui, *ui.project().findDevice(devices.front())) : std::to_string(devices.size()) + ui.tr(" devices copied", " 个设备已复制"));
}

namespace {
Json readClipboard() {
    const std::string text = clipboard().read();
    if (text.find(kClipboardKey) == std::string::npos) return {};
    Json json = Json::parse(text, nullptr, false);
    return json.is_object() && json.contains(kClipboardKey) && json[kClipboardKey].is_array() && !json[kClipboardKey].empty() ? json : Json();
}

// Media of another song: its place in the state becomes a path, which device_set_state brings into this song.
void replaceMedia(Json& node, const std::map<std::string, std::string>& paths) {
    if (node.is_string()) {
        if (const auto it = paths.find(node.get<std::string>()); it != paths.end()) node = it->second;
    } else if (node.is_structured()) {
        for (auto& child : node) replaceMedia(child, paths);
    }
}
}  // namespace

bool canPaste(UiContext& ui) { return ui.editor().track && !readClipboard().is_null(); }

bool paste(UiContext& ui, TrackId track, DeviceId before) {
    const Json json = readClipboard();
    if (json.is_null()) {
        if (ui.overlay != nullptr) ui.overlay->toast(ui.tr("There is no device in the clipboard", "剪贴板里没有设备"));
        return false;
    }
    std::map<std::string, std::string> foreign;
    if (const auto files = json.find("files"); files != json.end() && files->is_object())
        for (auto it = files->begin(); it != files->end(); ++it) {
            const auto id = MediaId::parse(it.key());
            const Media* mine = id ? ui.project().findMedia(*id) : nullptr;
            const std::string path = it->is_string() ? it->get<std::string>() : std::string();
            if (mine == nullptr || juce::File(toJuce(path)).getFileName() != juce::File::createFileWithoutCheckingPath(toJuce(mine->file)).getFileName()) foreign[it.key()] = path;
        }
    std::vector<std::pair<DeviceId, Json>> states;          // those that need files from elsewhere
    DeviceId last;
    ui.doc().beginGroup(EditInfo(ui.tr("Paste device", "粘贴设备")));
    bool done = attempt(ui, ui.tr("Paste device", "粘贴设备"), [&](Project& p) -> Result<void> {
        for (const auto& one : json[kClipboardKey]) {
            auto device = deviceFromJson(one);
            if (!device) return device.error();
            const Track* target = p.findTrack(track);
            if (target == nullptr) return makeError("not_found", ui.tr("The track is gone.", "轨道已不存在。"));
            if (!foreign.empty() && device->state->is_object()) {
                Json state = *device->state;
                replaceMedia(state, foreign);
                if (state != *device->state) states.emplace_back(DeviceId{}, std::move(state));
            }
            const bool needsFiles = !states.empty() && !states.back().first;
            const auto id = edit::addDevice(p, track, std::move(*device), roles(ui), before ? indexOf(*target, before) : static_cast<int>(target->devices.size()));
            if (!id) return id.error();
            if (needsFiles) states.back().first = *id;
            last = *id;
        }
        return {};
    });
    for (const auto& [id, state] : states) done = done && ui.run("device_set_state", {{"device", id.str()}, {"state", state}});
    if (done) ui.doc().endGroup();
    else ui.doc().cancelGroup();
    if (done) select(ui, track, last);
    return done;
}

// ------------------------------------------------------------------------------------------ sounds
void randomise(UiContext& ui, DeviceId id) {
    const Device* device = ui.project().findDevice(id);
    const auto* spec = device != nullptr ? findDeviceSpec(device->type) : nullptr;
    if (spec == nullptr) return;
    // What would be out of tune, much louder or silent afterwards stays as it is.
    static const std::set<std::string_view> kKeep = {"volume", "gain", "output", "mix", "ceiling", "makeup", "level", "osc_level", "tune", "fine", "octave", "bend_range", "voices", "velocity", "mode", "one_shot", "key_track", "transpose",
                                                     "osc1_octave", "osc1_semi", "osc1_fine", "osc2_octave", "osc2_semi", "osc2_fine", "interval", "pan", "pan_law", "auto_makeup", "auto_gain", "sc_listen", "freeze", "algorithm", "kit", "root", "scale", "chord"};
    dsp::Random random(static_cast<std::uint32_t>(juce::Time::getHighResolutionTicks()) ^ id.value * 2654435761u);
    std::map<std::string, double> values;
    for (const auto& s : spec->params) {
        if (kKeep.count(s.id) > 0 || s.id.find("ratio") != std::string::npos || s.id.find("fixed") != std::string::npos || s.isToggle()) continue;
        const auto it = device->params.find(s.id);
        const double now = it != device->params.end() ? s.clamp(it->second) : s.def;
        const float first = random.bipolar(), second = random.bipolar(), dice = random.unit();
        if (s.isChoice()) {
            if (dice < 0.12f && s.choices.size() > 2) values[s.id] = std::clamp(now + (first > 0.0f ? 1.0 : -1.0), s.min, s.max);
            continue;
        }
        values[s.id] = s.fromNormal(std::clamp(s.toNormal(now) + 0.09 * (first + second) * 0.5 * 1.6, 0.0, 1.0));
    }
    attempt(ui, ui.tr("Randomise a little", "随机微调"), [&](Project& p) { return edit::setDeviceParams(p, id, values); });
}

void reset(UiContext& ui, DeviceId id) {
    const Device* device = ui.project().findDevice(id);
    if (device == nullptr) return;
    if (factoryPresetOf(*device) != nullptr) {
        ui.run("preset_apply", {{"device", id.str()}, {"preset", device->name}});
        return;
    }
    if (const auto* spec = findDeviceSpec(device->type)) {
        const Device fresh = makeDevice(*spec, spec->presets.empty() ? nullptr : &spec->presets.front());
        attempt(ui, ui.tr("Reset device", "恢复默认设置"), [&](Project& p) -> Result<void> {
            Device& mine = *p.editDevice(id);
            mine.params = fresh.params;
            Json state = *fresh.state;
            if (mine.state->is_object() && mine.state->contains("sidechain")) state["sidechain"] = (*mine.state)["sidechain"];
            mine.state = Cow<Json>(std::move(state));
            return {};
        });
        return;
    }
    attempt(ui, ui.tr("Reset plug-in", "恢复插件初始状态"), [&](Project& p) -> Result<void> {
        Device& mine = *p.editDevice(id);
        mine.params.clear();
        mine.pluginState = Cow<std::string>();
        return {};
    });
}

void savePreset(UiContext& ui, DeviceId id) {
    const Device* device = ui.project().findDevice(id);
    if (device == nullptr || ui.overlay == nullptr) return;
    UiContext* context = &ui;
    ui.overlay->askText(ui.tr("Name of the preset", "预设名称"), nameFor(ui, *device), [context, id](const std::string& name) {
        if (name.empty() || context->project().findDevice(id) == nullptr) return;
        const auto save = [context, id, name](bool replace) {
            if (!context->run("preset_save", {{"device", id.str()}, {"name", name}, {"replace", replace}})) return;
            context->run("device_set", {{"device", id.str()}, {"name", name}});
            context->overlay->toast(context->tr("Saved: ", "已保存预设：") + name, Overlay::Tone::success);
        };
        const auto known = presetsOf(*context, *context->project().findDevice(id));
        const bool exists = std::any_of(known.begin(), known.end(), [&](const Preset& p) { return p.user && p.name == name; });
        if (!exists) {
            save(false);
            return;
        }
        context->overlay->showDialog(context->tr("Replace the preset?", "覆盖预设？"), context->tr(std::string("There is already a preset of this name: "), std::string("已经有同名的预设：")) + name,
                                     {{context->tr("Cancel", "取消"), DialogButton::Role::cancel, {}}, {context->tr("Replace", "覆盖"), DialogButton::Role::primary, [save] { save(true); }}});
    });
}

std::vector<Preset> presetsOf(UiContext& ui, const Device& device) {
    std::vector<Preset> out;
    if (const auto* spec = findDeviceSpec(device.type))
        for (const auto& p : spec->presets) out.push_back({p.name, ui.tr(p.name, p.nameZh), ui.tr(p.category, p.categoryZh), false, &p});
    if (!device.id) return out;
    const auto answer = ui.ask("preset_list", {{"device", device.id.str()}});
    if (!answer) return out;
    for (const auto& p : answer->data.value("presets", Json::array()))
        if (p.value("user", false)) out.push_back({p.value("name", std::string()), p.value("name", std::string()), p.value("category", std::string()), true, nullptr});
    return out;
}

bool isModified(const Device& device) {
    const auto* spec = findDeviceSpec(device.type);
    if (spec == nullptr) return false;
    const DevicePreset* preset = factoryPresetOf(device);
    if (preset == nullptr && device.name != spec->name) return false;     // named by the user, or a preset of the user: nothing to compare with
    const DevicePreset none;
    const DevicePreset& base = preset != nullptr ? *preset : spec->presets.empty() ? none : spec->presets.front();
    for (const auto& s : spec->params) {
        const auto mine = device.params.find(s.id);
        const auto theirs = base.params.find(s.id);
        const double a = mine != device.params.end() ? s.clamp(mine->second) : s.def, b = theirs != base.params.end() ? s.clamp(theirs->second) : s.def;
        if (std::abs(s.toNormal(a) - s.toNormal(b)) > 1.0e-5) return true;
    }
    return soundOf(*device.state) != soundOf(base.state);
}

// ----------------------------------------------------------------------------------------- compare
bool Comparisons::isB(DeviceId device) const {
    const auto it = slots_.find(device);
    return it != slots_.end() && it->second.b;
}

void Comparisons::toggle(DeviceId id) {
    const Device* device = ui_.project().findDevice(id);
    if (device == nullptr) return;
    if (device->isPlugin()) {
        ui_.engine().capturePluginStates();
        device = ui_.project().findDevice(id);
    }
    const Sound now = soundOf(*device);
    auto [it, fresh] = slots_.try_emplace(id, Slot{false, now});
    Slot& slot = it->second;
    if (!fresh) {
        const Sound wanted = slot.other;
        if (!attempt(ui_, ui_.tr("Compare A/B", "A/B 对比"), [&](Project& p) -> Result<void> {
                Device& mine = *p.editDevice(id);
                mine.name = wanted.name;
                mine.params = wanted.params;
                mine.state = wanted.state;
                mine.pluginState = wanted.pluginState;
                return {};
            }))
            return;
    }
    slot.other = now;
    slot.b = !slot.b;
    ui_.requestFrame();
}

void Comparisons::copyToOther(DeviceId id) {
    const Device* device = ui_.project().findDevice(id);
    if (device == nullptr) return;
    if (device->isPlugin()) {
        ui_.engine().capturePluginStates();
        device = ui_.project().findDevice(id);
    }
    slots_[id].other = soundOf(*device);
}

void Comparisons::forgetMissing() {
    for (auto it = slots_.begin(); it != slots_.end();) it = ui_.project().findDevice(it->first) != nullptr ? std::next(it) : slots_.erase(it);
}

}  // namespace bitlody::ui::devices
