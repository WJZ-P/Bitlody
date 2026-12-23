#pragma once
// Looks for things that are probably not meant: notes outside of the key, parts that clash, tracks nobody
// hears. The checks state facts with a place and a number and leave the judgement to the caller.
#include "api/Session.h"
#include "api/commands/support/Reading.h"

#include <vector>

namespace bitlody::cmd {

// Notes of a track between two positions, right after they were written.
struct WrittenPart {
    TrackId track;
    Span range;
};
void checkNotes(Session& session, const Project& project, const std::vector<WrittenPart>& parts, Warnings& warnings);

// The song as a whole: silent tracks with content, missing files and plug-ins, tracks without clips. `isOpen`:
// this is the song the engine plays, so that it can be asked about plug-ins.
void checkSong(Session& session, const Project& project, bool isOpen, Warnings& warnings);

}  // namespace bitlody::cmd
