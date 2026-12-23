#pragma once
// The commands of Bitlody as tools for a language model, and what the user should be asked before one of them runs.
#include "api/Command.h"
#include "assistant/Chat.h"
#include "core/Model.h"

#include <cstdint>
#include <string>
#include <vector>

namespace bitlody::assistant {

// The core tools in the order of the registry, which never changes while the program runs: {"name", "description",
// "input_schema"}. Everything else is reached through command_search and command_run.
Json toolDefinitions(const CommandRegistry& registry);

// The answer of a command the way a model reads it best: the compact text, warnings with "!" in front, pictures.
ToolAnswer toolAnswer(const CommandResult& result, bool edits);

std::string base64(const std::vector<std::uint8_t>& bytes);

// One call can hold several commands (command_run with a list).
struct Step {
    const Command* command = nullptr;       // null: there is no command with this name
    std::string name;
    Json params = Json::object();
};
std::vector<Step> stepsOf(const CommandRegistry& registry, const ToolCall& call);

struct Danger {
    std::string key;                        // the same for the same kind of thing, so that one "yes" can count for more
    Words title;                            // "Delete the track "Bass"?"
    Words detail;                           // what is lost
    bool any() const noexcept { return !title.empty(); }
};
// What a step would do that the user should hear about first: delete tracks with something on them, change the tempo, meter or
// key of a song that has notes already, replace files, throw away unsaved work. Nothing for everything else.
Danger dangerOf(const Step& step, const Project& song, bool unsaved);

// What a step is about to do, for the user: "Edit clips · Bass", "编辑片段 · Bass".
Words describe(const Step& step, const Project& song);

// ---- Commands that delete work of the user or replace a file refuse the first time, with a code that has to come
// back with the second call. Once the user has agreed in the panel, the assistant sends it itself.
// Every track gets an operation of its own, because a code is good for one track.
void separateRemovals(ToolCall& call, const Project& song);
// Puts the codes of a refusal where they belong. False when there is no new one, so that trying again is useless.
bool addConfirmation(ToolCall& call, const Error& refusal);

}  // namespace bitlody::assistant
