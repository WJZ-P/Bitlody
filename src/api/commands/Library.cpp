// library_search and device_info: which sounds there are, and what can be set on them.
#include "api/commands/Commands.h"
#include "api/commands/support/Describe.h"
#include "api/commands/support/Operations.h"
#include "api/commands/support/Paths.h"
#include "api/commands/support/SoundSearch.h"
#include "engine/media/AudioFiles.h"
#include "host/InstrumentFile.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>

namespace bitlody::cmd {

namespace {

// ----------------------------------------------------------------------------------------- search
bool matches(const SoundHit& h, const std::string& kind) {
    if (kind.empty()) return true;
    if (h.kind == "instrument_file" || h.kind == "sample") return h.kind == kind;
    if (kind == "instrument") return h.instrument;
    if (kind == "effect") return !h.instrument;
    return h.kind == kind;
}

CommandOutput searchAnswer(Session& session, std::vector<SoundHit> hits, const Args& args) {
    const std::string kind = args.text("kind"), query(trimmed(args.text("query")));
    const auto limit = static_cast<std::size_t>(args.integer("limit", 20));
    hits.erase(std::remove_if(hits.begin(), hits.end(), [&](const SoundHit& h) { return !matches(h, kind); }), hits.end());
    std::stable_sort(hits.begin(), hits.end(), [](const SoundHit& a, const SoundHit& b) { return a.score > b.score; });
    const std::size_t total = hits.size();
    if (hits.size() > limit) hits.resize(limit);
    Json list = Json::array();
    std::vector<std::string> lines;
    if (const auto* similar = similarBuiltin(query); similar && kind != "sample" && kind != "instrument_file" && std::none_of(hits.begin(), hits.end(), [](const SoundHit& h) { return h.kind == "plugin"; }))
        lines.push_back("\"" + query + "\" is not installed. The built-in \"" + similar->type + "\" (" + similar->name + ") comes closest.");
    for (const auto& h : hits) {
        list.push_back({{"use", h.use}, {"kind", h.kind}, {"detail", h.detail}, {"instrument", h.instrument}});
        if (!h.availability.empty()) list.back()["availability"] = h.availability;
        std::string line = h.use + " | " + h.kind;
        const auto sentence = h.detail.size() > 160 ? h.detail.find(". ") : std::string::npos;      // the first one of a long text will do
        if (!h.detail.empty()) line += " | " + h.detail.substr(0, sentence == std::string::npos ? sentence : sentence + 1);
        lines.push_back(std::move(line));
    }
    if (kind == "instrument_file" && hits.empty()) lines.emplace_back("No matching .nki, .vstpreset or .sf2 files in the library. Add a folder with library_folder_add or give instrument_load an absolute file path.");
    else if (kind == "sample" && hits.empty() && sampleFolders(session).empty()) lines.emplace_back("The user has not chosen any sample folders yet. library_folder_add adds one; audio files can also be imported by path with clip_edit.");
    else if (lines.empty()) lines.push_back("Nothing found for \"" + query + "\". Try one plain word such as \"bass\", \"pad\", \"lead\", \"kick\", \"warm\", or leave \"query\" out to see all devices.");
    else if (total > hits.size()) lines.push_back("(" + std::to_string(total - hits.size()) + " more; use more specific words or a higher \"limit\")");
    return answer({{"results", std::move(list)}, {"total", total}}, joined(lines, "\n"));
}

void search(CommandContext& context, const Args& args, const MemoryPtr& memory, const CommandDone& done) {
    Session& session = context.session;
    const auto words = searchWords(args.text("query"));
    const auto kind = args.text("kind");
    const bool filesOnly = kind == "sample" || kind == "instrument_file";
    auto hits = filesOnly ? std::vector<SoundHit>() : searchSounds(session, memory->presets(session), words);
    const auto folders = sampleFolders(session);
    if ((words.empty() && kind != "instrument_file") || folders.empty() || (!kind.empty() && !filesOnly)) return done(searchAnswer(session, std::move(hits), args));
    const auto found = std::make_shared<std::vector<SoundHit>>();
    memory->worker().run(
        [found, words, kind, folders, limit = static_cast<std::size_t>(args.integer("limit", 20)), refresh = args.boolean("refresh"), index = &memory->samples()] {
            *found = searchLibraryFiles(index->files(folders, refresh), words, kind);
            for (std::size_t i = 0; i < found->size() && i < limit; ++i) {
                auto& hit = (*found)[i];
                if (hit.kind == "instrument_file") {
                    const juce::File file(toJuce(hit.use));
                    if (!file.existsAsFile()) {
                        hit.availability = "missing";
                        hit.detail = "File missing. Reconnect the drive or search again with refresh.";
                    } else if (file.hasFileExtension("nki")) hit.availability = "needs_link";
                    else hit.availability = file.hasFileExtension("sf2") ? "requires_soundfont" : "requires_matching_vst3";
                }
                if (hit.kind != "sample") continue;
                if (const auto reader = engine::openAudioFile(juce::File(toJuce(hit.use))); reader && reader->sampleRate > 0.0)
                    hit.detail = numberText(static_cast<double>(reader->lengthInSamples) / reader->sampleRate, 2) + " s";
            }
        },
        [&session, store = &memory->presets(session), found, hits = std::move(hits), args, done]() mutable {
            // Distinguish files the AI can actually recall from racks still needing a first link.
            const auto limit = std::min(found->size(), static_cast<std::size_t>(args.integer("limit", 20)));
            const auto plugins = session.engine().plugins().plugins();
            for (std::size_t i = 0; i < limit; ++i) {
                auto& hit = (*found)[i];
                if (hit.availability != "needs_link") continue;
                std::vector<std::string> links;
                for (const auto& plugin : plugins) {
                    if (!host::isKontakt(plugin.ref)) continue;
                    const auto preset = store->linkedInstrument(plugin.ref, juce::File(toJuce(hit.use)));
                    if (!preset) {
                        hit.availability = "invalid_link";
                        hit.detail = preset.error().message;
                    } else if (*preset) links.push_back(plugin.ref.name + ": " + (*preset)->name);
                }
                if (!links.empty()) {
                    hit.availability = "linked";
                    hit.detail = "instrument_load via linked preset: " + joined(links);
                }
            }
            hits.insert(hits.end(), found->begin(), found->end());
            done(searchAnswer(session, std::move(hits), args));
        });
}

// ------------------------------------------------------------------------------------ device_info
std::string rangeText(const DeviceParams* params, const ParamSpec& spec, const std::vector<std::string>& steps) {
    if (!spec.choices.empty()) return joined(spec.choices, "|");
    if (!steps.empty()) return steps.size() <= 12 ? joined(steps, "|") : joined({steps.begin(), steps.begin() + 11}, "|") + "|...";
    const auto text = [&](double v) { return params ? params->text(spec, v) : spec.format(v); };
    return text(spec.min) + " to " + text(spec.max);
}

struct ParamLine {
    std::string group, compact, full;
    Json data;
};

// A device of the song, or one that could be added: then the values are those it starts with.
CommandResult deviceInfo(CommandContext& context, const Args& args, Memory& memory) {
    Session& session = context.session;
    const Project& p = context.project();
    Warnings unused;
    Project copy = p;
    const EditScope scope{context, copy, unused, true};
    std::optional<Device> device;
    const Track* owner = nullptr;
    bool inSong = false;
    const auto text = args.text("device");
    if (!args.has("device") && args.has("track")) {
        // Of a track the sound is meant: its instrument, or its only device.
        const auto track = scope.track(args);
        if (!track) return track.error();
        owner = p.findTrack(*track);
        const Device* own = owner->devices.size() == 1 ? &*owner->devices.front() : instrumentOf(session, *owner);
        if (!own) return makeError("missing_target", owner->devices.empty() ? trackName(*owner) + " has no devices." : "Which device of " + trackName(*owner) + "? It has: " + chainText(session, p, *owner) + ".", owner->devices.empty() ? "device_edit adds one." : "Give \"device\".");
        device = *own;
        inSong = true;
    } else if (!args.has("device") || args.has("track") || DeviceId::parse(text.substr(0, text.find(' ')))) {
        const auto id = scope.device(args);
        if (!id) return id.error();
        device = *p.findDevice(*id, &owner);
        inSong = true;
    } else if (const auto sound = findSound(session, memory.presets(session), text)) {
        device = sound->device;
    } else {
        // Perhaps the name of a device in the song.
        const auto id = findDevice(p, text);
        if (!id) return sound.error();
        device = *p.findDevice(*id, &owner);
        inSong = true;
    }

    const auto* spec = findDeviceSpec(device->type);
    const DeviceParams params(session, *device);
    std::vector<std::string> lines;
    std::string head = inSong ? deviceText(session, p, device->id) : spec ? spec->type + " \"" + spec->name + "\"" : deviceKindText(*device);
    if (spec) head += " | " + std::string(toString(spec->kind)) + ", " + spec->category + " | " + spec->help;
    lines.push_back(std::move(head));
    Json data = {{"type", device->type}, {"name", device->name}, {"kind", spec ? toString(spec->kind) : "plugin"}, {"help", spec ? spec->help : ""}};
    if (inSong) {
        data["device"] = device->id.str();
        data["track"] = owner->id.str();
        data["on"] = device->enabled;
    }

    // ---- Parameters
    if (params.specs().empty()) {
        lines.push_back(!inSong && device->isPlugin() ? "A plug-in tells its parameters once it is on a track: add it with device_edit, then ask again with its id."
                                                      : params.find("x").error().message);
    }
    const std::string wanted = lowerCase(trimmed(args.text("find")));
    auto* plugin = inSong ? session.engine().plugin(device->id) : nullptr;
    std::vector<ParamLine> found;
    static const std::vector<std::string> none;
    // Eight bands of an equaliser have the same eight ranges and explanations: once is enough.
    std::map<std::string, std::string> told;            // by the name of the parameter
    bool leftOut = false;
    for (const auto& s : params.specs()) {
        if (!wanted.empty() && lowerCase(s.id + " " + s.name + " " + s.nameZh + " " + s.group + " " + s.groupZh).find(wanted) == std::string::npos) continue;
        const auto& steps = plugin ? plugin->paramSteps(plugin->paramIndex(s.id)) : none;
        const double now = params.value(s);
        const std::string range = rangeText(&params, s, steps);
        const std::string label = plugin && !sameName(s.id, s.name) ? s.id + " \"" + s.name + "\"" : s.id;
        ParamLine line;
        line.group = s.group.empty() ? "General" : s.group;
        const std::string about = range + s.help;
        auto& before = told[s.name];
        const bool known = before == about;
        leftOut = leftOut || known;
        before = about;
        line.compact = label + " = " + params.text(s, now) + (known ? "" : " (" + range + ")");
        line.full = line.compact + (params.isChanged(s) && !plugin ? ", default " + params.text(s, s.def) : "") + (known || s.help.empty() ? "" : ": " + s.help);
        line.data = {{"id", s.id}, {"name", s.name}, {"group", s.group}, {"value", now}, {"text", params.text(s, now)}, {"min", s.min}, {"max", s.max}, {"default", s.def}, {"unit", s.unit}, {"help", s.help}};
        if (s.isChoice()) line.data["choices"] = s.choices;
        found.push_back(std::move(line));
    }
    if (!wanted.empty() && found.empty() && !params.specs().empty()) {
        std::vector<std::string> ids;
        for (const auto& s : params.specs()) ids.push_back(s.id);
        return makeError("not_found", deviceKindText(*device) + " has no parameter like \"" + args.text("find") + "\".", suggestion(wanted, ids, "Parameters"));
    }
    // Explanations are worth their length for small devices or a few parameters; a big synthesiser gets one
    // line per section first.
    static constexpr std::size_t kMostText = 5000;
    std::size_t fullSize = 0;
    for (const auto& l : found) fullSize += l.full.size();
    const bool full = fullSize <= kMostText;
    std::size_t shown = 0, size = 0;
    std::string group;
    for (const auto& l : found) {
        const auto& body = full ? l.full : l.compact;
        if (size + body.size() > kMostText * 3 / 2) break;
        size += body.size();
        ++shown;
        if (full) {
            if (l.group != group && !(l.group == "General" && group.empty())) lines.push_back("[" + l.group + "]");
            lines.push_back(body);
        } else if (l.group != group) {
            lines.push_back(l.group + ": " + body);
        } else {
            lines.back() += "; " + body;
        }
        group = l.group;
    }
    if (leftOut) lines.emplace_back("(No range: the same as for the parameter of that name above.)");
    if (shown < found.size()) lines.push_back("(" + std::to_string(found.size() - shown) + " more parameters; look for one with {\"find\":\"cutoff\"})");
    else if (!full) lines.push_back("(Explanations: add {\"find\":\"" + lowerCase(found.front().group) + "\"})");
    Json list = Json::array();
    for (auto& l : found) list.push_back(std::move(l.data));
    data["params"] = std::move(list);

    // ---- State and presets
    if (spec && wanted.empty()) {
        if (!spec->stateHelp.empty()) {
            lines.push_back("[State] " + spec->stateHelp);
            data["state_help"] = spec->stateHelp;
        }
        if (inSong && device->state->is_object() && !device->state->empty()) {
            const std::string state = device->state->dump(-1, ' ', false, Json::error_handler_t::replace);
            lines.push_back("State now: " + shortened(state, 2000));
        }
        data["state"] = *device->state;
        std::vector<std::string> names;
        for (const auto& preset : spec->presets) names.push_back(preset.name);
        for (const auto& preset : memory.presets(session).all())
            if (sameKind(preset.device, *device)) names.push_back(preset.name);
        data["presets"] = names;
        const std::size_t total = names.size();
        if (names.size() > 40) names.resize(40);
        if (!names.empty()) lines.push_back("[Presets] " + joined(names) + (total > names.size() ? " and " + std::to_string(total - names.size()) + " more, see preset_list" : ""));
    }
    return answer(std::move(data), joined(lines, "\n"));
}

// ---------------------------------------------------------------------------------------- folders
CommandResult changeFolders(CommandContext& context, const Args& args, bool add) {
    const auto folder = readPath(args.text("folder"), "folder");
    if (!folder) return folder.error();
    auto paths = context.session.settings().get<std::vector<std::string>>(kFoldersSetting, {});
    const auto it = std::find_if(paths.begin(), paths.end(), [&](const std::string& p) { return juce::File::isAbsolutePath(toJuce(p)) && juce::File(toJuce(p)) == *folder; });
    if (add) {
        if (!folder->isDirectory()) return makeError("not_found", "folder: " + pathText(*folder) + " is no folder on this computer.");
        if (it == paths.end()) paths.push_back(pathText(*folder));
    } else {
        if (it == paths.end()) return makeError("not_found", "folder: " + pathText(*folder) + " is not in the library.", paths.empty() ? "The library has no folders." : "Folders: " + joined(paths) + ".");
        paths.erase(it);
    }
    context.session.settings().set(kFoldersSetting, paths);
    return answer({{"folders", paths}}, paths.empty() ? "no sample folders" : "sample folders:\n" + joined(paths, "\n"));
}

}  // namespace

void addLibraryCommands(CommandRegistry& registry, const MemoryPtr& memory) {
    Command c;
    c.name = "library_search";
    c.title = "Search library";
    c.titleZh = "搜索音色库";
    c.description = "Finds instruments, effects, presets, installed plug-ins and files in library folders. Examples: {\"query\":\"warm bass\"}, {\"query\":\"kick\",\"kind\":\"sample\"}. "
                    "Without query it lists devices; kind instrument_file lists .nki (needs a linked preset), .vstpreset and .sf2 files for instrument_load. Use the first column as sound or device for track_edit or device_edit, or file for instrument_load or clip_edit.";
    c.kind = CommandKind::query;
    c.params = {optional("query", schema::text("One to three plain words, English or Chinese")), optional("kind", schema::oneOf({"instrument", "effect", "note_effect", "preset", "plugin", "sample", "instrument_file"}, {})), optional("limit", schema::integer("Default 20", 1, 100)),
                optional("refresh", schema::boolean("Refresh the file index after a folder changes"))};
    c.runAsync = [memory](CommandContext& context, const Args& args, CommandDone done) { search(context, args, memory, std::move(done)); };
    registry.add(std::move(c));

    Command info;
    info.name = "device_info";
    info.title = "Device info";
    info.titleZh = "设备信息";
    info.description = "Explains an instrument, effect or plug-in before you change it: what it is for, every parameter with range and current value, the extra data it stores, its presets. "
                       "Examples: {\"device\":\"d7\"} (in the song), {\"device\":\"compressor\"} (any type), {\"track\":\"Bass\",\"device\":\"instrument\",\"find\":\"filter\"}.";
    info.kind = CommandKind::query;
    info.params = {untyped("track", "Track id or name"), optional("device", schema::text("Device id, type or name, preset, plug-in, or \"instrument\"")), optional("find", schema::text("Only parameters with this word"))};
    info.run = [memory](CommandContext& context, const Args& args) { return deviceInfo(context, args, *memory); };
    registry.add(std::move(info));

    const auto folderCommand = [&](std::string name, std::string title, std::string titleZh, std::string description, bool add) {
        Command f;
        f.name = std::move(name);
        f.title = std::move(title);
        f.titleZh = std::move(titleZh);
        f.description = std::move(description);
        f.kind = CommandKind::control;
        f.advanced = true;
        f.params = {required("folder", schema::text("Path of a folder"))};
        f.run = [add](CommandContext& context, const Args& args) { return changeFolders(context, args, add); };
        registry.add(std::move(f));
    };
    folderCommand("library_folder_add", "Add sample folder", "添加采样文件夹", "Adds a folder of instruments (.nki, .vstpreset and .sf2) and audio to library_search and the browser.", true);
    folderCommand("library_folder_remove", "Remove sample folder", "移除采样文件夹", "Takes a folder out of the library. The files stay where they are.", false);
}

}  // namespace bitlody::cmd
