#pragma once
// `bitlody-cli mcp`: lets AI clients that start a program and talk to it over its input and output reach
// the running app. One JSON message per line in both directions.
#include "cli/Server.h"

namespace bitlody::cli {

// Runs until the client closes the input. The app is started by the first request that needs it, not
// before: clients start this program only to ask for the list of tools, and often.
int runBridge(const Options& options);

}  // namespace bitlody::cli
