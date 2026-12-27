#pragma once
// Registration of the offline preview, local model and explicit write commands.
#include "api/commands/Commands.h"

namespace bitlody::cmd {
void addTranscriptionCommands(CommandRegistry&, const MemoryPtr&);
}
