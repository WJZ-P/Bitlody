// What surrounds the song: installed plug-ins, MIDI keyboards and the audio device.
#include "api/commands/Commands.h"
#include "api/commands/support/Operations.h"
#include "api/commands/support/Paths.h"

#include <algorithm>

namespace bitlody::cmd {

namespace {

// --------------------------------------------------------------------------------------- plug-ins
CommandResult scanState(PluginHost& host) {
    const auto status = host.scanStatus();
    const auto count = host.plugins().size();
    Json data = {{"running", status.running}, {"done", status.done}, {"total", status.total}, {"current", status.current}, {"failed", status.failed}, {"plugins", count}};
    std::string text = status.running ? "scanning, " + std::to_string(status.done) + " of " + std::to_string(status.total) + (status.current.empty() ? "" : ": " + status.current) : "no scan is running";
    text += "; " + plural(static_cast<std::int64_t>(count), "plug-in") + " found so far";
    if (!status.failed.empty()) text += "\nfailed: " + joined({status.failed.begin(), status.failed.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(status.failed.size(), 20))});
    return answer(std::move(data), std::move(text));
}

CommandResult scan(CommandContext& context, const Args& args) {
    PluginHost& host = context.session.engine().plugins();
    if (args.boolean("cancel")) host.cancelScan();
    else if (!args.boolean("status")) host.scan(args.boolean("all"));
    return scanState(host);
}

CommandResult listPlugins(CommandContext& context, const Args& args) {
    const PluginHost& host = context.session.engine().plugins();
    const std::string wanted = lowerCase(trimmed(args.text("query")));
    Json list = Json::array();
    std::vector<std::string> lines;
    for (const auto& p : host.plugins()) {
        if (!wanted.empty() && lowerCase(p.ref.name + " " + p.ref.vendor + " " + p.category).find(wanted) == std::string::npos) continue;
        const std::string kind = p.isInstrument ? "instrument" : p.isNoteEffect ? "note effect" : "effect";
        list.push_back({{"id", p.ref.identifier}, {"name", p.ref.name}, {"vendor", p.ref.vendor}, {"format", p.ref.format}, {"version", p.ref.version}, {"category", p.category}, {"kind", kind}, {"favourite", p.favourite}});
        if (lines.size() < 100) lines.push_back(p.ref.name + " | " + kind + " | " + p.ref.vendor + " | " + p.ref.format + (p.favourite ? " | favourite" : ""));
    }
    const std::size_t total = list.size();
    if (lines.empty()) lines.push_back(host.plugins().empty() ? "No plug-ins are known yet. plugin_scan looks for them." : "No plug-in matches \"" + args.text("query") + "\".");
    else if (total > lines.size()) lines.push_back("and " + std::to_string(total - lines.size()) + " more; use \"query\"");
    return answer({{"plugins", std::move(list)}}, joined(lines, "\n"));
}

CommandResult changePluginFolder(CommandContext& context, const Args& args, bool add) {
    const auto folder = readPath(args.text("folder"), "folder");
    if (!folder) return folder.error();
    PluginHost& host = context.session.engine().plugins();
    if (add && !folder->isDirectory()) return makeError("not_found", "folder: " + pathText(*folder) + " is no folder on this computer.");
    if (add) host.addSearchFolder(*folder);
    else host.removeSearchFolder(*folder);
    return answer({{"folder", pathText(*folder)}}, std::string(add ? "added " : "removed ") + pathText(*folder) + "; plugin_scan applies it");
}

CommandResult favourite(CommandContext& context, const Args& args) {
    PluginHost& host = context.session.engine().plugins();
    std::vector<std::string> names;
    for (const auto& p : host.plugins()) {
        if (p.ref.identifier == args.text("plugin") || sameName(p.ref.name, args.text("plugin"))) {
            const bool on = args.boolean("on", !p.favourite);
            const auto id = p.ref.identifier, name = p.ref.name;
            host.setFavourite(id, on);
            return answer({{"plugin", id}, {"favourite", on}}, name + (on ? " is a favourite" : " is no favourite any more"));
        }
        names.push_back(p.ref.name);
    }
    return makeError("not_found", "There is no plug-in \"" + args.text("plugin") + "\".", suggestion(args.text("plugin"), names, "Plug-ins"));
}

// ------------------------------------------------------------------------------------------- MIDI
CommandResult midiInputs(CommandContext& context) {
    Json list = Json::array();
    std::vector<std::string> lines;
    for (const auto& i : context.session.engine().midi().inputs()) {
        list.push_back({{"id", i.id}, {"name", i.name}, {"on", i.enabled}, {"connected", i.connected}});
        lines.push_back(i.name + (i.connected ? i.enabled ? "" : " (switched off)" : " (not connected)"));
    }
    return answer({{"inputs", std::move(list)}}, lines.empty() ? "No MIDI keyboard or controller is connected." : joined(lines, "\n"));
}

CommandResult setMidiInput(CommandContext& context, const Args& args) {
    MidiHub& hub = context.session.engine().midi();
    std::vector<std::string> names;
    for (const auto& i : hub.inputs()) {
        if (i.id == args.text("input") || sameName(i.name, args.text("input"))) {
            const bool on = args.boolean("on", !i.enabled);
            hub.setEnabled(i.id, on);
            return answer({{"input", i.id}, {"on", on}}, i.name + (on ? " is on" : " is off"));
        }
        names.push_back(i.name);
    }
    return makeError("not_found", "There is no MIDI input \"" + args.text("input") + "\".", names.empty() ? "None is connected." : suggestion(args.text("input"), names, "Inputs"));
}

// ------------------------------------------------------------------------------------------ audio
CommandResult audioStatus(CommandContext& context, const Args& args) {
    Engine& engine = context.session.engine();
    juce::AudioDeviceManager& manager = engine.audioDevices();
    const auto error = engine.audioError();
    auto* device = manager.getCurrentAudioDevice();
    const std::string name = device ? fromJuce(device->getName()) : std::string();
    const std::string system = device ? fromJuce(device->getTypeName()) : fromJuce(manager.getCurrentAudioDeviceType());
    Json data = {{"device", name}, {"system", system}, {"sample_rate", engine.sampleRate()}, {"buffer", engine.blockSize()}, {"latency_ms", engine.latencyMs()}, {"cpu", engine.cpuLoad()}, {"dropouts", engine.dropouts()}, {"error", error}};
    std::vector<std::string> lines;
    lines.push_back(name.empty() ? "no audio device" : name + " (" + system + "), " + numberText(engine.sampleRate() / 1000.0, 1) + " kHz, " + std::to_string(engine.blockSize()) + " samples, " + numberText(engine.latencyMs(), 1) + " ms latency");
    lines.push_back("CPU " + numberText(engine.cpuLoad() * 100.0, 0) + "%, " + plural(engine.dropouts(), "dropout"));
    if (!error.empty()) lines.push_back("problem: " + error);
    if (args.boolean("devices")) {
        Json systems = Json::array();
        for (auto* type : manager.getAvailableDeviceTypes()) {
            type->scanForDevices();
            std::vector<std::string> outputs, inputs;
            for (const auto& d : type->getDeviceNames(false)) outputs.push_back(fromJuce(d));
            for (const auto& d : type->getDeviceNames(true)) inputs.push_back(fromJuce(d));
            lines.push_back(fromJuce(type->getTypeName()) + " | outputs: " + (outputs.empty() ? "none" : joined(outputs)) + " | inputs: " + (inputs.empty() ? "none" : joined(inputs)));
            systems.push_back({{"system", fromJuce(type->getTypeName())}, {"outputs", outputs}, {"inputs", inputs}});
        }
        data["systems"] = std::move(systems);
    }
    return answer(std::move(data), joined(lines, "\n"));
}

CommandResult setAudioDevice(CommandContext& context, const Args& args) {
    juce::AudioDeviceManager& manager = context.session.engine().audioDevices();
    const auto pick = [](const juce::StringArray& names, const std::string& wanted, const char* what) -> Result<juce::String> {
        std::vector<std::string> known;
        for (const auto& n : names) {
            if (sameName(fromJuce(n), wanted)) return n;
            known.push_back(fromJuce(n));
        }
        return makeError("not_found", std::string(what) + ": there is no \"" + wanted + "\".", known.empty() ? "audio_status with {\"devices\":true} lists what is there." : suggestion(wanted, known, "Available"));
    };
    if (args.has("system")) {
        juce::StringArray types;
        for (auto* t : manager.getAvailableDeviceTypes()) types.add(t->getTypeName());
        const auto type = pick(types, args.text("system"), "system");
        if (!type) return type.error();
        manager.setCurrentAudioDeviceType(*type, true);
    }
    auto setup = manager.getAudioDeviceSetup();
    auto* type = manager.getCurrentDeviceTypeObject();
    if (!type) return makeError("not_ready", "This computer has no audio system that Bitlody can use.");
    type->scanForDevices();
    if (args.has("output")) {
        const auto name = pick(type->getDeviceNames(false), args.text("output"), "output");
        if (!name) return name.error();
        setup.outputDeviceName = *name;
    }
    if (args.has("input")) {
        const auto name = sameName(args.text("input"), "none") ? Result<juce::String>(juce::String()) : pick(type->getDeviceNames(true), args.text("input"), "input");
        if (!name) return name.error();
        setup.inputDeviceName = *name;
        setup.useDefaultInputChannels = true;
    }
    if (args.has("sample_rate")) setup.sampleRate = args.number("sample_rate");
    if (args.has("buffer")) setup.bufferSize = args.integer("buffer");
    if (const auto problem = manager.setAudioDeviceSetup(setup, true); problem.isNotEmpty()) return makeError("device_failed", "The audio device did not accept this: " + fromJuce(problem), "audio_status with {\"devices\":true} lists what is there.");
    return audioStatus(context, Args(Json::object()));
}

}  // namespace

void addSystemCommands(CommandRegistry& registry, const MemoryPtr&) {
    const auto add = [&](std::string name, std::string title, std::string titleZh, std::string description, CommandKind kind, std::vector<CommandParam> params, bool palette, std::function<CommandResult(CommandContext&, const Args&)> run) {
        Command c;
        c.name = std::move(name);
        c.title = std::move(title);
        c.titleZh = std::move(titleZh);
        c.description = std::move(description);
        c.kind = kind;
        c.params = std::move(params);
        c.advanced = true;
        c.palette = palette;
        c.run = std::move(run);
        registry.add(std::move(c));
    };
    add("plugin_scan", "Scan plug-ins", "扫描插件", "Looks for new plug-ins (VST3, Audio Units) in the background. Call it with {\"status\":true} to see how far it is.", CommandKind::control,
        {optional("all", schema::boolean("Scan everything again, not only new files")), optional("status", schema::boolean("Only report")), optional("cancel", schema::boolean("Stop a running scan"))}, true, scan);
    add("plugin_list", "List plug-ins", "列出插件", "All installed plug-ins, or those whose name, vendor or category contains \"query\".", CommandKind::query, {optional("query", schema::text("Part of the name or vendor"))}, false, listPlugins);
    add("plugin_favourite", "Mark plug-in as favourite", "收藏插件", "Favourites come first in the browser and in searches.", CommandKind::control, {required("plugin", schema::text("Name or identifier")), optional("on", schema::boolean("Default: the opposite of now"))}, false, favourite);
    add("plugin_folder_add", "Add plug-in folder", "添加插件文件夹", "Adds a folder in which plugin_scan looks besides the usual ones.", CommandKind::control, {required("folder", schema::text("Path of a folder"))}, false, [](CommandContext& c, const Args& a) { return changePluginFolder(c, a, true); });
    add("plugin_folder_remove", "Remove plug-in folder", "移除插件文件夹", "Takes a folder out of the search for plug-ins.", CommandKind::control, {required("folder", schema::text("Path of a folder"))}, false, [](CommandContext& c, const Args& a) { return changePluginFolder(c, a, false); });
    add("midi_inputs", "List MIDI inputs", "列出 MIDI 输入", "Connected MIDI keyboards and controllers.", CommandKind::query, {}, false, [](CommandContext& c, const Args&) { return midiInputs(c); });
    add("midi_input_set", "Switch MIDI input", "开关 MIDI 输入", "Switches a MIDI keyboard or controller off, or on again.", CommandKind::control, {required("input", schema::text("Name or id")), optional("on", schema::boolean("Default: the opposite of now"))}, false, setMidiInput);
    add("audio_status", "Audio status", "音频状态", "The audio device with sample rate, latency, CPU load and dropouts. Use it when the user hears nothing or crackling.", CommandKind::query, {optional("devices", schema::boolean("Also list all devices"))}, false, audioStatus);
    add("audio_device_set", "Choose audio device", "选择音频设备", "Chooses the audio system (e.g. ASIO), the device, the sample rate or the buffer size. A larger buffer stops crackling, a smaller one reacts faster.", CommandKind::control,
        {optional("system", schema::text("\"ASIO\", \"Windows Audio\", \"CoreAudio\"")), optional("output", schema::text("Name of the output device")), optional("input", schema::text("Name of the input device, or \"none\"")), optional("sample_rate", schema::number("In Hz", 8000, 384000)),
         optional("buffer", schema::integer("In samples", 16, 8192))},
        false, setAudioDevice);
}

}  // namespace bitlody::cmd
