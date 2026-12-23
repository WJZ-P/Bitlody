#pragma once
// Contents of SoundFont 2 files (.sf2), for the browser, the program list of the "soundfont" device and the API.
#include "core/Result.h"

#include <string>
#include <vector>

namespace bitlody {

struct SoundFontPreset {
    int bank = 0;               // 128 = drum kits
    int program = 0;            // 0..127, General MIDI order: 0 = piano
    std::string name;
};

// Sorted by bank and program. Reads only the table of contents, so it is quick for files of any size.
// Any thread except the audio thread. Errors: "not_found", "invalid_file".
Result<std::vector<SoundFontPreset>> listSoundFontPresets(const std::string& path);

}  // namespace bitlody
