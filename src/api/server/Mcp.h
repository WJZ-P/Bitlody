#pragma once
// The Model Context Protocol on POST /mcp. Both generations are in use and both are understood, decided
// request by request:
//   modern (2026-07-28)      no session; every request says who asks and which version it speaks
//   legacy (2025-03-26 ...)  begins with "initialize"
// Nothing is remembered that a client depends on, so clients keep working when Bitlody restarts.
#include "api/server/Core.h"

#include <string>

namespace bitlody::server {

HttpAnswer answerMcp(const CorePtr& core, const HttpRequest& request);

// Lists that do not need a running app, for bitlody-cli: it answers with them while Bitlody is closed.
Json offlineCache(const Catalog& catalog);

// Who sends a request, from what the protocol, bitlody-cli and HTTP tell about it.
Caller callerOf(const HttpRequest& request, const Json& params);

// A command result as an MCP tool result. `edits`: say in errors that the song is as it was.
Json toolResult(const CommandResult& result, bool edits);

}  // namespace bitlody::server
