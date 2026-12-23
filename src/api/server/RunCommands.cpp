#include "api/server/Catalog.h"
#include "api/server/CommandSearch.h"
#include "api/server/Commands.h"
#include "api/server/Text.h"

#include <algorithm>
#include <charconv>
#include <memory>
#include <utility>

namespace bitlody::server {

namespace {

constexpr std::size_t kMostWarnings = 5;        // a longer list is not read

// The first sentence of a description.
std::string inShort(const std::string& description) {
    const auto end = description.find(". ");
    return end == std::string::npos ? description : description.substr(0, end + 1);
}

std::string howToCall(const Command& c) { return c.advanced ? "" : " This one is also a tool of its own."; }

CommandResult search(CommandContext& context, const Args& args) {
    const auto& registry = context.session.commands();
    const std::string query = args.text("query");
    const auto found = searchCommands(registry, query);
    if (found.empty()) {
        std::string names;
        for (const auto& c : registry.all()) names += (names.empty() ? "" : ", ") + c->name;
        return answer("Nothing matches \"" + query + "\". All commands: " + names, {{"commands", Json::array()}});
    }
    // The best ones completely, so that no second question is needed before one of them can run.
    static constexpr std::size_t kComplete = 3;
    const std::size_t limit = static_cast<std::size_t>(args.integer("limit"));
    std::string text = "Run these with command_run {\"command\": name, \"params\": {...}}. Best match first.\n\n", more;
    Json commands = Json::array();
    for (std::size_t i = 0; i < std::min(found.size(), limit); ++i) {
        const Command& c = *found[i];
        Json item = {{"name", c.name}, {"title", c.title}, {"titleZh", c.titleZh}, {"kind", toString(c.kind)}, {"tool", !c.advanced}, {"description", c.description}};
        if (i < kComplete) {
            text += describeCommand(c) + howToCall(c) + (c.advanced ? "" : "\n") + "\n";
            item["inputSchema"] = c.inputSchema();
        } else {
            more += "\n" + c.name + ": " + inShort(c.description);
        }
        commands.push_back(std::move(item));
    }
    if (!more.empty()) text += "Less likely (command_describe shows their parameters):" + more;
    return answer(trimmed(text), {{"commands", std::move(commands)}});
}

CommandResult describe(CommandContext& context, const Args& args) {
    const auto& registry = context.session.commands();
    const std::string name = args.text("command");
    const Command* c = registry.find(name);
    if (!c) return makeError("unknown_command", "There is no command \"" + name + "\".", "Did you mean " + joined(registry.similar(name)) + "?");
    return answer(trimmed(describeCommand(*c) + howToCall(*c)), {{"name", c->name}, {"title", c->title}, {"titleZh", c->titleZh}, {"kind", toString(c->kind)}, {"tool", !c->advanced}, {"description", c->description}, {"inputSchema", c->inputSchema()}});
}

CommandResult list(CommandContext& context, const Args&) {
    std::string text;
    Json commands = Json::array();
    for (const auto& c : context.session.commands().all()) {
        text += c->name + " [" + toString(c->kind) + "] " + inShort(c->description) + "\n";
        commands.push_back({{"name", c->name}, {"title", c->title}, {"titleZh", c->titleZh}, {"kind", toString(c->kind)}, {"tool", !c->advanced}, {"palette", c->palette}, {"description", c->description}});
    }
    return answer(trimmed(text), {{"commands", std::move(commands)}});
}

// ------------------------------------------------------------------------------------ several at once
// "$1.track" stands for the member "track" in the answer of the first command, "$2.clips[0]" for the first
// element of a list. Only whole texts are replaced, so a "$" in a name does no harm.
Result<void> resolve(Json& value, const std::vector<Json>& answers) {
    if (value.is_structured()) {
        for (auto& member : value)
            if (auto r = resolve(member, answers); !r) return r;
        return {};
    }
    if (!value.is_string()) return {};
    const std::string text = value.get<std::string>();
    std::size_t number = 0;
    if (text.size() < 4 || text[0] != '$') return {};
    const auto read = std::from_chars(text.data() + 1, text.data() + text.size(), number);
    if (read.ec != std::errc() || (*read.ptr != '.' && *read.ptr != '[')) return {};
    if (number < 1 || number > answers.size()) return makeError("invalid_params", text + " refers to a command that has not run yet.", "Commands are counted from 1, in the order of the list.");

    std::string pointer;                    // "/clips/0"
    for (const char* p = read.ptr; p != text.data() + text.size(); ++p) {
        if (*p == '.' || *p == '[') pointer += '/';
        else if (*p != ']') pointer += *p;
    }
    const Json& from = answers[number - 1];
    const Json* found = nullptr;
    try {
        const Json::json_pointer at(pointer);
        if (from.contains(at)) found = &from.at(at);
    } catch (const Json::exception&) {      // "$1.a[x]"
    }
    if (!found) {
        std::vector<std::string> names;
        if (from.is_object())
            for (auto it = from.begin(); it != from.end(); ++it) names.push_back(it.key());
        return makeError("invalid_params", text + " does not exist.", names.empty() ? "Command " + std::to_string(number) + " answers with nothing to refer to." : "Command " + std::to_string(number) + " answers with " + joined(names) + ".");
    }
    value = Json(*found);
    return {};
}

// Everything or nothing: the first problem undoes what the commands before it did.
CommandResult runList(CommandContext& context, const Json& list, const std::string& label) {
    static constexpr std::size_t kMost = 200;
    if (list.empty() || list.size() > kMost) return makeError("invalid_params", "commands: expected 1 to " + std::to_string(kMost) + " commands.");
    const auto& registry = context.session.commands();
    const auto failed = [&](std::size_t i, const std::string& name, const Error& e) {
        return makeError(e.code, sayingNothingChanged("command " + std::to_string(i + 1) + " (" + name + "): " + e.message), e.hint);
    };
    for (std::size_t i = 0; i < list.size(); ++i) {
        const std::string name = textOf(list[i], "command");
        const Command* c = registry.find(name);
        if (!c) return failed(i, name, makeError("unknown_command", "there is no such command.", "Did you mean " + joined(registry.similar(name)) + "?"));
        if (!c->run || c->kind == CommandKind::file || c->name == "command_run") return failed(i, name, makeError("not_allowed", "this one cannot be part of a list, because it cannot be undone or takes long.", "Run it alone."));
    }

    std::string text;
    std::vector<Json> answers;
    CommandOutput out;
    context.doc.beginGroup({label, context.actor});
    for (std::size_t i = 0; i < list.size(); ++i) {
        const std::string name = textOf(list[i], "command");
        Json params = memberOf(list[i], "params");
        auto r = resolve(params, answers);
        auto result = r ? registry.executeNow(context, name, std::move(params)) : CommandResult(r.error());
        if (!result) {
            context.doc.cancelGroup();
            return failed(i, name, result.error());
        }
        text += std::to_string(i + 1) + ". " + name + ": " + (result->text.empty() ? dump(result->data) : result->text) + "\n";
        for (auto& image : result->images) out.images.push_back(std::move(image));
        for (auto& w : result->warnings)
            if (out.warnings.size() < kMostWarnings) out.warnings.push_back("command " + std::to_string(i + 1) + ": " + w);
        answers.push_back(std::move(result->data));
    }
    context.doc.endGroup();
    text.pop_back();
    out.text = std::move(text);
    out.data = {{"results", std::move(answers)}};
    return out;
}

void run(CommandContext& context, const Args& args, CommandDone done) {
    const std::string name = args.text("command");
    if (args.has("commands") == args.has("command")) {
        done(makeError("invalid_params", "command_run needs either \"command\" with \"params\", or a list of \"commands\". Nothing was changed.", "command_search finds the right command."));
        return;
    }
    if (args.has("commands")) {
        done(runList(context, args["commands"], args.text("label", "Several edits")));
        return;
    }
    if (name == "command_run") {
        done(makeError("invalid_params", "command_run cannot run itself."));
        return;
    }
    context.session.commands().execute(context, name, args["params"], std::move(done));
}

}  // namespace

void addRunCommands(CommandRegistry& registry) {
    const Json params = {{"type", "object"}, {"description", "Its parameters"}};

    Command s;
    s.name = "command_search";
    s.title = "Find command";
    s.titleZh = "查找命令";
    s.description = "Finds commands for everything the other tools do not cover: files, single tracks and clips, plug-ins, recording, view, settings. Describe what you want to do in a few words, e.g. \"split clip\", \"save song as\". Shows the parameters of the best matches; run them with command_run.";
    s.params = {required("query", schema::text("What you want to do")), optional("limit", schema::withDefault(schema::integer("Most results to show", 1, 50), 8))};
    s.run = search;
    registry.add(std::move(s));

    Command r;
    r.name = "command_run";
    r.title = "Run command";
    r.titleZh = "运行命令";
    r.description =
        "Runs any command by name; command_search shows names and parameters. Give `command` and `params`, or a list of `commands` that runs in order as one undo step: when one of them fails nothing is changed. "
        "In a list, \"$1.track\" stands for the value `track` in the answer of the first command.";
    r.kind = CommandKind::edit;
    r.destructive = true;                   // it can run those that are
    r.params = {optional("command", schema::text("Name of one command")), optional("params", params),
                optional("commands", schema::list(schema::object({required("command", schema::text("")), optional("params", {{"type", "object"}})}, ""), "Several commands")),
                optional("label", schema::text("Name of the undo step for a list"))};
    r.runAsync = run;
    registry.add(std::move(r));

    Command d;
    d.name = "command_describe";
    d.title = "Describe command";
    d.titleZh = "命令说明";
    d.description = "Shows what a command does and all its parameters.";
    d.advanced = true;
    d.params = {required("command", schema::text("Name, e.g. \"clip_split\""))};
    d.run = describe;
    registry.add(std::move(d));

    Command l;
    l.name = "command_list";
    l.title = "List commands";
    l.titleZh = "命令列表";
    l.description = "Lists all commands with one sentence each. command_search is quicker when you know what you want.";
    l.advanced = true;
    l.run = list;
    registry.add(std::move(l));
}

}  // namespace bitlody::server
