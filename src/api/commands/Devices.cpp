// device_edit, the single commands for devices, and presets.
#include "api/commands/Commands.h"
#include "api/commands/support/Describe.h"
#include "api/commands/support/MediaFiles.h"
#include "api/commands/support/Operations.h"

#include <algorithm>

namespace bitlody::cmd {

namespace {

// What an operation touched: the parameters by id with their old values as text.
struct Touched {
    DeviceId id;
    std::vector<std::pair<std::string, std::string>> before;
    bool isNew = false;
};

// `d7 filter on t5 Bass: cutoff 800 Hz (was 2.00 kHz), resonance 30 %`
std::string touchedText(Session& session, const Project& p, const Touched& t) {
    std::string s = deviceText(session, p, t.id);
    const Device* d = p.findDevice(t.id);
    if (!d) return s;
    const DeviceParams params(session, *d);
    std::vector<std::string> values;
    for (const auto& [name, old] : t.before)
        for (const auto& spec : params.specs())
            if (spec.id == name) {
                const auto now = params.text(spec, params.value(spec));
                values.push_back(name + " " + now + (t.isNew || now == old ? "" : " (was " + old + ")"));
            }
    if (!values.empty()) s += ": " + joined(values);
    return s;
}

Outcome deviceOutcome(EditScope& s, Touched touched) {
    Outcome out;
    const Track* owner = nullptr;
    s.song.findDevice(touched.id, &owner);
    out.data = {{"device", touched.id.str()}, {"track", owner ? owner->id.str() : std::string()}};
    Session& session = s.session();
    out.text = [&session, touched](const Project& p) { return touchedText(session, p, touched); };
    return out;
}

std::function<void(EditorState&)> selecting(DeviceId id, TrackId track) {
    return [id, track](EditorState& e) {
        e.track = track;
        e.device = id;
    };
}

// True when what `from` plays reaches `to`: through groups, sends and the master.
bool flowsInto(const Project& p, TrackId from, TrackId to) {
    std::vector<TrackId> open{from}, seen;
    while (!open.empty()) {
        const TrackId id = open.back();
        open.pop_back();
        if (id == to) return true;
        if (std::find(seen.begin(), seen.end(), id) != seen.end()) continue;
        seen.push_back(id);
        const Track* t = p.findTrack(id);
        if (!t || t->type == TrackType::master) continue;
        open.push_back(t->parent ? t->parent : p.master->id);
        for (const auto& send : t->sends) open.push_back(send.target);
    }
    return false;
}

// How errors call a device: one that this call was going to add has an id nobody will ever see.
std::string nameInErrors(const EditScope& s, const Device& d) { return s.context.project().findDevice(d.id) ? deviceName(d) : "the new " + deviceKindText(d); }

Result<void> putSidechain(EditScope& s, DeviceId id, const std::string& source) {
    const Track* owner = nullptr;
    const Device* d = s.song.findDevice(id, &owner);
    const auto* spec = findDeviceSpec(d->type);
    if (spec && spec->stateHelp.find("\"sidechain\"") == std::string::npos) {
        std::vector<std::string> able;
        for (const auto& other : builtinDevices())
            if (other.stateHelp.find("\"sidechain\"") != std::string::npos) able.push_back(other.type);
        return makeError("wrong_type", "sidechain: " + nameInErrors(s, *d) + " cannot listen to another track.", able.empty() ? "" : "These can: " + joined(able) + ".");
    }
    Json state = d->state->is_object() ? *d->state : Json::object();
    if (sameName(source, "none") || trimmed(source).empty()) {
        state.erase("sidechain");
    } else {
        const auto from = findTrack(s.song, source);
        if (!from) return from.error();
        if (flowsInto(s.song, owner->id, *from)) return makeError("wrong_type", "sidechain: " + trackName(s.song, *from) + " contains the sound of " + trackName(*owner) + " itself.", "Choose the track that should trigger the effect, e.g. the kick.");
        state["sidechain"] = from->str();
    }
    s.song.editDevice(id)->state.edit() = std::move(state);
    return {};
}

// Everything named in a patch should be something the device knows; typing errors would go unnoticed.
void checkStateNames(const Json& patch, const DeviceSpec& spec, Warnings& warnings) {
    for (auto it = patch.begin(); it != patch.end(); ++it) {
        if (spec.stateHelp.find(it.key()) == std::string::npos) warnings.add("state: " + spec.type + " does not know \"" + it.key() + "\". device_info with {\"device\":\"" + spec.type + "\"} explains its state.", Warnings::Level::serious);
        else if (it->is_object()) checkStateNames(*it, spec, warnings);
    }
}

Result<void> putState(EditScope& s, DeviceId id, Json patch) {
    const Device* d = s.song.findDevice(id);
    if (d->isPlugin()) return makeError("wrong_type", "state: " + nameInErrors(s, *d) + " is a plug-in; what it stores is its own secret.", "Change its parameters; device_info lists them.");
    const auto* spec = findDeviceSpec(d->type);
    if (!spec) return makeError("not_ready", "This version of Bitlody does not know the device type \"" + d->type + "\".");
    if (spec->stateHelp.empty()) return makeError("wrong_type", spec->name + " has no state, only parameters.", "Give them in \"params\"; device_info lists them.");
    checkStateNames(patch, *spec, s.warnings);
    // The source of the side-chain may be given by name, and must be a possible one.
    std::string sidechain;
    const bool listens = patch.contains("sidechain");
    if (listens) {
        sidechain = patch["sidechain"].is_string() ? patch["sidechain"].get<std::string>() : "none";
        patch.erase("sidechain");
    }
    if (auto r = importSamples(s, patch); !r) return r;
    Json state = d->state->is_object() ? *d->state : Json::object();
    state.merge_patch(patch);
    s.song.editDevice(id)->state.edit() = std::move(state);
    return listens ? putSidechain(s, id, sidechain) : Result<void>();
}

Result<void> putParams(EditScope& s, Touched& touched, const Json& wanted) {
    const Track* owner = nullptr;
    const Device* d = s.song.findDevice(touched.id, &owner);
    Device shown = *d;
    if (!s.context.project().findDevice(d->id)) shown.id = {};      // see nameInErrors()
    const DeviceParams params(s.session(), shown);
    std::map<std::string, double> values;
    std::vector<Problem> problems;
    for (auto it = wanted.begin(); it != wanted.end(); ++it) {
        if (it->is_null()) continue;
        const auto spec = params.find(it.key());
        if (!spec) {
            problems.push_back({{}, spec.error()});
            if (params.specs().empty()) break;          // not loaded: the same for every parameter
            continue;
        }
        const auto v = params.read(**spec, *it, s.warnings);
        if (!v) {
            problems.push_back({{}, v.error()});
            continue;
        }
        touched.before.emplace_back((*spec)->id, params.text(**spec, params.value(**spec)));
        values[(*spec)->id] = *v;
        for (const auto& lane : owner->automation)
            if (lane->enabled && !lane->points.empty() && lane->target == ParamRef{touched.id, (*spec)->id})
                s.warnings.add((*spec)->id + " of " + deviceName(*d) + " is automated (" + lane->id.str() + "), so the new value is not heard.", Warnings::Level::serious);
    }
    if (!problems.empty()) return combined(problems);
    return edit::setDeviceParams(s.song, touched.id, values);
}

// What "add" and "set" have in common. The preset comes first, so that single values can refine it.
Result<void> putFields(EditScope& s, const Args& a, Memory& memory, Touched& touched) {
    if (a.has("preset")) {
        PresetStore& presets = memory.presets(s.session());
        const auto preset = findPreset(presets, *s.song.findDevice(touched.id), a.text("preset"));
        if (!preset) return preset.error();
        Device& d = *s.song.editDevice(touched.id);
        applyPreset(presets, d, *preset);
        if (d.state->is_object())
            if (auto r = importSamples(s, d.state.edit()); !r) return r;
    }
    if (a.has("state"))
        if (auto r = putState(s, touched.id, a["state"]); !r) return r;
    if (a.has("sidechain"))
        if (auto r = putSidechain(s, touched.id, a.text("sidechain")); !r) return r;
    if (a.has("params"))
        if (auto r = putParams(s, touched, a["params"]); !r) return r;
    if (a.has("name")) {
        const std::string name(trimmed(a.text("name")));
        if (name.empty()) return makeError("invalid_params", "name: a device needs a name.");
        s.song.editDevice(touched.id)->name = name;
    }
    if (a.has("on")) s.song.editDevice(touched.id)->enabled = a.boolean("on");
    return {};
}

// "before": a device of the track, as an index for core/Edit.h; -1 = the end.
Result<int> readBefore(EditScope& s, const Args& a, TrackId track) {
    if (!a.has("before")) return -1;
    const auto id = findDevice(s.song, a.text("before"), track);
    if (!id) return id.error();
    const auto& devices = s.song.findTrack(track)->devices;
    return static_cast<int>(std::find_if(devices.begin(), devices.end(), [&](const auto& d) { return d->id == *id; }) - devices.begin());
}

// ------------------------------------------------------------------------------------- operations
Result<Outcome> addOne(EditScope& s, const Args& a, Memory& memory) {
    const auto track = s.track(a);
    if (!track) return track.error();
    const auto sound = findSound(s.session(), memory.presets(s.session()), a.text("device"));
    if (!sound) return sound.error();
    const auto index = readBefore(s, a, *track);
    if (!index) return index.error();
    const Track before = *s.song.findTrack(*track);
    const auto id = edit::addDevice(s.song, *track, sound->device, roleOf(s.session()), *index);
    if (!id) return id.error();
    if (Device& d = *s.song.editDevice(*id); d.state->is_object())
        if (auto r = importSamples(s, d.state.edit()); !r) return r.error();
    if (sound->device.isPlugin() && a.has("params"))
        return makeError("not_ready", sound->device.name + " is loaded after it was added, so its parameters are not known yet.", "Add it without \"params\", then set them in a second call.");
    for (const auto& old : before.devices)
        if (!s.song.findDevice(old->id)) {
            const auto lanes = std::count_if(before.automation.begin(), before.automation.end(), [&](const auto& l) { return l->target.device == old->id; });
            s.warnings.add("Replaced the instrument " + deviceName(*old) + (lanes > 0 ? " and its automation (" + plural(lanes, "lane") + ")" : "") + ".", lanes > 0 ? Warnings::Level::serious : Warnings::Level::hint);
        }
    Touched touched{*id, {}, true};
    if (auto r = putFields(s, a, memory, touched); !r) return r.error();
    Outcome out = deviceOutcome(s, std::move(touched));
    out.select = selecting(*id, *track);
    return out;
}

Result<Outcome> setOne(EditScope& s, const Args& a, Memory& memory) {
    const auto id = s.device(a);
    if (!id) return id.error();
    Touched touched{*id, {}};
    if (auto r = putFields(s, a, memory, touched); !r) return r.error();
    return deviceOutcome(s, std::move(touched));
}

// Where a device goes when it is moved or copied to another track.
Result<TrackId> readTarget(EditScope& s, const Args& a, DeviceId id) {
    if (a.has("to_track")) return findTrack(s.song, a.text("to_track"));
    const Track* owner = nullptr;
    s.song.findDevice(id, &owner);
    return owner->id;
}

Result<Outcome> moveOne(EditScope& s, const Args& a) {
    const auto id = s.device(a);
    if (!id) return id.error();
    const auto track = readTarget(s, a, *id);
    if (!track) return track.error();
    const auto role = roleOf(s.session());
    int index = -1;
    if (a.has("before")) {
        const auto at = readBefore(s, a, *track);
        if (!at) return at.error();
        index = *at;
    } else if (a.has("by")) {
        const auto& devices = s.song.findTrack(*track)->devices;
        const auto own = static_cast<int>(std::find_if(devices.begin(), devices.end(), [&](const auto& d) { return d->id == *id; }) - devices.begin());
        const int wanted = std::clamp(own + a.integer("by"), 0, static_cast<int>(devices.size()) - 1);
        index = wanted <= own ? wanted : wanted + 1;
    } else if (!a.has("to_track")) {
        return makeError("invalid_params", "Where should the device go?", "Give \"before\" (a device), \"to_track\", or \"by\" (places, negative = earlier).");
    }
    if (auto r = edit::moveDevice(s.song, *id, role, *track, index); !r) return r.error();
    Outcome out = deviceOutcome(s, {*id, {}});
    Session& session = s.session();
    out.text = [&session, id = *track](const Project& p) { return trackName(p, id) + ": " + chainText(session, p, *p.findTrack(id)); };
    out.select = selecting(*id, *track);
    return out;
}

Result<Outcome> duplicateOne(EditScope& s, const Args& a) {
    const auto id = s.device(a);
    if (!id) return id.error();
    const auto track = readTarget(s, a, *id);
    if (!track) return track.error();
    const auto copy = edit::duplicateDevice(s.song, *id, roleOf(s.session()), *track);
    if (!copy) return copy.error();
    Outcome out = deviceOutcome(s, {*copy, {}});
    out.select = selecting(*copy, *track);
    return out;
}

Result<Outcome> removeOne(EditScope& s, const Args& a) {
    const auto id = s.device(a);
    if (!id) return id.error();
    const Track* owner = nullptr;
    const Device gone = *s.song.findDevice(*id, &owner);
    const TrackId track = owner->id;
    // The next device in the chain is selected, so that several can be deleted one after the other.
    const auto& devices = owner->devices;
    const auto at = std::find_if(devices.begin(), devices.end(), [&](const auto& d) { return d->id == *id; });
    const DeviceId next = at + 1 != devices.end() ? (*(at + 1))->id : at != devices.begin() ? (*(at - 1))->id : DeviceId{};
    const auto lanes = std::count_if(owner->automation.begin(), owner->automation.end(), [&](const auto& l) { return l->target.device == *id; });
    if (auto r = edit::removeDevice(s.song, *id); !r) return r.error();
    Outcome out;
    out.data = {{"removed", id->str()}, {"track", track.str()}};
    out.text = [line = "removed " + deviceName(gone) + (lanes > 0 ? " and " + plural(lanes, "automation lane") : ""), track](const Project& p) { return line + " from " + trackName(p, track); };
    out.select = selecting(next, track);
    return out;
}

Result<Outcome> bypassOne(EditScope& s, const Args& a) {
    const auto id = s.device(a);
    if (!id) return id.error();
    Device& d = *s.song.editDevice(*id);
    d.enabled = a.has("on") ? !a.boolean("on") : !d.enabled;
    Outcome out = deviceOutcome(s, {*id, {}});
    out.data["bypassed"] = !d.enabled;
    return out;
}

Result<Outcome> setOneParam(EditScope& s, const Args& a) {
    const auto id = s.device(a);
    if (!id) return id.error();
    Touched touched{*id, {}};
    if (auto r = putParams(s, touched, {{a.text("param"), a["value"]}}); !r) return r.error();
    Outcome out = deviceOutcome(s, touched);
    const auto& param = touched.before.front().first;
    out.data["param"] = param;
    out.data["value"] = s.song.findDevice(*id)->params.at(param);
    return out;
}

Result<Outcome> setOneState(EditScope& s, const Args& a) {
    const auto id = s.device(a);
    if (!id) return id.error();
    if (auto r = putState(s, *id, a["state"]); !r) return r.error();
    return deviceOutcome(s, {*id, {}});
}

// ---------------------------------------------------------------------------------------- presets
struct PresetEntry {
    std::string name, category, owner;      // owner: type of the device, or name of the plug-in
    bool user = false;
};
std::vector<PresetEntry> presetsFor(PresetStore& store, const Device& device) {
    std::vector<PresetEntry> out;
    const auto* spec = findDeviceSpec(device.type);
    if (spec)
        for (const auto& p : spec->presets) out.push_back({p.name, p.category, spec->type, false});
    for (const auto& p : store.all())
        if (sameKind(p.device, device)) out.push_back({p.name, p.category, spec ? spec->type : device.plugin.name, true});
    return out;
}

Result<Outcome> applyOne(EditScope& s, const Args& a, Memory& memory) {
    const auto id = s.device(a);
    if (!id) return id.error();
    PresetStore& presets = memory.presets(s.session());
    std::string name = a.text("preset");
    if (!a.has("preset")) {
        if (!a.has("step")) return makeError("invalid_params", "Which preset?", "preset_list shows them.");
        // Continues from the preset the device is named after.
        const Device& d = *s.song.findDevice(*id);
        const auto all = presetsFor(presets, d);
        if (all.empty()) return makeError("not_found", deviceName(d) + " has no presets.", "preset_save stores one.");
        const auto now = std::find_if(all.begin(), all.end(), [&](const auto& p) { return p.name == d.name; });
        const auto count = static_cast<Tick>(all.size());
        const Tick next = now == all.end() ? (a.integer("step") > 0 ? 0 : count - 1) : floorMod(static_cast<Tick>(now - all.begin()) + a.integer("step"), count);
        name = all[static_cast<std::size_t>(next)].name;
    }
    Touched touched{*id, {}};
    if (auto r = putFields(s, Args({{"preset", name}}), memory, touched); !r) return r.error();
    Outcome out = deviceOutcome(s, touched);
    out.data["preset"] = name;
    return out;
}

Result<DeviceId> selectedDevice(CommandContext& context, const Args& args) {
    Warnings warnings;
    Project copy = context.project();
    return EditScope{context, copy, warnings, true}.device(args);
}

CommandResult savePreset(CommandContext& context, const Args& args, Memory& memory) {
    const auto id = selectedDevice(context, args);
    if (!id) return id.error();
    const std::string name(trimmed(args.text("name")));
    if (name.empty()) return makeError("invalid_params", "name: a preset needs a name.");
    // What the user turned in the window of a plug-in is only in the plug-in until now.
    if (context.project().findDevice(*id)->isPlugin() && !context.isProposal()) context.session.engine().capturePluginStates();
    UserPreset preset{name, std::string(trimmed(args.text("category"))), *context.project().findDevice(*id)};
    PresetStore& store = memory.presets(context.session);
    if (preset.device.state->is_object()) {
        Json& state = preset.device.state.edit();
        state.erase("sidechain");
        const auto samples = store.folder() == juce::File() ? juce::File() : store.folder().getChildFile("Samples");
        if (auto r = exportSamples(context.session, context.project(), state, samples); !r) return r.error();
    }
    const std::string kind = deviceKindText(preset.device);
    if (auto r = store.save(std::move(preset), args.boolean("replace")); !r) return r.error();
    return answer({{"preset", name}, {"device", kind}}, "saved preset \"" + name + "\" for " + kind);
}

CommandResult removePreset(CommandContext& context, const Args& args, Memory& memory) {
    PresetStore& store = memory.presets(context.session);
    const auto text = args.text("device");
    const auto name = args.text("name");
    for (const auto& p : store.all())
        if (sameName(p.name, name) && (sameName(p.device.type, text) || sameName(p.device.plugin.name, text))) {
            const Device device = p.device;
            if (auto r = store.remove(device, name); !r) return r.error();
            return answer({{"removed", name}}, "deleted preset \"" + name + "\" of " + deviceKindText(device));
        }
    return makeError("not_found", "There is no user preset \"" + name + "\" for \"" + text + "\".", "Factory presets cannot be deleted. preset_list shows which are yours.");
}

CommandResult listPresets(CommandContext& context, const Args& args, Memory& memory) {
    PresetStore& store = memory.presets(context.session);
    Device device;
    const auto text = args.text("device");
    const auto* spec = args.has("device") ? findDeviceSpec(std::string(trimmed(text))) : nullptr;
    if (spec) {
        device.type = spec->type;
    } else {
        const auto id = selectedDevice(context, args);
        if (!id) return id.error();
        device = *context.project().findDevice(*id);
    }
    Json list = Json::array();
    std::vector<std::string> lines;
    std::string category;
    for (const auto& p : presetsFor(store, device)) {
        list.push_back({{"name", p.name}, {"category", p.category}, {"user", p.user}});
        const std::string heading = p.user ? "Yours" : p.category.empty() ? "Other" : p.category;
        if (lines.empty() || heading != category) {
            lines.push_back(heading + ": " + p.name);
            category = heading;
        } else {
            lines.back() += ", " + p.name;
        }
    }
    return answer({{"device", deviceKindText(device)}, {"presets", std::move(list)}}, lines.empty() ? deviceKindText(device) + " has no presets." : "Presets of " + deviceKindText(device) + "\n" + joined(lines, "\n"));
}

}  // namespace

void addDeviceCommands(CommandRegistry& registry, const MemoryPtr& memory) {
    const auto target = [](const char* text = "Device id, type or name, or \"instrument\"") { return optional("device", schema::text(text)); };
    const auto selected = optional("device", schema::text("Device id or name. Default: the selected device"));
    const auto track = untyped("track", "Track id or name");
    const auto params = optional("params", schema::map(Json::object(), "Values with units, {\"cutoff\":\"800Hz\",\"resonance\":\"30%\"}; see device_info"));
    const auto preset = optional("preset", schema::text("Preset of this device, applied before params"));
    const auto state = optional("state", schema::map(Json::object(), "Changes to the extra data of a device (pads, samples, drawn waves); null removes; see device_info"));
    const auto name = optional("name", schema::text({}));
    const auto on = optional("on", schema::boolean("false = bypassed"));
    const auto sidechain = optional("sidechain", schema::text("Track that triggers a compressor or gate, or \"none\""));
    const auto before = optional("before", schema::text("Device that should follow; default: the end"));
    const auto toTrack = optional("to_track", schema::text({}));

    Tool tool;
    tool.name = "device_edit";
    tool.title = "Edit devices";
    tool.titleZh = "编辑设备";
    tool.description = "Changes sounds: adds instruments, effects and plug-ins to a track (or \"master\"), sets parameters and presets. Read device_info first to learn the parameter names. "
                       "Examples: {\"op\":\"add\",\"track\":\"Bass\",\"device\":\"compressor\",\"params\":{\"threshold\":\"-18dB\"},\"sidechain\":\"Kick\"}, {\"op\":\"set\",\"track\":\"Lead\",\"device\":\"instrument\",\"preset\":\"Soft Lead\"}, {\"op\":\"set\",\"device\":\"d7\",\"params\":{\"cutoff\":\"800Hz\"}}. "
                       "A track has one instrument: adding another replaces it.";
    tool.operations = {
        {"add", "device_add", "Add device", "添加设备",
         "Adds an instrument, note effect, audio effect or plug-in to a track. \"device\" is a type (\"eq\"), a preset (\"reverb: Small Room\") or the name of a plug-in; library_search finds them. Signal order: note effects, instrument, audio effects.",
         {track, required("device", schema::text("Device id, type or name, or \"instrument\"")), before, preset, params, state, name, on, sidechain}, false, [memory](EditScope& s, const Args& a) { return addOne(s, a, *memory); }},
        {"set", "device_set", "Change device", "修改设备", "Changes parameters, preset, state, name, bypass or side-chain of a device. Only what is given changes; the answer shows the old values.",
         {track, target(), preset, params, state, name, on, sidechain}, false, [memory](EditScope& s, const Args& a) { return setOne(s, a, *memory); }},
        {"move", "device_move", "Move device", "移动设备", "Changes the place of a device in the chain, or moves it to another track with its automation.",
         {track, target(), toTrack, before, optional("by", schema::integer("Places, negative = earlier"))}, false, moveOne},
        {"duplicate", "device_duplicate", "Duplicate device", "复制设备", "Copies a device behind the original or to another track.", {track, target(), toTrack}, true, duplicateOne},
        {"remove", "device_remove", "Delete device", "删除设备", "Removes a device and its automation.", {track, target()}, true, removeOne},
        {"", "device_bypass", "Bypass device", "旁通设备", "Switches a device off or on again. Default: the opposite of now.", {track, selected, optional("on", schema::boolean("true = bypassed"))}, true, bypassOne},
        {"", "device_set_param", "Set device parameter", "设置设备参数", "Sets one parameter. Example: {\"device\":\"d7\",\"param\":\"cutoff\",\"value\":\"800Hz\"}. Several at once: device_edit.",
         {track, selected, required("param", schema::text("Id of the parameter, see device_info")), untyped("value", "\"800Hz\", \"-6dB\", \"30%\", a choice such as \"saw\", or a plain number", true)}, false, setOneParam},
        {"", "device_set_state", "Set device data", "设置设备数据", "Changes the extra data of a device, such as drum pads, samples or drawn waves. device_info explains what a device stores. Only the given entries change, null removes one.",
         {track, selected, required("state", schema::map(Json::object(), "{\"pads\":{\"kick\":{\"tune\":-2}}}"))}, false, setOneState},
        {"", "preset_apply", "Load preset", "加载预设", "Loads a preset into a device that is already there. \"step\" goes on to the next or previous one.",
         {track, selected, optional("preset", schema::text("Name; preset_list shows them")), optional("step", schema::integer("1 = next, -1 = previous"))}, false, [memory](EditScope& s, const Args& a) { return applyOne(s, a, *memory); }},
    };
    addTool(registry, std::move(tool));

    Command save;
    save.name = "preset_save";
    save.title = "Save preset";
    save.titleZh = "保存预设";
    save.description = "Stores the sound of a device as a preset of the user, for all songs. Samples are stored with it.";
    save.kind = CommandKind::file;
    save.advanced = true;
    save.params = {track, selected, required("name", schema::text("Name of the preset")), optional("category", schema::text("E.g. \"Bass\"")), optional("replace", schema::boolean("Overwrite a preset of the same name"))};
    save.run = [memory](CommandContext& context, const Args& args) { return savePreset(context, args, *memory); };
    registry.add(std::move(save));

    Command remove;
    remove.name = "preset_remove";
    remove.title = "Delete preset";
    remove.titleZh = "删除预设";
    remove.description = "Deletes a preset that the user has saved. This cannot be undone.";
    remove.kind = CommandKind::file;
    remove.advanced = remove.destructive = true;
    remove.params = {required("device", schema::text("Type of the device or name of the plug-in")), required("name", schema::text("Name of the preset"))};
    remove.run = [memory](CommandContext& context, const Args& args) { return removePreset(context, args, *memory); };
    registry.add(std::move(remove));

    Command list;
    list.name = "preset_list";
    list.title = "List presets";
    list.titleZh = "列出预设";
    list.description = "All presets of a device: factory presets by category, and the user's own.";
    list.kind = CommandKind::query;
    list.advanced = true;
    list.params = {track, optional("device", schema::text("Device type (\"chip\"), id or name. Default: the selected device"))};
    list.run = [memory](CommandContext& context, const Args& args) { return listPresets(context, args, *memory); };
    registry.add(std::move(list));
}

}  // namespace bitlody::cmd
