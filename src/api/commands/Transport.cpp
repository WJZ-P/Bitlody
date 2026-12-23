// The transport tool and the single commands for playing, recording, the playhead, the loop and the metronome.
// None of this is part of the undo history.
#include "api/commands/Commands.h"
#include "api/commands/support/Describe.h"
#include "api/commands/support/Operations.h"

#include <algorithm>
#include <cmath>

namespace bitlody::cmd {

namespace {

// The loop and the armed tracks of the open song count, also while an AI prepares a proposal.
CommandContext onOpenSong(CommandContext& context) { return {context.session, context.session.document(), context.actor}; }

Tick playhead(Session& session) { return std::max<Tick>(0, static_cast<Tick>(std::llround(session.engine().transport().tick))); }

// `playing at 25:1 (0:50) | loop bars 9-16 on | metronome off | 118 BPM`
CommandOutput state(CommandContext& context, const std::string& what = {}) {
    Session& session = context.session;
    const Project& p = session.document().project();
    const auto now = session.engine().transport();
    const BarTime time(p);
    const Tick at = playhead(session);
    const bool loops = p.loop.enabled && p.loop.end > p.loop.start;
    const bool metronome = session.engine().settings().metronome;
    Json data = {{"playing", now.playing}, {"recording", now.recording}, {"at", time.text(at)}, {"beat", ticksToBeats(at)}, {"seconds", now.seconds}, {"bpm", now.bpm}, {"loop", loops}, {"metronome", metronome}};
    if (p.loop.end > p.loop.start) data["loop_bars"] = time.shortText({p.loop.start, p.loop.end});
    std::string text = (what.empty() ? now.recording ? "recording" : now.playing ? "playing" : "stopped" : what) + " at " + time.text(at) + " (" + clockText(time.map().ticksToSeconds(static_cast<double>(at))) + ")";
    text += " | loop " + (p.loop.end > p.loop.start ? time.text(Span{p.loop.start, p.loop.end}) + (loops ? " on" : " off") : std::string("off"));
    text += std::string(" | metronome ") + (metronome ? "on" : "off") + " | " + numberText(time.map().bpmAt(static_cast<double>(at)), 2) + " BPM";
    Warnings warnings;
    if (const auto error = session.engine().audioError(); !error.empty() && (now.playing || what == "playing")) warnings.add("Nobody hears this: " + error, Warnings::Level::serious);
    return answer(std::move(data), std::move(text), &warnings);
}

// ------------------------------------------------------------------------------------------- loop
CommandResult setLoop(CommandContext& context, Span range, bool on) {
    CommandContext open = onOpenSong(context);
    if (range.empty()) return makeError("out_of_range", "The loop needs a length.");
    const auto r = runSessionEdit(open, "Set loop", [&](EditScope& s) -> Result<Outcome> {
        s.song.loop = {on, range.start, range.end};
        return Outcome{};
    });
    if (!r) return r.error();
    return state(context);
}

// What the loop is set to when nobody says where: the time selection, the selected clips, or four bars.
Span usualLoop(CommandContext& context) {
    const Project& p = context.session.document().project();
    const EditorState& e = context.session.editor();
    if (e.rangeEnd > e.rangeStart) return {e.rangeStart, e.rangeEnd};
    Span around{edit::kMaxPosition, 0};
    for (const ClipId id : e.clips)
        if (const Clip* c = p.findClip(id)) around = {std::min(around.start, c->start), std::max(around.end, c->end())};
    if (!around.empty()) return around;
    const BarTime time(p);
    const Tick start = time.barAt(playhead(context.session)).start;
    return {start, time.plusBars(start, 4.0)};
}

CommandResult toggleLoop(CommandContext& context, std::optional<bool> on) {
    const LoopRange& now = context.session.document().project().loop;
    const bool wanted = on.value_or(!now.enabled);
    const Span range = now.end > now.start ? Span{now.start, now.end} : usualLoop(context);
    return setLoop(context, range, wanted);
}

// --------------------------------------------------------------------------------- play and record
// "9:3.5", "start", "end", "loop_start", "loop_end", "next_marker", "previous_marker", "selection", "+1 bar", "-2 beats"
Result<Tick> readPlace(CommandContext& context, const Json& value, const std::string& name) {
    const Project& p = context.session.document().project();
    const BarTime time(p);
    const Tick now = playhead(context.session);
    if (value.is_string()) {
        const std::string text = lowerCase(trimmed(value.get_ref<const std::string&>()));
        if (text == "loop_start") return p.loop.start;
        if (text == "loop_end") return p.loop.end;
        if (text == "selection") {
            const EditorState& e = context.session.editor();
            if (e.rangeEnd > e.rangeStart) return e.rangeStart;
            Tick first = edit::kMaxPosition;
            for (const ClipId id : e.clips)
                if (const Clip* c = p.findClip(id)) first = std::min(first, c->start);
            if (first == edit::kMaxPosition) return makeError("missing_target", name + ": nothing is selected.");
            return first;
        }
        if (text == "next_marker") {
            for (const auto& m : p.markers)
                if (m.pos > now) return m.pos;
            return makeError("not_found", "There is no marker behind " + time.text(now) + ".");
        }
        if (text == "previous_marker") {
            // While playing, a second press within the first beat goes to the marker before that.
            const Tick before = context.session.engine().transport().playing ? now - kTicksPerBeat : now;
            for (auto m = p.markers.rbegin(); m != p.markers.rend(); ++m)
                if (m->pos < before) return m->pos;
            return Tick{0};
        }
        if (text.size() > 1 && (text.front() == '+' || text.front() == '-')) {
            std::string_view rest = std::string_view(text).substr(1);
            const auto count = takeNumber(rest);
            if (count && (trimmed(rest) == "bar" || trimmed(rest) == "bars")) {
                // From inside a bar, "-1 bar" goes to its start first, as rewind buttons do.
                const Tick start = time.barAt(now).start;
                const double bars = text.front() == '-' ? -(*count - (now > start ? 1.0 : 0.0)) : *count;
                return std::max<Tick>(0, time.plusBars(start, std::max(bars, -static_cast<double>(time.map().barIndexAt(start)))));
            }
            const auto by = time.length(std::string(text.substr(1)), now, name);
            if (!by) return by.error();
            return std::max<Tick>(0, text.front() == '-' ? now - *by : now + *by);
        }
    }
    return time.position(value, name);
}

CommandResult play(CommandContext& context, const Args& args) {
    if (args.has("at")) {
        const auto at = readPlace(context, args["at"], "at");
        if (!at) return at.error();
        context.session.engine().playFrom(*at);
        return state(context, "playing");
    }
    context.session.engine().play();
    return state(context, "playing");
}

// Stop while nothing plays: first back to where playback started, then to the start of the song, and silence
// for notes that hang.
CommandResult stop(CommandContext& context) {
    Engine& engine = context.session.engine();
    const auto now = engine.transport();
    if (now.playing || now.recording || now.countIn > 0) {
        engine.stop();
        return state(context, "stopped");
    }
    const Tick before = playhead(context.session);
    engine.stopAndReturn();
    if (playhead(context.session) == before) {
        engine.setPosition(0);
        engine.panic();
    }
    return state(context, "stopped");
}

CommandResult record(CommandContext& context) {
    Session& session = context.session;
    CommandContext open = onOpenSong(context);
    const Project& p = session.document().project();
    if (session.engine().transport().recording) {
        session.engine().stop();
        return state(context, "stopped");
    }
    const auto canRecord = [](const Track& t) { return t.type == TrackType::instrument || t.type == TrackType::audio; };
    std::vector<std::string> armed;
    for (const auto& t : p.tracks)
        if (t->armed && canRecord(*t)) armed.push_back(trackName(*t));
    if (armed.empty()) {
        const Track* selected = p.findTrack(session.editor().track);
        if (!selected || !canRecord(*selected)) return makeError("missing_target", "No track is armed for recording.", "Arm one with track_arm, or select an instrument or audio track first.");
        armed.push_back(trackName(*selected));
        if (auto r = runSessionEdit(open, "Arm track", [id = selected->id](EditScope& s) -> Result<Outcome> {
                s.song.editTrack(id)->armed = true;
                return Outcome{};
            });
            !r)
            return r.error();
    }
    session.engine().record();
    CommandOutput out = state(context, "recording");
    out.text = "recording " + joined(armed) + out.text.substr(std::string("recording").size());
    out.data["armed"] = armed;
    return out;
}

CommandResult seek(CommandContext& context, const Json& to, const std::string& name) {
    const auto at = readPlace(context, to, name);
    if (!at) return at.error();
    context.session.engine().setPosition(*at);
    CommandOutput out = state(context);
    out.data["at"] = BarTime(context.session.document().project()).text(*at);
    return out;
}

CommandResult metronome(CommandContext& context, const Args& args) {
    Engine& engine = context.session.engine();
    EngineSettings settings = engine.settings();
    static const ParamSpec level = ParamSpec::db("level", "Metronome", "节拍器", -40, 6, -9);
    Warnings warnings;
    if (args.has("level")) {
        const auto v = readValue(args["level"], level, "level", warnings, settings.metronomeDb);
        if (!v) return v.error();
        settings.metronomeDb = *v;
    }
    if (args.has("count_in")) settings.countInBars = args.integer("count_in");
    if (args.has("on") || (!args.has("level") && !args.has("count_in"))) settings.metronome = args.boolean("on", !settings.metronome);
    engine.setSettings(settings);
    return answer({{"on", settings.metronome}, {"level", settings.metronomeDb}, {"count_in", settings.countInBars}},
                  std::string("metronome ") + (settings.metronome ? "on" : "off") + ", " + levelText(settings.metronomeDb) + ", count-in " + (settings.countInBars == 0 ? "off" : plural(settings.countInBars, "bar")), &warnings);
}

CommandResult runTransport(CommandContext& context, const Args& args) {
    const std::string action = args.text("action", args.has("bars") ? "loop" : "state");
    if (args.has("bars")) {
        const auto range = BarTime(context.session.document().project()).range(args["bars"], "bars");
        if (!range) return range.error();
        if (action != "play" && action != "loop" && action != "record") return makeError("invalid_params", "bars: only play, record and loop take a range.", "To go to a position use {\"action\":\"seek\",\"at\":\"9\"}.");
        if (auto r = setLoop(context, *range, args.boolean("on", true)); !r) return r;
        if (action == "loop") return state(context);
        context.session.engine().setPosition(range->start);
    }
    if (action == "play") return play(context, args);
    if (action == "stop") {
        context.session.engine().stop();
        return state(context, "stopped");
    }
    if (action == "record") return record(context);
    if (action == "seek") {
        if (!args.has("at")) return makeError("invalid_params", "Where to? \"at\" is missing.", "Write bar:beat, e.g. \"9:1\".");
        return seek(context, args["at"], "at");
    }
    if (action == "loop") return toggleLoop(context, args.has("on") ? std::optional<bool>(args.boolean("on")) : std::nullopt);
    if (action == "metronome") return metronome(context, args);
    if (action == "panic") context.session.engine().panic();
    return state(context);
}

}  // namespace

void addTransportCommands(CommandRegistry& registry, const MemoryPtr&) {
    const auto add = [&](std::string name, std::string title, std::string titleZh, std::string description, std::vector<CommandParam> params, bool palette, std::function<CommandResult(CommandContext&, const Args&)> run) {
        Command c;
        c.name = std::move(name);
        c.title = std::move(title);
        c.titleZh = std::move(titleZh);
        c.description = std::move(description);
        c.kind = CommandKind::control;
        c.params = std::move(params);
        c.advanced = true;
        c.palette = palette;
        c.run = std::move(run);
        registry.add(std::move(c));
    };
    const char* const places = "bar:beat, \"start\", \"end\", \"loop_start\", \"loop_end\", \"next_marker\", \"previous_marker\", \"selection\", \"+1 bar\" or \"-1 bar\"";

    Command tool;
    tool.name = "transport";
    tool.title = "Transport";
    tool.titleZh = "走带";
    tool.description = "Plays the song for the user and tells where the playhead is. You cannot hear it: use analyze. Examples: {\"action\":\"play\",\"at\":\"9\"}, {\"action\":\"play\",\"bars\":\"9-16\"} (loops these bars), {\"action\":\"stop\"}. "
                       "This moves the playhead of the user, so do it when asked to, or to let them hear a result.";
    tool.kind = CommandKind::control;
    tool.params = {optional("action", schema::oneOf({"state", "play", "stop", "record", "seek", "loop", "metronome", "panic"}, "Default state; panic silences hanging notes")), untyped("at", "bar:beat, for play and seek"), untyped("bars", "Loop range, \"9-16\""), optional("on", schema::boolean("For loop and metronome"))};
    tool.run = runTransport;
    registry.add(std::move(tool));

    add("transport_play", "Play", "播放", "Starts playback at the playhead or at a position.", {untyped("at", places)}, true, play);
    add("transport_stop", "Stop", "停止", "Stops playback. Called again it returns to where playback started, and then to the start of the song.", {}, true, [](CommandContext& c, const Args&) { return stop(c); });
    add("transport_toggle", "Play or stop", "播放/停止", "Starts playback at the playhead, or stops it there.", {}, true, [](CommandContext& c, const Args&) {
        Engine& e = c.session.engine();
        const bool playing = e.transport().playing;
        if (playing) e.stop();
        else e.play();
        CommandOutput out = state(c, playing ? "stopped" : "playing");
        out.data["playing"] = !playing;
        return CommandResult(std::move(out));
    });
    add("transport_toggle_return", "Play, or stop and return", "播放/停止并返回", "Starts playback, or stops it and goes back to where it started.", {}, true, [](CommandContext& c, const Args&) {
        Engine& e = c.session.engine();
        const bool playing = e.transport().playing;
        if (playing) e.stopAndReturn();
        else e.play();
        CommandOutput out = state(c, playing ? "stopped" : "playing");
        out.data["playing"] = !playing;
        return CommandResult(std::move(out));
    });
    add("transport_record", "Record", "录音", "Records on all armed tracks, or on the selected track when none is armed. Called again it stops. The recording becomes a clip.", {}, true, [](CommandContext& c, const Args&) { return record(c); });
    add("transport_seek", "Go to position", "跳转到位置", "Moves the playhead. Playback goes on from there.", {untyped("to", places, true)}, false, [](CommandContext& c, const Args& a) { return seek(c, a["to"], "to"); });
    add("panic", "Stop all sound", "全部静音", "Silences everything at once: hanging notes, echoes, reverbs, previews.", {}, true, [](CommandContext& c, const Args&) {
        c.session.engine().panic();
        c.session.engine().stopPreview();
        return CommandResult(answer({}, "all sound is off"));
    });
    add("loop_set", "Set loop", "设置循环区", "Sets the loop range and switches it on. Default: the time selection, the selected clips, or four bars from the playhead. \"start\" or \"end\" alone moves one edge.",
        {untyped("bars", "\"9-16\""), untyped("start", "bar:beat, or \"playhead\""), untyped("end", "bar:beat, or \"playhead\""), optional("on", schema::boolean("false = only set the range"))}, true, [](CommandContext& c, const Args& a) -> CommandResult {
            const Project& p = c.session.document().project();
            const bool on = a.boolean("on", true);
            if (a.has("bars")) {
                const auto range = BarTime(p).range(a["bars"], "bars");
                if (!range) return range.error();
                return setLoop(c, *range, on);
            }
            if (!a.has("start") && !a.has("end")) return setLoop(c, usualLoop(c), on);
            Span range{p.loop.start, p.loop.end};
            for (const auto& [name, edge] : {std::pair<const char*, Tick*>{"start", &range.start}, std::pair<const char*, Tick*>{"end", &range.end}})
                if (a.has(name)) {
                    const auto at = a[name] == "playhead" ? Result<Tick>(playhead(c.session)) : readPlace(c, a[name], name);
                    if (!at) return at.error();
                    *edge = *at;
                }
            // An edge that is moved past the other one pushes it along.
            const Tick bar = BarTime(p).barAt(a.has("start") ? range.start : range.end).length();
            if (range.empty()) (a.has("start") ? range.end : range.start) = a.has("start") ? range.start + bar : std::max<Tick>(0, range.end - bar);
            return setLoop(c, range, on);
        });
    add("loop_toggle", "Loop on or off", "开关循环", "Switches looping on or off. Without a loop range it takes the selection, or four bars from the playhead.", {optional("on", schema::boolean("Default: the opposite of now"))}, true,
        [](CommandContext& c, const Args& a) { return toggleLoop(c, a.has("on") ? std::optional<bool>(a.boolean("on")) : std::nullopt); });
    add("metronome_toggle", "Metronome on or off", "开关节拍器", "Switches the click on or off, or sets its level and the count-in before recording.",
        {optional("on", schema::boolean("Default: the opposite of now")), untyped("level", "\"-9dB\""), optional("count_in", schema::integer("Bars counted before recording starts", 0, 4))}, true, metronome);
}

}  // namespace bitlody::cmd
