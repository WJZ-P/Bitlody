#pragma once
// One-line descriptions of the parts of a song, read from the project after an edit. Answers and errors
// use them, so that the same thing always looks the same: `t5 Bass`, `c14 "Bassline" on t4 Bass, bars 9-16, 52 notes`.
#include "api/Session.h"
#include "api/commands/support/Reading.h"

#include <cstddef>
#include <string>
#include <vector>

namespace bitlody::cmd {

std::string trackName(const Track& track);                                  // "t5 Bass"
std::string trackName(const Project& project, TrackId id);
std::string clipName(const Clip& clip);                                     // `c14 "Bassline"`, "c14"
std::string deviceName(const Device& device);                               // "d7 Filter"

// `chip "Square Bass"`, `Serum (VST3)`, "audio", "group", "no instrument"
std::string soundText(Session& session, const Track& track);
// `t5 Bass | chip "Square Bass" | -8.0 dB | C | muted | in t2 Drums | to t9 Reverb -12.0 dB`
std::string trackText(Session& session, const Project& project, TrackId id);
// `c14 "Bassline" on t4 Bass, bars 9-16, 52 notes, loops 4 bars, linked with c9`
std::string clipText(const Project& project, ClipId id);
std::string clipText(const Project& project, const std::vector<ClipId>& ids);
// `d7 Filter on t5 Bass`, with the parameters in `params` and their values
std::string deviceText(Session& session, const Project& project, DeviceId id, const std::vector<std::string>& params = {});
// The devices of a track in signal order: `d2 chip "Square Bass" > d5 eq (off) > d6 compressor (sc t1)`
std::string chainText(Session& session, const Project& project, const Track& track, bool withInstrument = true);

// `a5 t5 Lead volume: 9:1 -inf dB, 13:1 0.0 dB`. An empty range means all points; at most `most` are listed.
std::string laneText(Session& session, const Project& project, LaneId id, const Span& range = {}, std::size_t most = 12);

std::string tempoText(const Project& project);              // "118 BPM", "120 BPM, from 17 to 140 BPM, from 33 140 BPM"
std::string metersText(const Project& project);             // "4/4", "4/4, from 9 3/4"
std::string sectionsText(const Project& project);           // "m3 intro 1-8, m4 verse 9-24, m7 drop at 25"; empty when there are none
std::string songLengthText(const Project& project);         // "72 bars (2:26)", "empty"

// Notes a clip plays (loops count as often as they are heard).
int heardNotes(const Clip& clip);
std::vector<ClipId> linkedClips(const Project& project, const Clip& clip);  // others that share the notes
// Why nobody hears a track: "is muted", "is not soloed while others are", "has no instrument", "is silent (-inf dB)"; empty = it is heard.
std::string whySilent(Session& session, const Project& project, const Track& track);

}  // namespace bitlody::cmd
