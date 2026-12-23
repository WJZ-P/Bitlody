#include "api/commands/support/Operations.h"

#include "api/commands/support/Describe.h"
#include "core/Diff.h"
#include "core/ProjectJson.h"

#include <algorithm>
#include <memory>
#include <optional>

namespace bitlody::cmd {

namespace {

constexpr const char* kUnchanged = "Nothing was changed.";

// Texts and lists of texts are both fine for targets.
Result<std::vector<std::string>> texts(const Json& value, const std::string& name) {
    std::vector<std::string> out;
    if (value.is_string()) {
        out.push_back(value.get<std::string>());
    } else if (value.is_array()) {
        for (const auto& e : value) {
            if (!e.is_string()) return makeError("invalid_params", name + ": expected ids or names, got " + e.dump() + ".");
            out.push_back(e.get<std::string>());
        }
    }
    if (out.empty()) return makeError("invalid_params", name + ": expected an id or a name, or a list of them.");
    return out;
}

std::string label(const std::string& id, const std::string& name) { return name.empty() ? id : id + " " + name; }

}  // namespace

// ----------------------------------------------------------------------------------------- targets
Result<TrackId> EditScope::track(const Args& args, const char* name) const {
    if (args.has(name)) {
        const auto wanted = texts(args[name], name);
        if (!wanted) return wanted.error();
        if (wanted->size() > 1) return makeError("invalid_params", std::string(name) + ": expected one track, got " + std::to_string(wanted->size()) + ".");
        return findTrack(song, wanted->front());
    }
    const Track* selected = song.findTrack(session().editor().track);
    if (useSelection && selected) return selected->id;
    return makeError("missing_target", std::string("Which track? \"") + name + "\" is missing.", selected ? "The user has selected " + label(selected->id.str(), selected->name) + "." : "Give a track id or name; song_read lists them.");
}

Result<std::vector<TrackId>> EditScope::tracks(const Args& args, const char* name) const {
    if (args.has(name)) return findTracks(song, args[name], name);
    const auto one = track(args, name);
    if (!one) return one.error();
    return std::vector<TrackId>{*one};
}

Result<ClipId> EditScope::clip(const Args& args, const char* name) const {
    auto all = clips(args, name);
    if (!all) return all.error();
    if (all->size() > 1) return makeError("invalid_params", std::string(name) + ": expected one clip, got " + std::to_string(all->size()) + ".");
    return all->front();
}

Result<std::vector<ClipId>> EditScope::clips(const Args& args, const char* name) const {
    std::vector<ClipId> out;
    if (args.has(name)) {
        const auto wanted = texts(args[name], name);
        if (!wanted) return wanted.error();
        // "Bassline" on its own track is unique even when other tracks have a clip of that name.
        TrackId within;
        if (args.has("track") && args["track"].is_string())
            if (const auto t = findTrack(song, args.text("track"))) within = *t;
        for (const auto& text : *wanted) {
            auto id = findClip(song, text, within);
            if (!id && within) id = findClip(song, text);       // for moves, "track" is where the clip goes
            if (!id) return id.error();
            if (std::find(out.begin(), out.end(), *id) == out.end()) out.push_back(*id);
        }
        return out;
    }
    const EditorState& editor = session().editor();
    for (const ClipId id : editor.clips)
        if (song.findClip(id)) out.push_back(id);
    if (out.empty() && song.findClip(editor.clip)) out.push_back(editor.clip);
    if (useSelection && !out.empty()) return out;
    std::string hint = "Give a clip id or name; song_read lists them.";
    if (!out.empty()) {
        std::vector<std::string> ids;
        for (const ClipId id : out) ids.push_back(id.str());
        hint = "The user has selected " + joined(ids) + ".";
    }
    return makeError("missing_target", std::string("Which clip? \"") + name + "\" is missing.", hint);
}

Result<DeviceId> EditScope::device(const Args& args, const char* name) const {
    TrackId within;
    if (args.has("track") && args["track"].is_string()) {
        const auto t = findTrack(song, args.text("track"));
        if (!t) return t.error();
        within = *t;
    }
    if (args.has(name)) {
        if (!args[name].is_string()) return makeError("invalid_params", std::string(name) + ": expected a device id or name, got " + args[name].dump() + ".");
        return findDevice(song, args.text(name), within);
    }
    const Device* selected = song.findDevice(session().editor().device);
    if (useSelection && selected) return selected->id;
    return makeError("missing_target", std::string("Which device? \"") + name + "\" is missing.", selected ? "The user has selected " + label(selected->id.str(), selected->name) + "." : "Give a device id or name; song_read lists them.");
}

Result<Tick> EditScope::position(const Args& args, const char* name) const {
    if (args.has(name)) return time().position(args[name], name);
    if (useSelection) return std::max<Tick>(0, static_cast<Tick>(std::llround(session().engine().transport().tick)));
    return makeError("missing_position", std::string("Where? \"") + name + "\" is missing.", "Write bar:beat, e.g. \"9:1\".");
}

// ----------------------------------------------------------------------------------------- answers
std::string okText(const CommandContext& context, const std::vector<std::string>& lines) {
    const std::string head = std::string("ok rev ") + std::to_string(context.doc.revision());
    if (lines.empty()) return head;
    if (lines.size() == 1 && lines.front().find('\n') == std::string::npos) return head + " | " + lines.front();
    return head + "\n" + joined(lines, "\n");
}

CommandOutput answer(Json data, std::string text, Warnings* warnings) {
    CommandOutput out(std::move(data));
    out.text = std::move(text);
    if (warnings) out.warnings = warnings->take();
    return out;
}

Error nothingChanged(Error e) {
    if (e.message.find(kUnchanged) == std::string::npos) e.message += std::string(e.message.empty() || e.message.back() == '\n' ? "" : " ") + kUnchanged;
    return e;
}

Error combined(const std::vector<Problem>& problems) {
    const auto located = [](const Problem& p) { return (p.where.empty() ? "" : p.where + ": ") + p.error.message; };
    if (problems.size() == 1) return makeError(problems.front().error.code, located(problems.front()), problems.front().error.hint);
    static constexpr std::size_t kMost = 6;
    Error e = makeError(problems.front().error.code, std::to_string(problems.size()) + " problems. " + kUnchanged);
    for (std::size_t i = 0; i < problems.size() && i < kMost; ++i) {
        const auto& p = problems[i];
        e.message += "\n- " + located(p) + (p.error.hint.empty() ? "" : " " + p.error.hint);
    }
    if (problems.size() > kMost) e.message += "\n- and " + std::to_string(problems.size() - kMost) + " more";
    return e;
}

CommandParam untyped(std::string name, std::string description, bool isRequired) {
    Json schema = Json::object();
    if (!description.empty()) schema["description"] = std::move(description);
    return {std::move(name), std::move(schema), isRequired};
}

// ------------------------------------------------------------------------------------------ running
namespace {

struct Step {
    std::string where;
    std::function<Result<Outcome>(EditScope&)> run;
};

// Tracks that the user has locked must come out of an edit by an AI as they were. Comparing states also
// catches what reaches a track indirectly: linked clips, deleted return tracks, inserted time.
Result<void> checkLocks(const Project& before, const Project& after) {
    for (const auto& t : before.tracks) {
        if (!t->locked) continue;
        const Track* now = after.findTrack(t->id);
        if (now == &*t || (now && trackToJson(*now) == trackToJson(*t))) continue;
        return makeError("locked", trackName(*t) + " is locked by the user" + (now ? "" : " and cannot be removed") + ".", "Ask the user to unlock it, or work on a copy: track_edit with the operation \"duplicate\".");
    }
    return {};
}

// Runs all steps on one copy of the song and publishes it when every one of them worked.
CommandResult runSteps(CommandContext& context, const std::string& title, const std::vector<Step>& steps, bool single) {
    Warnings warnings;
    std::vector<Outcome> outcomes;
    bool unchanged = false;
    const ProjectPtr original = context.doc.snapshot();
    const auto edited = context.doc.edit(EditInfo(title, context.actor), [&](Project& song) -> Result<void> {
        std::vector<Problem> problems;
        for (const auto& step : steps) {
            const Project before = song;
            EditScope scope{context, song, warnings, single};
            auto outcome = step.run(scope);
            if (outcome) {
                outcomes.push_back(std::move(*outcome));
                continue;
            }
            song = before;
            // What refers to something that an earlier, failed operation should have made is no news.
            if (!problems.empty() && outcome.error().code == "not_found") continue;
            problems.push_back({step.where, outcome.error()});
        }
        if (!problems.empty()) return combined(problems);
        song.normalise();
        if (context.actor.isAi())
            if (auto r = checkLocks(*original, song); !r) return r;
        if (diffProjects(*original, song).empty()) {
            unchanged = true;
            return makeError("unchanged", {});      // no empty undo step
        }
        return {};
    });
    if (!edited && !unchanged) return nothingChanged(edited.error());

    CommandOutput out;
    std::vector<std::string> lines;
    Json results = Json::array();
    for (auto& o : outcomes) {
        // All lines describe the final state, so operations on the same thing often say the same.
        if (o.text)
            if (auto line = o.text(context.project()); !line.empty() && std::find(lines.begin(), lines.end(), line) == lines.end()) lines.push_back(std::move(line));
        results.push_back(std::move(o.data));
    }
    if (single) out.data = results.empty() ? Json::object() : results[0];
    else out.data = {{"results", std::move(results)}};
    out.data["revision"] = context.doc.revision();
    if (unchanged) {
        out.data["changed"] = false;
        lines.insert(lines.begin(), "Already so, nothing had to change.");
    }
    out.text = okText(context, lines);
    out.warnings = warnings.take();
    // People continue with what they just made. An AI must not take the selection away from them.
    if (!context.actor.isAi() && !context.isProposal()) {
        EditorState& editor = context.session.editor();
        bool selected = false;
        for (const auto& o : outcomes)
            if (o.select) {
                o.select(editor);
                selected = true;
            }
        if (selected) {
            editor.prune(context.project());
            editor.notify();
        }
    }
    return out;
}

// "add(name?, type?, sound?), remove(track)"
std::string signatures(const std::vector<Operation>& operations) {
    std::string out;
    for (const auto& o : operations) {
        if (o.op.empty()) continue;
        std::string params;
        for (const bool wanted : {true, false})
            for (const auto& p : o.params)
                if (p.required == wanted) params += (params.empty() ? "" : ", ") + p.name + (p.required ? "" : "?");
        out += (out.empty() ? "" : ", ") + o.op + "(" + params + ")";
    }
    return out;
}

// The operation that a caller meant who left out "op": the owner of a field that no other operation has.
std::string impliedOp(const Tool& tool, const Json& values) {
    const auto knows = [](const Operation& o, const std::string& field) { return !o.op.empty() && std::any_of(o.params.begin(), o.params.end(), [&](const auto& p) { return p.name == field; }); };
    for (auto it = values.begin(); it != values.end(); ++it) {
        const auto owner = std::find_if(tool.operations.begin(), tool.operations.end(), [&](const Operation& o) { return knows(o, it.key()); });
        if (owner != tool.operations.end() && std::none_of(owner + 1, tool.operations.end(), [&](const Operation& o) { return knows(o, it.key()); })) return owner->op;
    }
    return tool.usualOp;
}

void addMissing(std::vector<CommandParam>& into, const std::vector<CommandParam>& more, bool keepRequired) {
    for (const auto& p : more)
        if (std::none_of(into.begin(), into.end(), [&](const auto& q) { return q.name == p.name; })) into.push_back({p.name, p.schema, keepRequired && p.required});
}

}  // namespace

CommandResult runEdit(CommandContext& context, const std::string& title, const std::function<Result<Outcome>(EditScope&)>& fn) {
    return runSteps(context, title, {{{}, fn}}, true);
}

CommandResult runSessionEdit(CommandContext& context, const std::string& title, const std::function<Result<Outcome>(EditScope&)>& fn) {
    Warnings warnings;
    Outcome outcome;
    const auto r = context.doc.edit(EditInfo(title, context.actor, {}, false), [&](Project& song) -> Result<void> {
        EditScope scope{context, song, warnings, true};
        auto o = fn(scope);
        if (!o) return o.error();
        outcome = std::move(*o);
        return {};
    });
    if (!r) return nothingChanged(r.error());
    std::string text = outcome.text ? okText(context, {outcome.text(context.project())}) : std::string();
    return answer(std::move(outcome.data), std::move(text), &warnings);
}

void addTool(CommandRegistry& registry, Tool declaration) {
    const auto tool = std::make_shared<const Tool>(std::move(declaration));

    // ---- The tool itself
    std::vector<std::string> names;
    std::vector<CommandParam> fields;
    for (const auto& o : tool->operations) {
        if (o.op.empty()) continue;
        names.push_back(o.op);
        addMissing(fields, o.params, false);
    }
    fields.insert(fields.begin(), CommandParam{"op", schema::oneOf(names, {}), tool->usualOp.empty()});
    Command c;
    c.name = tool->name;
    c.title = tool->title;
    c.titleZh = tool->titleZh;
    c.description = tool->description + "\nops: " + signatures(tool->operations) + ".";
    c.kind = CommandKind::edit;
    c.params = tool->shared;
    c.params.insert(c.params.begin(), required("ops", schema::list(schema::object(fields, {}), "Done in order, all or nothing")));
    c.run = [tool](CommandContext& context, const Args& args) -> CommandResult {
        const Json& ops = args["ops"];
        if (ops.empty()) return nothingChanged(makeError("invalid_params", tool->name + ": \"ops\" is empty."));
        std::vector<Step> steps;
        std::vector<Problem> problems;
        for (std::size_t i = 0; i < ops.size(); ++i) {
            Json values = ops[i];
            const std::string name = values.contains("op") && values["op"].is_string() ? values["op"].get<std::string>() : impliedOp(*tool, values);
            values.erase("op");
            const auto op = std::find_if(tool->operations.begin(), tool->operations.end(), [&](const Operation& o) { return o.op == name; });
            const std::string where = "ops[" + std::to_string(i) + "] " + name;
            for (const auto& p : tool->shared)      // the operation may override what is given for all
                if (args.has(p.name.c_str()) && (!values.contains(p.name) || values[p.name].is_null())) values[p.name] = args[p.name.c_str()];
            std::vector<CommandParam> accepted = op->params;
            addMissing(accepted, tool->shared, true);
            if (auto valid = validateJson(values, schema::object(accepted, {}), {}); !valid) {
                problems.push_back({where, valid.error()});
                continue;
            }
            const Operation* operation = &*op;
            steps.push_back({where, [operation, values](EditScope& scope) { return operation->run(scope, Args(values)); }});
        }
        if (!problems.empty()) return nothingChanged(combined(problems));
        return runSteps(context, tool->title, steps, false);
    };
    registry.add(std::move(c));

    // ---- Each operation as a command
    for (const auto& o : tool->operations) {
        if (o.command.empty()) continue;
        Command single;
        single.name = o.command;
        single.title = o.title;
        single.titleZh = o.titleZh;
        single.description = o.description;
        single.kind = CommandKind::edit;
        single.advanced = true;
        single.palette = o.palette;
        single.params = o.params;
        addMissing(single.params, tool->shared, true);
        const Operation* operation = &o;            // `tool` keeps it alive
        single.run = [tool, operation](CommandContext& context, const Args& args) -> CommandResult {
            return runSteps(context, operation->title, {{{}, [&](EditScope& scope) { return operation->run(scope, args); }}}, true);
        };
        registry.add(std::move(single));
    }
}

}  // namespace bitlody::cmd
