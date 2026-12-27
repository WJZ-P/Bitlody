#pragma once
// Finds sounds by what they are for: "warm bass", "8-bit", "贝斯". For library_search, and for the hint when somebody
// asks for a sound that does not exist.
#include "api/Session.h"
#include "api/commands/support/Samples.h"
#include "api/commands/support/Sounds.h"

#include <optional>
#include <string>
#include <vector>

namespace bitlody::cmd {

struct SoundHit {
    int score = 0;
    std::string use;                    // what other commands accept as "sound", "device" or "file": "chip: Square Lead"
    std::string kind;                   // "instrument" "note_effect" "audio_effect" "preset" "plugin" "sample" "instrument_file"
    std::string detail;
    bool instrument = false;
    std::string availability;           // instrument files: what still has to be checked or associated
};

// A word of the request with what it is called here: {"8-bit", "chip"}, {"warm"}.
using SearchWords = std::vector<std::vector<std::string>>;
SearchWords searchWords(const std::string& query);

// Built-in devices, presets, presets of the user and plug-ins, the best first. Without words: all devices.
std::vector<SoundHit> searchSounds(Session& session, PresetStore& presets, const SearchWords& words, std::optional<DeviceKind> kind = {});
// Audio and instrument files; for background threads. Empty kind searches both.
std::vector<SoundHit> searchLibraryFiles(const std::vector<SampleFile>& files, const SearchWords& words, const std::string& kind);

// The built-in device that comes closest to a well-known plug-in ("Vital" -> poly); null when the name says nothing.
const DeviceSpec* similarBuiltin(std::string_view plugin);

}  // namespace bitlody::cmd
