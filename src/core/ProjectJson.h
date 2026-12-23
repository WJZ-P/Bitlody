#pragma once
// Song files. A song is a folder with "<name>.bitlody" (this JSON) and "Media/" with its audio.
// The JSON is meant to be readable by people, AIs and version control.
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
