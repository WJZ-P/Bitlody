#pragma once
// Finds commands from what somebody wants to do, in English or Chinese: "add a send", "撤销", "export stems".
#include "api/Command.h"

#include <string>
#include <vector>

namespace bitlody::server {

// Best match first; empty when nothing fits.
std::vector<const Command*> searchCommands(const CommandRegistry& registry, const std::string& query);

}  // namespace bitlody::server
