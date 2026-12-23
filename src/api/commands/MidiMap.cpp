// Knobs, faders and pads of MIDI controllers that drive parameters of the song ("MIDI learn").
#include "api/MidiMapper.h"
#include "api/Session.h"
#include "api/commands/Commands.h"
#include "api/commands/support/Describe.h"
#include "api/commands/support/Operations.h"
#include "api/commands/support/Targets.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::cmd {

namespace {

// "CC 21 of Launchkey MK3, channel 1"
std::string controllerText(const MidiMapping& m) {
    return "CC " + std::to_string(m.controller) + (m.device.empty() ? std::string() : " of " + m.device) + (m.channel > 0 ? ", channel " + std::to_string(m.channel) : std::string());
}

bool wholeRange(const MidiMapping& m) { return std::abs(m.from) < 1.0e-9 && std::abs(m.to - 1.0) < 1.0e-9; }

// "CC 21 of Launchkey MK3, channel 1 > t4 Bass / d7 Filter cutoff, 300 Hz to 6.00 kHz"
std::string mappingText(Session& session, const Project& p, const MidiMapping& m) {
    const Track* track = p.findTrack(m.track);
    std::string text = controllerText(m) + " > " + (track ? targetName(p, *track, m.target) : m.target.param);
    if (wholeRange(m)) return text;
    const auto spec = targetSpec(session, p, m.target);
    if (!spec) return text;                                     // a plug-in that is not loaded
    return text + ", " + targetValueText(session, p, m.target, spec->fromNormal(m.from)) + " to " + targetValueText(session, p, m.target, spec->fromNormal(m.to));
}

Json mappingData(const MidiMapping& m) {
    Json j = {{"controller", m.controller}, {"channel", m.channel}, {"input", m.device}, {"track", m.track.str()}, {"param", m.target.param}, {"from", m.from}, {"to", m.to}};
    if (m.target.device) j["device"] = m.target.device.str();
    return j;
}

// Finds a parameter in the song as it is, for commands that change nothing.
Result<Target> existingTarget(CommandContext& context, const Args& args) {
    Project copy = context.project();
    Warnings none;
    EditScope scope{context, copy, none, true};
    return readTarget(scope, args);
}

CommandResult listMappings(CommandContext& context) {
    Session& session = context.session;
    const Project& p = context.project();
    Json list = Json::array();
    std::vector<std::string> lines;
    for (const auto& m : p.midiMap) {
        list.push_back(mappingData(m));
        lines.push_back(mappingText(session, p, m));
    }
    if (lines.empty()) lines.push_back("No knob or fader of a MIDI controller drives a parameter. midi_learn or midi_map_set change that.");
    Json data = {{"mappings", std::move(list)}};
    if (const auto& wanted = session.midiMapper().learning()) {
        const Track* track = p.findTrack(wanted->track);
        const std::string name = track ? targetName(p, *track, wanted->param) : wanted->param.param;
        data["waiting_for"] = name;
        lines.push_back("waiting for a controller to move, for " + name);
    }
    return answer(std::move(data), joined(lines, "\n"));
}

CommandResult learn(CommandContext& context, const Args& args) {
    auto& mapper = context.session.midiMapper();
    if (args.boolean("cancel")) {
        const bool was = mapper.learning().has_value();
        mapper.stopLearning();
        return answer({{"learning", false}}, was ? "stopped waiting for a controller" : "nothing was waiting for a controller");
    }
    if (context.isProposal()) return makeError("not_allowed", "Controllers are mapped in the song itself, not in a proposal.");
    if (!args.has("param")) return makeError("invalid_params", "param is missing.", "Name the parameter to map, e.g. {\"track\":\"Bass\",\"param\":\"cutoff\"}.");
    const auto target = existingTarget(context, args);
    if (!target) return target.error();
    mapper.learn({target->track, target->ref});
    const auto inputs = context.session.engine().midi().inputs();
    const bool connected = std::any_of(inputs.begin(), inputs.end(), [](const auto& i) { return i.connected && i.enabled; });
    Warnings warnings;
    if (!connected) warnings.add("No MIDI controller is connected.", Warnings::Level::serious);
    const std::string name = targetName(context.project(), *context.project().findTrack(target->track), target->ref);
    return answer({{"learning", true}, {"track", target->track.str()}, {"param", target->ref.param}}, "waiting: the next knob, fader or pad that moves will drive " + name + ". Ask the user to move it; midi_map shows the result.", &warnings);
}

Result<std::string> inputName(EditScope& s, const std::string& wanted) {
    if (trimmed(wanted).empty() || sameName(wanted, "any")) return std::string();
    std::vector<std::string> names;
    for (const auto& i : s.session().engine().midi().inputs()) {
        if (i.id == wanted || sameName(i.name, wanted)) return i.name;
        names.push_back(i.name);
    }
    s.warnings.add("\"" + wanted + "\" is not connected right now." + (names.empty() ? "" : " " + suggestion(wanted, names, "Inputs")));
    return wanted;
}

Result<Outcome> setMapping(EditScope& s, const Args& a) {
    const auto target = readTarget(s, a);
    if (!target) return target.error();
    MidiMapping m;
    m.controller = a.integer("controller");
    m.channel = a.integer("channel");
    const auto input = inputName(s, a.text("input"));
    if (!input) return input.error();
    m.device = *input;
    m.track = target->track;
    m.target = target->ref;
    for (const auto& [name, end] : {std::pair<const char*, double*>{"from", &m.from}, {"to", &m.to}}) {
        if (!a.has(name)) continue;
        const auto value = readTargetValue(s, *target, a[name], name);
        if (!value) return value.error();
        *end = target->spec.toNormal(*value);
    }
    if (std::abs(m.from - m.to) < 1.0e-6) return makeError("invalid_params", "\"from\" and \"to\" are the same, so the controller would do nothing.");
    MidiMapper::put(s.song, m);
    Outcome out;
    out.data = mappingData(m);
    Session& session = s.session();
    out.text = [&session, m](const Project& p) { return mappingText(session, p, m); };
    return out;
}

Result<Outcome> removeMapping(EditScope& s, const Args& a) {
    auto& map = s.song.midiMap;
    std::vector<std::string> gone;
    const auto drop = [&](const auto& matches) {
        for (const auto& m : map)
            if (matches(m)) gone.push_back(mappingText(s.session(), s.song, m));
        map.erase(std::remove_if(map.begin(), map.end(), matches), map.end());
    };
    if (a.boolean("all")) {
        drop([](const MidiMapping&) { return true; });
    } else if (a.has("controller")) {
        const int number = a.integer("controller"), channel = a.integer("channel");
        drop([&](const MidiMapping& m) { return m.controller == number && (channel == 0 || m.channel == channel); });
    } else if (a.has("param")) {
        const auto target = readTarget(s, a);
        if (!target) return target.error();
        drop([&](const MidiMapping& m) { return m.track == target->track && m.target == target->ref; });
    } else {
        return makeError("invalid_params", "Say what to remove: \"param\" (with its track or device), \"controller\", or \"all\".");
    }
    if (gone.empty()) return makeError("not_found", "Nothing like that is mapped.", "midi_map lists the mappings.");
    Outcome out;
    out.data = {{"removed", gone.size()}};
    out.text = [gone](const Project&) { return "removed " + joined(gone, "; "); };
    return out;
}

}  // namespace

void addMidiMapCommands(CommandRegistry& registry, const MemoryPtr&) {
    const auto track = untyped("track", "Track id or name");
    const auto device = optional("device", schema::text("For parameters of a device: its id or name"));
    const char* names = "\"volume\", \"pan\", \"mute\", \"send:Reverb\" or a device parameter (\"cutoff\")";
    const auto add = [&](std::string name, std::string title, std::string titleZh, std::string description, CommandKind kind, std::vector<CommandParam> params, std::function<CommandResult(CommandContext&, const Args&)> run) {
        Command c;
        c.name = std::move(name);
        c.title = std::move(title);
        c.titleZh = std::move(titleZh);
        c.description = std::move(description);
        c.kind = kind;
        c.params = std::move(params);
        c.advanced = true;
        c.run = std::move(run);
        registry.add(std::move(c));
    };
    add("midi_map", "List MIDI mappings", "列出 MIDI 映射", "Which knobs, faders and pads of the user's MIDI controllers drive which parameters.", CommandKind::query, {}, [](CommandContext& c, const Args&) { return listMappings(c); });
    add("midi_learn", "MIDI learn", "MIDI 学习", "Waits for the user to move a knob, fader or pad and lets it drive the parameter from then on.", CommandKind::control,
        {track, device, optional("param", schema::text(names)), optional("cancel", schema::boolean("Stop waiting"))}, learn);
    add("midi_map_set", "Map MIDI controller", "映射 MIDI 控制器", "Lets a controller number drive a parameter. It replaces what this controller did before. \"from\" and \"to\" limit the range, in the unit of the parameter; give them the other way round to invert it.", CommandKind::edit,
        {track, device, required("param", schema::text(names)), required("controller", schema::integer("CC number", 0, 127)), optional("channel", schema::integer("0 = any", 0, 16)), optional("input", schema::text("Name of the MIDI input; default any")), untyped("from", "Value at the lowest position, \"300Hz\""), untyped("to", "Value at the highest position")},
        [](CommandContext& c, const Args& a) { return runEdit(c, "Map MIDI controller", [&](EditScope& s) { return setMapping(s, a); }); });
    add("midi_map_remove", "Remove MIDI mapping", "移除 MIDI 映射", "Frees a parameter or a controller again.", CommandKind::edit,
        {track, device, optional("param", schema::text(names)), optional("controller", schema::integer("CC number", 0, 127)), optional("channel", schema::integer("0 = any", 0, 16)), optional("all", schema::boolean("Remove every mapping"))},
        [](CommandContext& c, const Args& a) { return runEdit(c, "Remove MIDI mapping", [&](EditScope& s) { return removeMapping(s, a); }); });
}

}  // namespace bitlody::cmd
