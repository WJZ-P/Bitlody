#pragma once
// Describes commands: as MCP tools, as text for AIs and terminals, and as a snapshot that server threads
// can read while the registry belongs to the message thread.
#include "api/Command.h"

#include <string>
#include <string_view>
#include <vector>

namespace bitlody::server {

// The parameters as indented text, one per line:
//   track (required): Track id or name. text
//   level: Level in dB. number, -96 to 12, default 0
std::string describeParams(const Json& inputSchema, int indent = 2);
// `track_add [edit] Adds a track.` and its parameters.
std::string describeCommand(const Command& command);
// What a command does to the song in one word: "query" "edit" "control" "file".
const char* toString(CommandKind kind) noexcept;

// {"name", "title", "description", "inputSchema", "annotations"}
Json toolDefinition(const Command& command);

// assets/docs/ai-guide.md. Clients put its beginning into the context of the AI as "instructions".
struct Guide {
    std::string all, beginning;
};
Guide readGuide();

struct CommandInfo {
    std::string name, title, titleZh, description, kind;
    bool tool = false;                      // offered to AIs directly, not only through command_run
    std::string params;                     // describeParams()
    Json schema;
};

struct Catalog {
    explicit Catalog(const CommandRegistry& registry);      // message thread; reading is safe on any thread

    std::vector<CommandInfo> commands;      // in the order of the registry
    Json tools = Json::array();             // for tools/list
    std::string guide, instructions;        // the whole guide, and its beginning

    const CommandInfo* find(std::string_view name) const noexcept;
    std::string text() const;               // all commands with their parameters
};

// A text file from assets/, by its name; empty when it does not exist.
std::string textAsset(std::string_view fileName);

}  // namespace bitlody::server
