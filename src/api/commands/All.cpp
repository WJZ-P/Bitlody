// Registers every command that reads or changes the song, or plays, renders and imports audio.
#include "api/Session.h"
#include "api/commands/Commands.h"

#include <memory>

namespace bitlody {

void registerSongCommands(CommandRegistry& registry) {
    const auto memory = std::make_shared<cmd::Memory>();
    cmd::addOverviewCommands(registry, memory);
    cmd::addNoteCommands(registry, memory);
    cmd::addNoteEditCommands(registry, memory);
    cmd::addGenerateCommands(registry, memory);
    cmd::addTrackCommands(registry, memory);
    cmd::addClipCommands(registry, memory);
    cmd::addDeviceCommands(registry, memory);
    cmd::addAutomationCommands(registry, memory);
    cmd::addSongCommands(registry, memory);
    cmd::addTransportCommands(registry, memory);
    cmd::addLibraryCommands(registry, memory);
    cmd::addSystemCommands(registry, memory);
    cmd::addMidiMapCommands(registry, memory);
    cmd::addLookCommands(registry, memory);
    cmd::addAnalyzeCommands(registry, memory);
    cmd::addExportCommands(registry, memory);
    cmd::addMediaCommands(registry, memory);
    cmd::addFreezeCommands(registry, memory);
    cmd::addClipboardCommands(registry, memory);
}

}  // namespace bitlody
