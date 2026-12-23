#pragma once
// Commands: the one way to do things in Bitlody. Buttons, menus, shortcuts, the command palette,
// scripts and AIs all run the same commands, so whatever a person can do, an AI can do too.
//
// A command declares its parameters as data. The registry validates calls against that, and the
// same declaration produces the MCP tool list, the command line help and the documentation.
#include "core/Document.h"
#include "core/Json.h"
#include "core/Result.h"

#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace bitlody {

class Session;

// ------------------------------------------------------------------------------------- parameters
struct CommandParam {
    std::string name;
    Json schema;                 // JSON Schema subset, build it with the helpers in namespace schema
    bool required = false;
};

namespace schema {
Json text(std::string description);
Json number(std::string description);
Json number(std::string description, double min, double max);
Json integer(std::string description);
Json integer(std::string description, int min, int max);
Json boolean(std::string description);
Json oneOf(std::vector<std::string> values, std::string description);       // string enum
Json list(Json item, std::string description);
Json object(std::vector<CommandParam> fields, std::string description);     // no other fields allowed
Json map(Json value, std::string description);                              // free keys, values of one type
Json any(std::vector<Json> alternatives, std::string description);          // anyOf
Json raw(std::string description);                                          // any JSON
// Ids are strings such as "t3"; the prefix is checked during validation.
Json track(std::string description = "Track id, e.g. \"t3\"");
Json clip(std::string description = "Clip id, e.g. \"c12\"");
Json device(std::string description = "Device id, e.g. \"d7\"");
Json beats(std::string description);                                        // position or length in beats (quarter notes), >= 0
Json withDefault(Json schema, Json value);
}  // namespace schema

inline CommandParam required(std::string name, Json s) { return {std::move(name), std::move(s), true}; }
inline CommandParam optional(std::string name, Json s) { return {std::move(name), std::move(s), false}; }

// Validated arguments. Accessors assume the declared type; missing optional values give the fallback.
class Args {
public:
    explicit Args(Json values) : v_(std::move(values)) {}
    bool has(const char* name) const { const auto it = v_.find(name); return it != v_.end() && !it->is_null(); }
    const Json& operator[](const char* name) const;                         // null Json when missing
    // Parameters that may be of any type give their JSON when they are no string: 7 is "7".
    std::string text(const char* name, std::string fallback = {}) const {
        if (!has(name)) return fallback;
        const Json& v = v_.at(name);
        return v.is_string() ? v.get<std::string>() : v.dump();
    }
    double number(const char* name, double fallback = 0.0) const { return has(name) ? v_.at(name).get<double>() : fallback; }
    int integer(const char* name, int fallback = 0) const { return has(name) ? static_cast<int>(v_.at(name).get<double>()) : fallback; }
    bool boolean(const char* name, bool fallback = false) const { return has(name) ? v_.at(name).get<bool>() : fallback; }
    Tick beats(const char* name, Tick fallback = 0) const { return has(name) ? beatsToTicks(v_.at(name).get<double>()) : fallback; }
    template <class AnyId>
    AnyId id(const char* name) const { return has(name) ? AnyId::parse(v_.at(name).get<std::string>()).value_or(AnyId{}) : AnyId{}; }
    template <class AnyId>
    std::vector<AnyId> ids(const char* name) const {
        std::vector<AnyId> out;
        if (has(name))
            for (const auto& e : v_.at(name))
                if (const auto parsed = AnyId::parse(e.get<std::string>())) out.push_back(*parsed);
        return out;
    }
    const Json& all() const noexcept { return v_; }

private:
    Json v_;
};

// ---------------------------------------------------------------------------------------- results
struct CommandImage {
    std::string mimeType = "image/png";
    std::vector<std::uint8_t> bytes;
    std::string caption;
};

struct CommandOutput {
    Json data = Json::object();             // machine-readable result
    std::string text;                       // optional compact text for AIs (tables, note listings); replaces `data` in MCP answers when set
    std::vector<CommandImage> images;
    std::vector<std::string> warnings;      // things that worked but deserve attention

    CommandOutput() = default;
    CommandOutput(Json d) : data(std::move(d)) {}
};

using CommandResult = Result<CommandOutput>;

// return success({{"track", id.str()}});
inline CommandResult success(Json data = Json::object()) { return CommandOutput(std::move(data)); }
using CommandDone = std::function<void(CommandResult)>;

// ---------------------------------------------------------------------------------------- context
// Who calls, and on which song. `doc` is the open song, or a private branch while an AI prepares a
// proposal; commands must use it instead of session.document() for everything that is part of the song.
struct CommandContext {
    Session& session;
    Document& doc;
    Actor actor;

    const Project& project() const { return doc.project(); }
    bool isProposal() const noexcept;
};

enum class CommandKind {
    query,      // reads only
    edit,       // changes the song; one call is one undo step
    control,    // transport, selection, view, settings
    file        // reads or writes files, starts long jobs
};

struct Command {
    std::string name;                       // snake_case, "<object>_<verb>", e.g. "track_add"; at most 48 characters
    std::string title, titleZh;             // shown in menus, the palette and the history: "Add track" / "添加轨道"
    std::string description;                // for AIs and the docs: what it does, when to use it, units, pitfalls. English
    CommandKind kind = CommandKind::query;
    std::vector<CommandParam> params;
    bool destructive = false;               // deletes user content that undo cannot bring back (files, unsaved song)
    bool advanced = false;                  // left out of the MCP tool list; reachable through "command_run"
    bool palette = false;                   // offered in the command palette (only when it works without parameters)

    // Exactly one of these. Both run on the message thread; runAsync calls `done` later, also there.
    std::function<CommandResult(CommandContext&, const Args&)> run;
    std::function<void(CommandContext&, const Args&, CommandDone)> runAsync;

    Json inputSchema() const;               // JSON Schema object for the parameters
};

// --------------------------------------------------------------------------------------- registry
class CommandRegistry {
public:
    void add(Command command);              // asserts on duplicates and malformed declarations
    const Command* find(std::string_view name) const;
    const std::vector<std::unique_ptr<Command>>& all() const noexcept { return commands_; }
    // Up to `count` existing names similar to a wrong one, for error messages.
    std::vector<std::string> similar(std::string_view name, int count = 3) const;

    // Validates and runs. Edit commands are wrapped in an undo group labelled with the title, rolled back
    // on error. Unknown names, wrong parameters and exceptions become Errors with a helpful hint.
    void execute(CommandContext& context, const std::string& name, Json params, CommandDone done) const;
    // For synchronous commands (async ones return an error). Used by the UI.
    CommandResult executeNow(CommandContext& context, const std::string& name, Json params = Json::object()) const;

private:
    Result<Args> prepare(const Command& command, Json params) const;
    std::vector<std::unique_ptr<Command>> commands_;
    std::unordered_map<std::string, const Command*> byName_;
};

// Checks `value` against a schema made with the helpers above, filling in defaults. `path` is used in
// messages ("notes[3].pitch"). Accepts numeric strings for numbers, because AIs send them now and then.
Result<void> validateJson(Json& value, const Json& schema, const std::string& path);

}  // namespace bitlody
