#include "api/server/Commands.h"
#include "api/server/Text.h"
#include "core/TempoMap.h"
#include "engine/Engine.h"

#include <algorithm>
#include <cmath>
#include <unordered_set>
#include <utility>

namespace bitlody::server {

namespace {

// ------------------------------------------------------------------------------- positions and names
std::string plainNumber(double value) {
    std::string s = juce::String(value, 3).toStdString();
    while (s.back() == '0') s.pop_back();
    if (s.back() == '.') s.pop_back();
    return s;
}

// "9:3.5": bars and beats count from 1, and a beat is what the lower number of the meter says.
std::string positionText(const TempoMap& map, Tick tick) {
    const int bar = map.barIndexAt(tick);
    const double beat = static_cast<double>(tick - map.barStart(bar)) * map.meterAt(tick).den / (4.0 * static_cast<double>(kTicksPerBeat));
    return std::to_string(bar + 1) + ":" + plainNumber(beat + 1.0);
}

Result<Tick> readPosition(const TempoMap& map, const Json& value, const std::string& name) {
    const std::string text = value.is_string() ? trimmed(value.get<std::string>()) : value.is_number() ? plainNumber(value.get<double>()) : dump(value);
    const auto wrong = [&](const std::string& why) { return makeError("invalid_params", name + ": " + why, "Write bar and beat like \"9:3.5\", or only the bar: 9."); };
    const auto colon = text.find(':');
    const std::string barText = text.substr(0, colon), beatText = colon == std::string::npos ? "1" : text.substr(colon + 1);
    if (barText.empty() || barText.size() > 6 || barText.find_first_not_of("0123456789") != std::string::npos || beatText.empty() || beatText.size() > 12 || beatText.find_first_not_of("0123456789.") != std::string::npos || std::count(beatText.begin(), beatText.end(), '.') > 1)
        return wrong("\"" + text + "\" is no position.");
    const int bar = toJuce(barText).getIntValue();
    const double beat = toJuce(beatText).getDoubleValue();
    if (bar < 1) return wrong("bars count from 1.");
    const Tick start = map.barStart(bar - 1);
    const Meter meter = map.meterAt(start);
    if (beat < 1.0 || beat >= meter.num + 1.0) return wrong("bar " + barText + " has the beats 1 to " + std::to_string(meter.num) + ", so \"" + text + "\" does not exist.");
    return start + static_cast<Tick>(std::llround((beat - 1.0) * 4.0 * static_cast<double>(kTicksPerBeat) / meter.den));
}

struct Named {
    std::string id, name;
};

// An id, or a name that only one thing has. `things` are all of this kind in the song.
Result<std::string> findThing(const std::vector<Named>& things, const std::string& kind, const std::string& wanted) {
    std::vector<std::string> same, all;
    for (const auto& t : things) {
        if (t.id == wanted) return t.id;
        if (!t.name.empty() && toJuce(t.name).trim().equalsIgnoreCase(toJuce(wanted).trim())) same.push_back(t.id);
        if (all.size() < 20) all.push_back(t.name.empty() ? t.id : t.id + " " + t.name);
    }
    if (same.size() == 1) return same.front();
    if (same.size() > 1) return makeError("ambiguous", "There are " + std::to_string(same.size()) + " " + kind + "s called \"" + wanted + "\": " + joined(same) + ".", "Use the id.");
    return makeError("not_found", "There is no " + kind + " \"" + wanted + "\".", all.empty() ? "The song has none." : "There are " + joined(all) + (things.size() > all.size() ? " and more." : "."));
}

template <class Fn>
void eachTrack(const Project& song, Fn&& fn) {
    for (const auto& t : song.tracks) fn(*t);
    fn(*song.master);
}

Result<TrackId> findTrack(const Project& song, const std::string& wanted) {
    std::vector<Named> all;
    eachTrack(song, [&](const Track& t) { all.push_back({t.id.str(), t.name}); });
    auto id = findThing(all, "track", wanted);
    if (!id) return id.error();
    return TrackId::parse(*id).value_or(TrackId{});
}

Result<ClipId> findClip(const Project& song, const std::string& wanted) {
    std::vector<Named> all;
    eachTrack(song, [&](const Track& t) { for (const auto& c : t.clips) all.push_back({c->id.str(), c->name}); });
    auto id = findThing(all, "clip", wanted);
    if (!id) return id.error();
    return ClipId::parse(*id).value_or(ClipId{});
}

Result<DeviceId> findDevice(const Project& song, const std::string& wanted) {
    std::vector<Named> all;
    eachTrack(song, [&](const Track& t) { for (const auto& d : t.devices) all.push_back({d->id.str(), d->name}); });
    auto id = findThing(all, "device", wanted);
    if (!id) return id.error();
    return DeviceId::parse(*id).value_or(DeviceId{});
}

std::string nameOf(const std::string& id, const std::string& name) { return name.empty() ? id : id + " " + name; }

Error noWindow(const std::string& what) {
    return makeError("no_window", "Bitlody runs without a window, so " + what + ".", "Start Bitlody normally, without --headless, for this. Everything about the song works without a window.");
}

// ----------------------------------------------------------------------------------------- commands
CommandResult uiState(CommandContext& context, const Args&) {
    const EditorState& e = context.session.editor();
    const Project& song = context.session.document().project();
    const TempoMap map(song);
    const auto transport = context.session.engine().transport();
    const Track* owner = nullptr;
    const Clip* clip = e.clip ? song.findClip(e.clip, &owner) : nullptr;
    const Track* track = e.track ? song.findTrack(e.track) : nullptr;
    const Device* device = e.device ? song.findDevice(e.device) : nullptr;

    std::string text = std::string("window: ") + (context.session.ui.screenshot ? std::string("shows ") + toString(e.dock) + (clip && owner ? " of " + nameOf(clip->id.str(), clip->name) + " on " + nameOf(owner->id.str(), owner->name) : "") : "none (headless)");
    text += ", arrangement from " + positionText(map, beatsToTicks(std::max(0.0, e.arrangeStartBeat))) + " to " + positionText(map, beatsToTicks(std::max(0.0, e.arrangeEndBeat)));
    text += "\nplayhead: " + positionText(map, static_cast<Tick>(std::max(0.0, transport.tick))) + (transport.recording ? ", recording" : transport.playing ? ", playing" : ", stopped");
    text += "\nselected: ";
    std::vector<std::string> selected;
    if (track) selected.push_back("track " + nameOf(track->id.str(), track->name));
    std::vector<std::string> clips, notes;
    for (const auto& id : e.clips) clips.push_back(id.str());
    for (const auto& id : e.notes) notes.push_back(id.str());
    if (!clips.empty()) selected.push_back("clips " + joined(clips, " "));
    if (!notes.empty()) selected.push_back(counted(static_cast<std::int64_t>(notes.size()), "note") + " " + shortened(joined(notes, " "), 200));
    if (device) selected.push_back("device " + nameOf(device->id.str(), device->name));
    if (e.rangeEnd > e.rangeStart) selected.push_back("time " + positionText(map, e.rangeStart) + " to " + positionText(map, e.rangeEnd));
    text += selected.empty() ? "nothing" : joined(selected);

    const bool midi = clip && clip->type == ClipType::midi;
    std::vector<std::string> participants;
    if (midi && e.clips.size() > 1 && e.isSelected(clip->id)) {
        const std::unordered_set<ClipId> wanted(e.clips.begin(), e.clips.end());
        for (const auto& t : song.tracks)
            for (const auto& c : t->clips)
                if (c->type == ClipType::midi && wanted.contains(c->id)) participants.push_back(c->id.str());
    } else if (midi) participants.push_back(clip->id.str());
    const Json owned = notesByClipJson(e.notesByClip());
    if (midi) text += "\npiano roll: write " + clip->id.str() + ", participating " + joined(participants, " ") + ", notes_by_clip " + shortened(owned.dump(), 1200);

    const auto idOrNull = [](const std::string& id) { return id.empty() ? Json() : Json(id); };
    Json data = {{"window", static_cast<bool>(context.session.ui.screenshot)},
                 {"panel", toString(e.dock)},
                 {"browser", e.browserOpen},
                 {"ai_panel", e.aiPanelOpen},
                 {"visible", {{"from", ticksToBeats(beatsToTicks(e.arrangeStartBeat))}, {"to", ticksToBeats(beatsToTicks(e.arrangeEndBeat))}}},
                 {"playhead", roundTo(transport.tick / static_cast<double>(kTicksPerBeat), 3)},
                 {"playing", transport.playing},
                 {"recording", transport.recording},
                 {"track", idOrNull(e.track.str())},
                 {"clip", idOrNull(e.clip.str())},
                 {"device", idOrNull(e.device.str())},
                 {"clips", clips},
                 {"notes", notes},
                 {"write_clip", midi ? Json(clip->id.str()) : Json()},
                 {"participating_clips", participants},
                 {"notes_by_clip", owned},
                 {"range", e.rangeEnd > e.rangeStart ? Json{{"from", ticksToBeats(e.rangeStart)}, {"to", ticksToBeats(e.rangeEnd)}} : Json()},
                 {"grid", ticksToBeats(e.grid)},
                 {"snap", e.snap},
                 {"tools", {{"arrangement", toString(e.arrangeTool)}, {"piano_roll", toString(e.rollTool)}}}};
    return answer(std::move(text), std::move(data));
}

CommandResult uiSelect(CommandContext& context, const Args& args) {
    EditorState& editor = context.session.editor();
    const Project& song = context.session.document().project();
    const TempoMap map(song);
    // Everything is read before anything changes.
    TrackId track = editor.track;
    ClipId clip = editor.clip;
    DeviceId device = editor.device;
    std::vector<ClipId> clips = editor.clips;
    std::vector<NoteId> notes = editor.notes;
    Tick from = editor.rangeStart, to = editor.rangeEnd;
    if (args.boolean("clear")) {
        device = {};
        clips.clear();
        notes.clear();
        from = to = 0;
    }
    if (args.has("track")) {
        const auto found = findTrack(song, args.text("track"));
        if (!found) return found.error();
        track = *found;
    }
    if (args.has("clips")) {
        clips.clear();
        for (const auto& wanted : args["clips"]) {
            const auto found = findClip(song, wanted.get<std::string>());
            if (!found) return found.error();
            clips.push_back(*found);
        }
        if (!clips.empty()) clip = clips.front();
    }
    if (args.has("clip")) {
        const auto found = findClip(song, args.text("clip"));
        if (!found) return found.error();
        clip = *found;
        if (std::find(clips.begin(), clips.end(), clip) == clips.end()) clips = {clip};
    }
    if (clip != editor.clip) notes.clear();
    if (const Track* owner = nullptr; (args.has("clip") || args.has("clips")) && !args.has("track") && song.findClip(clip, &owner)) track = owner->id;
    NotesByClip owned;
    if (args.has("notes_by_clip")) {
        if (args.has("notes")) return makeError("invalid_params", "Give notes or notes_by_clip, but not both.");
        auto selection = readNotesByClip(args["notes_by_clip"], song);
        if (!selection) return selection.error();
        const Clip* writing = song.findClip(clip);
        const std::unordered_set<ClipId> wanted(clips.begin(), clips.end());
        for (const auto& [id, ids] : *selection)
            if (!writing || writing->type != ClipType::midi || (id != clip && (!wanted.contains(id) || !wanted.contains(clip))))
                return makeError("invalid_params", "Clip " + id.str() + " is not in the piano roll.", "Select the MIDI clips with clips and choose the writing clip with clip.");
        owned = std::move(*selection);
    }
    if (args.has("notes")) {
        const Clip* c = song.findClip(clip);
        if (!c) return makeError("invalid_params", "notes: there is no clip whose notes could be selected.", "Name it with \"clip\".");
        notes.clear();
        for (const auto& wanted : args["notes"]) {
            const auto id = NoteId::parse(wanted.get<std::string>());
            const auto& all = c->midi->notes;
            if (!id || std::none_of(all.begin(), all.end(), [&](const Note& n) { return n.id == *id; })) return makeError("not_found", "Clip " + nameOf(c->id.str(), c->name) + " has no note \"" + wanted.get<std::string>() + "\".");
            notes.push_back(*id);
        }
    }
    if (args.has("device")) {
        const auto found = findDevice(song, args.text("device"));
        if (!found) return found.error();
        device = *found;
        if (const Track* owner = nullptr; !args.has("track") && song.findDevice(device, &owner)) track = owner->id;
    }
    if (args.has("from") != args.has("to")) return makeError("invalid_params", "A time range needs both \"from\" and \"to\".");
    if (args.has("from")) {
        const auto start = readPosition(map, args["from"], "from"), end = readPosition(map, args["to"], "to");
        if (!start) return start.error();
        if (!end) return end.error();
        if (*end <= *start) return makeError("invalid_params", "to: " + positionText(map, *end) + " is not after " + positionText(map, *start) + ".", "\"to\" is where the range ends: bars 9 to 12 are from 9 to 13.");
        from = *start;
        to = *end;
    }
    editor.track = track;
    editor.clip = clip;
    editor.device = device;
    editor.clips = std::move(clips);
    if (args.has("notes_by_clip")) editor.setNotesByClip(std::move(owned));
    else {
        if (args.has("notes") || args.boolean("clear")) editor.setNotesByClip({});
        editor.notes = std::move(notes);
    }
    editor.rangeStart = from;
    editor.rangeEnd = to;
    editor.notify();
    return uiState(context, args);
}

CommandResult uiShow(CommandContext& context, const Args& args) {
    EditorState& editor = context.session.editor();
    const std::string panel = args.text("panel");
    const bool visible = args.boolean("visible", true);
    if (panel == "browser") editor.browserOpen = visible;
    else if (panel == "ai_panel") editor.aiPanelOpen = visible;
    else if (const auto tab = parseDockTab(panel)) {
        if (visible) editor.dock = *tab;
        else if (editor.dock == *tab) editor.dock = DockTab::none;
    }
    editor.notify();
    return answer("ok " + panel + (visible ? " is shown" : " is hidden"), {{"panel", toString(editor.dock)}, {"browser", editor.browserOpen}, {"ai_panel", editor.aiPanelOpen}});
}

CommandResult uiReveal(CommandContext& context, const Args& args) {
    const Project& song = context.session.document().project();
    TrackId track;
    ClipId clip;
    DeviceId device;
    if (args.has("track")) {
        const auto found = findTrack(song, args.text("track"));
        if (!found) return found.error();
        track = *found;
    }
    if (args.has("clip")) {
        const auto found = findClip(song, args.text("clip"));
        if (!found) return found.error();
        clip = *found;
    }
    if (args.has("device")) {
        const auto found = findDevice(song, args.text("device"));
        if (!found) return found.error();
        device = *found;
    }
    if (!track && !clip && !device) return makeError("invalid_params", "Say what to show: \"track\", \"clip\" or \"device\".");
    if (!context.session.ui.reveal) return noWindow("nothing can be shown to the user");
    context.session.ui.reveal(track, clip, device);
    return answer("ok the user sees it now");
}

int pngSize(const std::vector<std::uint8_t>& png, std::size_t at) {     // width at 16, height at 20
    return png.size() < at + 4 ? 0 : (png[at] << 24) | (png[at + 1] << 16) | (png[at + 2] << 8) | png[at + 3];
}

CommandResult uiScreenshot(CommandContext& context, const Args& args) {
    if (!context.session.ui.screenshot) return noWindow("there is nothing to take a picture of");
    const std::string panel = args.text("panel");
    auto image = context.session.ui.screenshot(panel, args.integer("scale"));
    if (!image) return image.error();
    const int width = pngSize(image->bytes, 16), height = pngSize(image->bytes, 20);
    CommandOutput out(Json{{"panel", panel}, {"width", width}, {"height", height}});
    out.text = (panel.empty() ? "The whole window" : panel) + ", " + std::to_string(width) + " x " + std::to_string(height) + " pixels.";
    out.images.push_back(std::move(*image));
    return out;
}

CommandResult uiLayout(CommandContext& context, const Args& args) {
    if (!context.session.ui.layout) return noWindow("there is no layout");
    Json layout = context.session.ui.layout();
    const std::string filter = lowerCase(args.text("filter"));
    std::string text = "units: " + dump(memberOf(layout, "width")) + " x " + dump(memberOf(layout, "height")) + ". id x,y wxh: what it is\n";
    Json controls = Json::array();
    for (const auto& c : memberOf(layout, "controls")) {
        const std::string id = textOf(c, "id"), what = textOf(c, "text");
        if (!filter.empty() && lowerCase(id).find(filter) == std::string::npos && lowerCase(what).find(filter) == std::string::npos) continue;
        text += id + " " + dump(memberOf(c, "x")) + "," + dump(memberOf(c, "y")) + " " + dump(memberOf(c, "w")) + "x" + dump(memberOf(c, "h")) + (what.empty() ? "" : ": " + what) + "\n";
        controls.push_back(c);
    }
    layout["controls"] = std::move(controls);
    return answer(trimmed(text), std::move(layout));
}

CommandResult uiInput(CommandContext& context, const Args& args) {
    if (!context.session.ui.input) return noWindow("there is nothing to click");
    const Json& events = args["events"];
    for (std::size_t i = 0; i < events.size(); ++i)
        if (auto r = context.session.ui.input(events[i]); !r)
            return makeError(r.error().code, "events[" + std::to_string(i) + "]: " + r.error().message + (i > 0 ? " The events before it have been carried out." : ""), r.error().hint);
    return answer("ok " + counted(static_cast<std::int64_t>(events.size()), "event") + ". ui_screenshot shows the result");
}

CommandResult pluginWindow(CommandContext& context, const Args& args) {
    const auto device = findDevice(context.session.document().project(), args.text("device"));
    if (!device) return device.error();
    const Device* d = context.session.document().project().findDevice(*device);
    if (d == nullptr || !d->isPlugin()) return makeError("invalid_params", args.text("device") + " is a built-in device: it has no window of its own.", "ui_reveal shows it in the window of Bitlody.");
    if (!context.session.ui.pluginWindow) return noWindow("plug-ins cannot show theirs");
    const bool open = args.boolean("visible", true);
    if (open) {
        const auto status = context.session.engine().deviceStatus(*device);
        if (status.state == DeviceState::loading) return makeError("busy", d->plugin.name + " is still loading.", "Try again in a moment.");
        if (status.state != DeviceState::ready) return makeError("plugin_failed", d->plugin.name + " is not running" + (status.message.empty() ? "." : ": " + status.message));
    }
    context.session.ui.pluginWindow(*device, open);
    return answer(open ? "ok the window of " + d->plugin.name + " is open" : "ok closed");
}

CommandResult uiToast(CommandContext& context, const Args& args) {
    if (!context.session.ui.toast) return noWindow("the user would not see the message");
    context.session.ui.toast(args.text("text"), args.text("kind"));
    return answer("ok shown");
}

}  // namespace

void addUiCommands(CommandRegistry& registry) {
    const auto add = [&](const char* name, const char* title, const char* titleZh, const char* description, CommandKind kind, std::vector<CommandParam> params, CommandResult (*run)(CommandContext&, const Args&)) {
        Command c;
        c.name = name;
        c.title = title;
        c.titleZh = titleZh;
        c.description = description;
        c.kind = kind;
        c.advanced = true;
        c.params = std::move(params);
        c.run = run;
        registry.add(std::move(c));
    };
    const auto position = [](const char* text) { return schema::raw(text); };
    const auto one = [](const char* text) { return schema::text(text); };

    add("ui_state", "View state", "界面状态", "What the user is looking at and has selected, including the piano roll write_clip, participating_clips and notes_by_clip, and where the playhead is.", CommandKind::query, {}, uiState);
    add("ui_select", "Select", "选择", "Selects tracks, clips, notes, a device or a time range in the user's window. Only what is given changes. Do this only when the user asks for it or to point at something you talk about.", CommandKind::control,
        {optional("track", one("Id or name")), optional("clip", one("Clip to edit, id or name. Choosing a member of the current selection preserves the other clips.")), optional("clips", schema::list(schema::text(""), "Arrangement selection. Select several MIDI clips to compare them in the piano roll. The first is active unless clip is given. Select one to exit.")), optional("notes", schema::list(schema::text(""), "Note ids of the clip, [] for none")),
         optional("notes_by_clip", schema::map(schema::list(schema::text("Note id"), "Selected notes"), "Note ids grouped by participating clip id, instead of notes. {} clears the selection.")),
         optional("device", one("Id or name")), optional("from", position("Start of a time range, \"9:1\" or 9")), optional("to", position("Its end")), optional("clear", schema::boolean("First forget the selected clips, notes, device and time"))}, uiSelect);
    add("ui_show", "Show panel", "显示面板", "Opens or closes a panel of the window.", CommandKind::control,
        {required("panel", schema::oneOf({"piano_roll", "step_grid", "mixer", "devices", "audio_clip", "browser", "ai_panel"}, "Which one")), optional("visible", schema::withDefault(schema::boolean("false closes it"), true))}, uiShow);
    add("ui_reveal", "Show in window", "在界面中定位", "Scrolls the user's window to a track, clip or device and makes it flash.", CommandKind::control, {optional("track", one("Id or name")), optional("clip", one("Id or name")), optional("device", one("Id or name"))}, uiReveal);
    add("ui_screenshot", "Screenshot", "截图", "A picture of the user's window or of one panel. To look at notes or a mix use the tool \"look\", which draws bar numbers and note names.", CommandKind::query,
        {optional("panel", one("Id from ui_layout such as \"mixer\"; default: the whole window")), optional("scale", schema::withDefault(schema::integer("Pixels per unit", 1, 4), 1))}, uiScreenshot);
    add("ui_layout", "Window layout", "界面布局", "Lists the panels and controls of the window with their ids and rectangles, for ui_screenshot and ui_input.", CommandKind::query, {optional("filter", one("Only those with this text in their id or description"))}, uiLayout);
    add("ui_input", "Mouse and keyboard", "模拟输入",
        "Clicks, drags and types in the window like a user, for testing the interface. For everything about the song use the other commands: they are safer and say what they did. Events: {\"type\":\"click\",\"target\":\"play\"}, "
        "{\"type\":\"click\",\"x\":10,\"y\":20,\"count\":2,\"button\":\"right\",\"mods\":\"ctrl+shift\"}, {\"type\":\"drag\",\"from\":[10,20],\"to\":[90,20]}, {\"type\":\"move\"|\"down\"|\"up\"|\"wheel\",\"x\":10,\"y\":20,\"dy\":-1}, {\"type\":\"key\",\"key\":\"ctrl+z\"}, {\"type\":\"text\",\"text\":\"Bass\"}.",
        CommandKind::control, {required("events", schema::list(Json{{"type", "object"}}, "One after the other"))}, uiInput);
    add("plugin_window", "Plug-in window", "插件窗口", "Opens or closes the window a plug-in brings along. The user sees it; its parameters are easier to change with device_edit.", CommandKind::control,
        {required("device", one("Id or name of the plug-in on the track")), optional("visible", schema::withDefault(schema::boolean("false closes it"), true))}, pluginWindow);
    add("ui_toast", "Show message", "显示消息", "Shows a short message in the window. Use it for something the user should notice right now; everything else belongs into your answer.", CommandKind::control,
        {required("text", schema::text("One sentence in the user's language")), optional("kind", schema::withDefault(schema::oneOf({"info", "success", "warning", "error"}, "Tone"), "info"))}, uiToast);
}

}  // namespace bitlody::server
