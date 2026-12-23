#pragma once
// The song as JSON. It is meant to be readable by people, AIs and version control. In a song file it is
// "song.json", next to the audio; see api/SongFile.h.
#include "core/Model.h"
#include "core/Result.h"

namespace bitlody {

inline constexpr int kSongFileVersion = 1;

Json projectToJson(const Project& project);
Result<Project> projectFromJson(const Json& json);

// Parts, also used by the clipboard, presets and the API.
Json deviceToJson(const Device& device);
Result<Device> deviceFromJson(const Json& json);
Json trackToJson(const Track& track);
Json clipToJson(const Clip& clip, bool withNotes = true);

}  // namespace bitlody
