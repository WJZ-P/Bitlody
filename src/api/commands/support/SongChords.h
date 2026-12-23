#pragma once
// The harmony of the song as it is heard: what all pitched tracks play together. A single part says little about it,
// a bass line in A minor is no "Am/G".
#include "api/Session.h"
#include "api/commands/support/Reading.h"
#include "music/Harmony.h"

#include <string>

namespace bitlody::cmd {

// The chords of a range that begins at a bar line and has one meter. Drum kits and muted tracks do not count, nor
// does the track `without`.
music::Progression chordsOfSong(Session& session, const Project& song, const Span& range, const Meter& meter, TrackId without = {});
bool hasChords(const music::Progression& progression) noexcept;

// One cell per bar: "Am | F G | ?", or with a repeat "Am | F (4 times)". Empty when fewer than half of the bars with
// notes have a clear chord.
std::string chordsText(Session& session, const Project& song, const Span& bars);

}  // namespace bitlody::cmd
