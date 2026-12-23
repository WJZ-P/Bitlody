#pragma once
// General MIDI sounds and the instruments of Bitlody: which one plays an imported part, and which sound another
// program should take for a track that is exported.
#include "api/commands/support/Sounds.h"
#include "core/MidiFile.h"

namespace bitlody::cmd {

// The preset that comes closest to the sound of a part, by its name ("Electric Piano") or else by its family (bass,
// strings...). Drums get the drum machine.
Device instrumentFor(const MidiPart& part);
// Fills in `program`, `drums` and the bend range for the instrument of a track.
void describeSound(Session& session, const Track& track, MidiPart& part);

}  // namespace bitlody::cmd
