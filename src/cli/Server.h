#pragma once
// Finds the running Bitlody, or starts it.
#include "api/server/Discovery.h"
#include "core/Result.h"

#include <optional>
#include <string>

namespace bitlody::cli {

// What is the same for all commands. The environment sets the defaults:
//   BITLODY_SETTINGS_DIR   the settings folder of the Bitlody to talk to
//   BITLODY_PORT           its port, when several are running
//   BITLODY_APP            the program to start instead of the installed one
//   BITLODY_APP_ARGS       what to start it with, separated by blanks, instead of the usual
struct Options {
    juce::File settingsDir = server::defaultSettingsDir();
    bool ownSettingsDir = false;        // it was named, so the app has to be told
    int port = 0;                       // 0: the usual one, or the oldest that runs
    bool launch = true;
    bool headless = false;
};
Options optionsFromEnvironment();

// Has Bitlody written this file, and does it answer?
bool isAlive(const server::Discovery& d);
std::optional<server::Discovery> findServer(const Options& options);

// Starts the desktop app unless it runs already, and waits until it answers.
Result<server::Discovery> startServer(const Options& options);
// findServer(), then startServer() if that is allowed.
Result<server::Discovery> findOrStart(const Options& options);

// mcp-cache.json: tools, commands and guide as the last Bitlody has written them; null when there was none.
Json readCache(const Options& options);

}  // namespace bitlody::cli
