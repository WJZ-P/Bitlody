#include "api/commands/support/Sounds.h"

#include "api/commands/support/Paths.h"
#include "api/commands/support/SoundSearch.h"
#include "core/ProjectJson.h"
#include "host/InstrumentFile.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bitlody::cmd {

namespace {

std::string unavailable(Session& session, const Device& device) {
    const auto status = session.engine().deviceStatus(device.id);
    switch (status.state) {
        case DeviceState::loading: return device.name + " is still loading; try again in a moment.";
        case DeviceState::missing: return device.name + " is not installed on this computer" + (status.message.empty() ? "." : ": " + status.message);
        case DeviceState::failed: return device.name + " could not be loaded" + (status.message.empty() ? "." : ": " + status.message);
        case DeviceState::ready: break;
    }
    return {};
}

}  // namespace

// ------------------------------------------------------------------------------------- parameters
DeviceParams::DeviceParams(Session& session, const Device& device) : session_(session), device_(device) {
    if (device.isPlugin()) {
        specs_ = session.engine().deviceParams(device.id);
        return;
    }
    builtin_ = findDeviceSpec(device.type);
    if (builtin_) specs_ = builtin_->params;
}

double DeviceParams::value(const ParamSpec& spec) const {
    if (const auto it = device_.params.find(spec.id); it != device_.params.end()) return it->second;
    return device_.isPlugin() ? session_.engine().paramValue(device_.id, spec.id) : spec.def;
}

std::string DeviceParams::text(const ParamSpec& spec, double value) const {
    if (!device_.isPlugin()) return spec.format(value);
    const auto text = session_.engine().paramText(device_.id, spec.id, value);
    return text.empty() ? spec.format(value) : text;
}

Result<double> DeviceParams::read(const ParamSpec& spec, const Json& value, Warnings& warnings) const {
    // Plug-ins know best what their own texts mean ("800 Hz", "Saw").
    if (device_.isPlugin() && value.is_string())
        if (const auto* plugin = session_.engine().plugin(device_.id)) {
            const auto text = value.get<std::string>();
            const auto share = readShare(value, spec.id);
            if (const auto v = plugin->paramFromText(plugin->paramIndex(spec.id), text)) return std::clamp(*v, 0.0, 1.0);
            if (share) return *share;
            return makeError("invalid_params", spec.id + ": " + device_.name + " does not understand \"" + text + "\".", "Give a number from 0 to 1. It is " + this->text(spec, this->value(spec)) + " now, at " + numberText(this->value(spec)) + ".");
        }
    return readValue(value, spec, spec.id, warnings, this->value(spec));
}

Result<const ParamSpec*> DeviceParams::find(const std::string& name) const& {
    if (specs_.empty()) {
        auto why = unavailable(session_, device_);
        if (why.empty()) why = device_.isPlugin() ? device_.name + " has no parameters, or is not running yet." : "This version of Bitlody does not know the device type \"" + device_.type + "\".";
        return makeError("not_ready", why);
    }
    const auto i = findParam(specs_, name, (device_.id ? device_.id.str() + " " : std::string()) + device_.name);
    if (!i) return i.error();
    return &specs_[static_cast<std::size_t>(*i)];
}

bool DeviceParams::isChanged(const ParamSpec& spec) const {
    const auto it = device_.params.find(spec.id);
    if (it == device_.params.end()) return false;
    return device_.isPlugin() || std::abs(spec.toNormal(it->second) - spec.toNormal(spec.def)) > 1.0e-6;
}

edit::RoleOf roleOf(Session& session) {
    return [&session](const Device& d) {
        if (const auto* spec = findDeviceSpec(d.type)) {
            if (spec->kind == DeviceKind::instrument) return edit::DeviceRole::instrument;
            return spec->kind == DeviceKind::noteEffect ? edit::DeviceRole::noteEffect : edit::DeviceRole::audioEffect;
        }
        if (d.isPlugin())
            if (const auto* info = session.engine().plugins().resolve(d.plugin)) {
                if (info->isInstrument) return edit::DeviceRole::instrument;
                if (info->isNoteEffect) return edit::DeviceRole::noteEffect;
            }
        return edit::DeviceRole::audioEffect;
    };
}

edit::ScaleOf scaleOf() {
    return [](const Device* device, const std::string& param) -> edit::ValueScale {
        std::optional<ParamSpec> spec;
        if (!device) {
            if (const auto* mixer = mixerParam(param)) spec = *mixer;
        } else if (const auto* builtin = findDeviceSpec(device->type)) {
            if (const int i = builtin->paramIndex(param); i >= 0) spec = builtin->params[static_cast<std::size_t>(i)];
        }
        if (!spec) return {};       // plug-ins: already 0..1
        return {[s = *spec](double v) { return s.toNormal(v); }, [s = *spec](double v) { return s.fromNormal(v); }};
    };
}

std::optional<ParamSpec> targetSpec(Session& session, const Project& project, const ParamRef& target) {
    if (!target.device) {
        const auto* spec = mixerParam(target.param);
        return spec ? std::optional<ParamSpec>(*spec) : std::nullopt;
    }
    const Device* device = project.findDevice(target.device);
    if (!device) return std::nullopt;
    const DeviceParams params(session, *device);
    for (const auto& s : params.specs())
        if (s.id == target.param) return s;
    return std::nullopt;
}

std::string targetValueText(Session& session, const Project& project, const ParamRef& target, double value) {
    if (target.device)
        if (const Device* device = project.findDevice(target.device)) {
            const DeviceParams params(session, *device);
            for (const auto& s : params.specs())
                if (s.id == target.param) return params.text(s, value);
            return numberText(value);
        }
    if (target.param == "pan") return panText(value);
    const auto* spec = mixerParam(target.param);
    return spec ? spec->format(value) : numberText(value);
}

std::string targetName(const Project& project, const Track& track, const ParamRef& target) {
    std::string name = track.id.str() + " " + track.name;
    if (target.device) {
        const Device* device = project.findDevice(target.device);
        return name + " / " + target.device.str() + (device ? " " + device->name : "") + " " + target.param;
    }
    if (target.param.substr(0, 5) == "send:")
        if (const auto id = TrackId::parse(target.param.substr(5)))
            if (const Track* to = project.findTrack(*id)) return name + " send to " + id->str() + " " + to->name;
    return name + " " + target.param;
}

const Device* instrumentOf(Session& session, const Track& track) {
    const auto role = roleOf(session);
    for (const auto& d : track.devices)
        if (role(*d) == edit::DeviceRole::instrument) return &*d;
    // A plug-in that is not installed here has no known role, but an instrument track needs an instrument.
    if (track.type == TrackType::instrument)
        for (const auto& d : track.devices)
            if (d->isPlugin() && !session.engine().plugins().resolve(d->plugin)) return &*d;
    return nullptr;
}

bool isDrumKit(Session& session, const Track& track) {
    const Device* d = instrumentOf(session, track);
    const DeviceSpec* spec = d ? findDeviceSpec(d->type) : nullptr;
    return spec && spec->noteNames && !spec->noteNames(*d->state).empty();
}

DeviceKind kindOf(const PluginInfo& p) noexcept { return p.isInstrument ? DeviceKind::instrument : p.isNoteEffect ? DeviceKind::noteEffect : DeviceKind::audioEffect; }

std::string deviceKindText(const Device& d) { return d.isPlugin() ? d.plugin.name + (d.plugin.format.empty() ? "" : " (" + d.plugin.format + ")") : d.type; }

// ---------------------------------------------------------------------------------------- presets
bool sameKind(const Device& a, const Device& b) noexcept {
    return a.type == b.type && (!a.isPlugin() || a.plugin.identifier == b.plugin.identifier || (a.plugin.name == b.plugin.name && a.plugin.vendor == b.plugin.vendor));
}

juce::File PresetStore::fileFor(const UserPreset& p) const {
    const auto owner = p.device.isPlugin() ? p.device.plugin.name : p.device.type;
    return folder_.getChildFile(juce::File::createLegalFileName(toJuce(owner + " - " + p.name)) + ".json");
}

const std::vector<UserPreset>& PresetStore::all() {
    if (folder_ == juce::File() || !folder_.isDirectory()) return items_;
    const auto changed = folder_.getLastModificationTime();
    if (loaded_ && changed == read_) return items_;
    items_.clear();
    for (const auto& file : folder_.findChildFiles(juce::File::findFiles, false, "*.json")) {
        const Json j = Json::parse(fromJuce(file.loadFileAsString()), nullptr, false);
        if (!j.is_object() || !j.contains("device") || !j.contains("name") || !j["name"].is_string()) continue;
        auto device = deviceFromJson(j["device"]);
        if (!device) continue;
        device->id = {};
        const auto category = j.find("category");
        juce::File instrument;
        if (const auto it = j.find("instrument_file"); it != j.end() && it->is_string()) {
            const auto path = toJuce(it->get<std::string>());
            if (juce::File::isAbsolutePath(path)) instrument = juce::File(path);
        }
        items_.push_back({j["name"].get<std::string>(), category != j.end() && category->is_string() ? category->get<std::string>() : std::string(), std::move(*device), instrument});
    }
    std::stable_sort(items_.begin(), items_.end(), [](const UserPreset& a, const UserPreset& b) { return lowerCase(a.name) < lowerCase(b.name); });
    read_ = changed;
    loaded_ = true;
    return items_;
}

Result<const UserPreset*> PresetStore::linkedInstrument(const PluginRef& plugin, const juce::File& file) {
    if (!file.hasFileExtension("nki") || plugin.identifier.empty() || !host::isKontakt(plugin)) return nullptr;
    const UserPreset* linked = nullptr;
    for (const auto& p : all()) {
        if (p.instrumentFile != file || !p.device.isPlugin() || p.device.plugin.identifier != plugin.identifier || !host::isKontakt(p.device.plugin)) continue;
        if (linked) return makeError("ambiguous", "More than one Kontakt preset is linked to " + pathText(file) + ".", "Use preset_apply by name or keep only one association.");
        if (p.device.pluginState->empty()) return makeError("invalid_file", "The linked preset has no Kontakt state.", "Save the loaded rack again with preset_save.");
        linked = &p;
    }
    return linked;
}

Result<void> PresetStore::save(UserPreset preset, bool replace) {
    all();
    preset.device.id = {};
    if (preset.instrumentFile != juce::File()) {
        if (!preset.instrumentFile.hasFileExtension("nki") || !preset.device.isPlugin() || !host::isKontakt(preset.device.plugin) || preset.device.plugin.identifier.empty())
            return makeError("wrong_type", "Only a Kontakt VST3 preset can be associated with an .nki file.");
        if (preset.device.pluginState->empty()) return makeError("not_ready", "Kontakt returned no rack state.", "Load the instrument in Kontakt first.");
        const auto linked = linkedInstrument(preset.device.plugin, preset.instrumentFile);
        if (!linked) return linked.error();
        if (*linked && !sameName((*linked)->name, preset.name)) return makeError("exists", "This file is already linked to preset \"" + (*linked)->name + "\".", "Update that preset by name with replace, or remove its link first.");
    }
    const auto same = std::find_if(items_.begin(), items_.end(), [&](const UserPreset& p) { return sameKind(p.device, preset.device) && sameName(p.name, preset.name); });
    if (same != items_.end() && !replace) return makeError("exists", "There is already a preset \"" + same->name + "\" for this device.", "Choose another name, or set \"replace\" to true.");
    if (folder_ != juce::File()) {
        folder_.createDirectory();
        Json j = {{"format", "bitlody-preset"}, {"version", 1}, {"name", preset.name}, {"category", preset.category}, {"device", deviceToJson(preset.device)}};
        if (preset.instrumentFile != juce::File()) j["instrument_file"] = pathText(preset.instrumentFile);
        const auto file = fileFor(same != items_.end() ? *same : preset);
        if (!file.replaceWithText(toJuce(prettyJson(j)), false, false, "\n")) return makeError("write_failed", "Could not write " + pathText(file) + ".", "Check that the settings folder is writable.");
        loaded_ = false;
    }
    if (same != items_.end()) *same = std::move(preset);
    else items_.push_back(std::move(preset));
    return {};
}

Result<void> PresetStore::remove(const Device& device, const std::string& name) {
    all();
    const auto it = std::find_if(items_.begin(), items_.end(), [&](const UserPreset& p) { return sameKind(p.device, device) && sameName(p.name, name); });
    if (it == items_.end()) return makeError("not_found", "There is no user preset \"" + name + "\" for this device.", "Factory presets cannot be deleted.");
    if (folder_ != juce::File() && !fileFor(*it).deleteFile()) return makeError("write_failed", "Could not delete " + pathText(fileFor(*it)) + ".");
    items_.erase(it);
    return {};
}

// ----------------------------------------------------------------------------------------- sounds
namespace {

Sound fromBuiltin(const DeviceSpec& spec, const DevicePreset* preset) {
    Sound s;
    s.device = makeDevice(spec, preset);
    s.kind = spec.kind;
    if (preset) s.device.name = s.preset = preset->name;
    return s;
}

Sound fromPlugin(const PluginInfo& info) {
    Sound s;
    s.device.type = "plugin";
    s.device.name = info.ref.name;
    s.device.plugin = info.ref;
    s.kind = kindOf(info);
    return s;
}

Sound fromUser(const UserPreset& p, DeviceKind kind) {
    Sound s;
    s.device = p.device;
    s.device.name = s.preset = p.name;
    s.kind = kind;
    return s;
}

const DevicePreset* presetNamed(const DeviceSpec& spec, std::string_view name) {
    for (const auto& p : spec.presets)
        if (sameName(p.name, name) || (!p.nameZh.empty() && p.nameZh == trimmed(name))) return &p;
    return nullptr;
}

const DeviceSpec* builtinNamed(std::string_view name) {
    for (const auto& d : builtinDevices())
        if (sameName(d.type, name) || sameName(d.name, name) || d.nameZh == trimmed(name)) return &d;
    return nullptr;
}

}  // namespace

Result<Sound> findSound(Session& session, PresetStore& presets, const std::string& text, std::optional<DeviceKind> kind) {
    const std::string_view name = trimmed(text);
    if (name.empty()) return makeError("invalid_params", "The name of the sound is empty.", "library_search finds devices, presets and plug-ins.");
    const auto wanted = [&](DeviceKind k) { return !kind || *kind == k; };
    const auto wrongKind = [&](const std::string& what, DeviceKind k) {
        static const auto word = [](DeviceKind d) { return d == DeviceKind::instrument ? "an instrument" : d == DeviceKind::noteEffect ? "a note effect" : "an audio effect"; };
        return makeError("wrong_kind", what + " is " + word(k) + ", not " + word(*kind) + ".", k == DeviceKind::instrument ? "Put it on a track with track_edit." : "Add it behind the instrument with device_edit.");
    };
    const auto installed = session.engine().plugins().plugins();

    // ---- "device: preset"
    for (const char separator : {':', '/'})
        if (const auto at = name.find(separator); at != std::string_view::npos && at > 0 && at + 1 < name.size()) {
            const auto left = trimmed(name.substr(0, at)), right = trimmed(name.substr(at + 1));
            if (const auto* spec = builtinNamed(left)) {
                Device plain;
                plain.type = spec->type;
                auto found = findPreset(presets, plain, std::string(right));
                if (found && !wanted(spec->kind)) return wrongKind(std::string(name), spec->kind);
                return found;
            }
            for (const auto& info : installed)
                if (sameName(info.ref.name, left)) return findPreset(presets, fromPlugin(info).device, std::string(right));
        }

    // ---- A device
    if (const auto* spec = builtinNamed(name)) return wanted(spec->kind) ? Result<Sound>(fromBuiltin(*spec, nullptr)) : Result<Sound>(wrongKind(std::string(name), spec->kind));

    // ---- A preset of any device
    std::vector<std::pair<std::string, Sound>> hits;
    std::optional<DeviceKind> otherKind;
    for (const auto& spec : builtinDevices())
        if (const auto* preset = presetNamed(spec, name)) {
            if (wanted(spec.kind)) hits.emplace_back(spec.type + ": " + preset->name, fromBuiltin(spec, preset));
            else otherKind = spec.kind;
        }
    for (const auto& p : presets.all())
        if (sameName(p.name, name)) {
            const auto* spec = findDeviceSpec(p.device.type);
            const auto* info = p.device.isPlugin() ? session.engine().plugins().resolve(p.device.plugin) : nullptr;
            const auto k = spec ? spec->kind : info ? kindOf(*info) : kind.value_or(DeviceKind::instrument);
            if (wanted(k)) hits.emplace_back(deviceKindText(p.device) + ": " + p.name, fromUser(p, k));
            else otherKind = k;
        }
    if (hits.size() == 1) return std::move(hits.front().second);
    if (hits.size() > 1) {
        std::vector<std::string> labels;
        for (const auto& h : hits) labels.push_back("\"" + h.first + "\"");
        return makeError("ambiguous", "Several devices have a preset \"" + std::string(name) + "\".", "Say which one: " + joined(labels) + ".");
    }

    // ---- A plug-in
    for (const auto& info : installed)
        if (sameName(info.ref.name, name) || info.ref.identifier == name || sameName(info.ref.vendor + " " + info.ref.name, name))
            return wanted(kindOf(info)) ? Result<Sound>(fromPlugin(info)) : Result<Sound>(wrongKind(info.ref.name, kindOf(info)));
    if (otherKind) return wrongKind("\"" + std::string(name) + "\"", *otherKind);

    if (const auto* similar = similarBuiltin(name))
        return makeError("missing_plugin", "\"" + std::string(name) + "\" is not installed.", "The built-in \"" + similar->type + "\" (" + similar->name + ") comes closest; library_search lists its presets.");
    // Names that are written almost the same, otherwise what has the same words in it.
    std::vector<std::string> known, nearby;
    for (const auto& spec : builtinDevices()) {
        if (!wanted(spec.kind)) continue;
        known.push_back(spec.type);
        for (const auto& p : spec.presets) known.push_back(spec.type + ": " + p.name);
    }
    for (const auto& info : installed)
        if (wanted(kindOf(info))) known.push_back(info.ref.name);
    nearby = closest(name, known, 4);
    if (nearby.empty())
        for (const auto& hit : searchSounds(session, presets, searchWords(std::string(name)), kind))
            if (nearby.size() < 4) nearby.push_back(hit.use);
    return makeError("not_found", "There is no device, preset or plug-in \"" + std::string(name) + "\".", nearby.empty() ? "library_search finds sounds by what they are good for, e.g. \"warm bass\"." : "Nearest: \"" + joined(nearby, "\", \"") + "\".");
}

Result<Sound> findPreset(PresetStore& presets, const Device& device, const std::string& name) {
    const auto* spec = findDeviceSpec(device.type);
    for (const auto& p : presets.all())
        if (sameKind(p.device, device) && sameName(p.name, name)) return fromUser(p, spec ? spec->kind : DeviceKind::audioEffect);
    std::vector<std::string> names;
    if (spec) {
        if (const auto* preset = presetNamed(*spec, name)) return fromBuiltin(*spec, preset);
        for (const auto& p : spec->presets) names.push_back(p.name);
    }
    for (const auto& p : presets.all())
        if (sameKind(p.device, device)) names.push_back(p.name);
    const std::string owner = spec ? spec->name : device.name;
    return makeError("not_found", owner + " has no preset \"" + name + "\".", names.empty() ? "It has no presets yet; preset_save stores one." : suggestion(name, names, "Presets"));
}

void applyPreset(PresetStore& presets, Device& device, const Sound& preset) {
    const auto* spec = findDeviceSpec(device.type);
    const bool wasNamedByUs = device.name.empty() || (spec && (device.name == spec->name || presetNamed(*spec, device.name))) || (device.isPlugin() && device.name == device.plugin.name)
        || std::any_of(presets.all().begin(), presets.all().end(), [&](const UserPreset& p) { return sameKind(p.device, device) && p.name == device.name; });
    // The side-chain input belongs to the song and not to the sound.
    const Json sidechain = device.state->is_object() ? device.state->value("sidechain", Json()) : Json();
    device.params = preset.device.params;
    device.state = preset.device.state;
    device.pluginState = preset.device.pluginState;
    if (!sidechain.is_null()) {
        Json& state = device.state.edit();
        if (!state.is_object()) state = Json::object();
        state["sidechain"] = sidechain;
    }
    if (wasNamedByUs && !preset.preset.empty()) device.name = preset.preset;
}

}  // namespace bitlody::cmd
