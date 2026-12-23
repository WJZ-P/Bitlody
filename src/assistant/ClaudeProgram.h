#pragma once
// Finds the Claude Code program of the user and knows how to start it the way a terminal would.
#include "assistant/ChildProgram.h"

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::assistant {

struct ClaudeProgram {
    std::string path;                       // full path of the program; empty when there is none
    std::string shell;                      // not empty: "claude" is a function or an alias of this shell, so start it through that
    std::string searchPath;                 // PATH as in a terminal. Programs started from the dock or a menu get a shorter one
    std::string version;                    // "2.1.308"

    bool found() const noexcept { return !path.empty() || !shell.empty(); }
    // `input`: a file with what it reads as its standard input.
    ProgramStart start(std::vector<std::string> arguments, const std::string& input) const;
};

// Takes up to a few seconds, because it asks the shell of the user: for background threads. Gives up when `stopped` says so.
ClaudeProgram findClaude(const std::function<bool()>& stopped);

// The parts of it, public for the tests.
std::vector<std::string> usualPlaces(const std::string& home);
ClaudeProgram askShell(const std::string& shell, const std::vector<std::pair<std::string, std::string>>& environment, const std::function<bool()>& stopped);

}  // namespace bitlody::assistant
