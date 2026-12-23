#pragma once
// The door through which Claude Code reaches the tools when the assistant runs it: a small MCP server on this
// computer that exists only during a turn. It is not the server for other programs (api/ApiServer.h): what comes in
// here belongs to the conversation in the AI panel, so it runs as the assistant, waits for the answers of the user
// and stops with the turn.
#include "assistant/Chat.h"

#include <memory>
#include <string>

namespace bitlody::assistant {

class ToolEndpoint {
public:
    // `tools` as in ModelRequest. `runTool` is called on the message thread.
    ToolEndpoint(const Json& tools, std::function<void(ToolCall, ToolDone)> runTool);
    ~ToolEndpoint();                        // calls that still wait get no answer
    ToolEndpoint(const ToolEndpoint&) = delete;
    ToolEndpoint& operator=(const ToolEndpoint&) = delete;

    bool isRunning() const noexcept;
    std::string url() const;                // "http://127.0.0.1:50123/mcp"
    const std::string& token() const noexcept;
    // What Claude Code reads with --mcp-config.
    Json configuration() const;
    static constexpr const char* kName = "bitlody";         // tools are called "mcp__bitlody__notes_write"

private:
    struct Shared;
    std::shared_ptr<Shared> shared_;
};

}  // namespace bitlody::assistant
