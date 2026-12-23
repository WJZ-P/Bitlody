#pragma once
// Edit tools take a list of operations: {"ops": [{"op": "add", "name": "Bass"}, {"op": "set", ...}]}.
// Each operation is declared once and appears twice: inside its tool, for AIs that change many things in
// one call, and as a command of its own ("track_add") for buttons, menus, the palette and scripts.
//
// All operations of a call work on one private copy of the song. When one of them fails nothing is
// changed, and the error lists the problems of all operations at once. The answer is built from the song
// as it is after the edit, never from the request.
#include "api/Command.h"
#include "api/Session.h"
#include "api/commands/support/Find.h"
#include "api/commands/support/Reading.h"

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::cmd {

// What an operation works with.
struct EditScope {
    CommandContext& context;
    Project& song;                      // the private copy
    Warnings& warnings;
    bool useSelection = false;          // a missing target means what the user has selected (single commands only)

    Session& session() const noexcept { return context.session; }
    BarTime time() const { return BarTime(song); }

    // Targets named by a parameter, or the selection. Errors say what could be given.
    Result<TrackId> track(const Args& args, const char* name = "track") const;
    Result<std::vector<TrackId>> tracks(const Args& args, const char* name = "track") const;
    Result<ClipId> clip(const Args& args, const char* name = "clip") const;
    Result<std::vector<ClipId>> clips(const Args& args, const char* name = "clip") const;
    Result<DeviceId> device(const Args& args, const char* name = "device") const;
    // A position from a parameter; missing: the playhead for single commands, otherwise an error.
    Result<Tick> position(const Args& args, const char* name) const;
};

// What an operation did.
struct Outcome {
    Json data = Json::object();                             // ids for programs: {"track": "t5"}
    std::function<std::string(const Project&)> text;        // one line about the state after the edit
    std::function<void(EditorState&)> select;               // for people: what should be selected afterwards
};

struct Operation {
    std::string op;                     // name inside the tool; empty = only a command
    std::string command;                // name of the command; empty = only inside the tool
    std::string title, titleZh;
    std::string description;            // of the command
    std::vector<CommandParam> params;
    bool palette = false;               // works without parameters, using the selection
    std::function<Result<Outcome>(EditScope&, const Args&)> run;
};

struct Tool {
    std::string name, title, titleZh;
    std::string description;            // the list of operations with their parameters is appended
    std::vector<CommandParam> shared;   // given once next to "ops" and valid for every operation
    std::vector<Operation> operations;
    // Taken when "op" is missing, unless another operation is the only one that knows a given field. Empty: "op" must be there.
    std::string usualOp;
};

// Registers the tool (not advanced) and one advanced command per operation.
void addTool(CommandRegistry& registry, Tool tool);

// Runs one edit and builds the answer; for edit commands that are no operation of a tool.
CommandResult runEdit(CommandContext& context, const std::string& title, const std::function<Result<Outcome>(EditScope&)>& fn);
// The same for what is saved with the song but left alone by undo: the loop range, arming, inputs, folding.
// For commands of the kind "control".
CommandResult runSessionEdit(CommandContext& context, const std::string& title, const std::function<Result<Outcome>(EditScope&)>& fn);

// ---------------------------------------------------------------------------------------- answers
// "ok rev 413 | <line>" for one line, otherwise "ok rev 413" and the lines below.
std::string okText(const CommandContext& context, const std::vector<std::string>& lines);
// The answer of a command that is no edit: data for programs, text for AIs and people.
CommandOutput answer(Json data, std::string text, Warnings* warnings = nullptr);
// Adds to an error that the song is as it was. Every error of an edit command goes through this.
Error nothingChanged(Error error);
// Puts the problems of several parts of a request into one error.
struct Problem {
    std::string where;                  // "ops[1] set"
    Error error;
};
Error combined(const std::vector<Problem>& problems);

// ----------------------------------------------------------------------------- parameter shorthands
// Values that are read by Reading.h are declared without a type: that costs an AI the fewest tokens, and
// numbers and texts are both welcome.
CommandParam untyped(std::string name, std::string description, bool required = false);

}  // namespace bitlody::cmd
