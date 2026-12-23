#pragma once
// Names for the General MIDI drum map, shared by the note notation and the pattern generators.
//
//     music::findDrum("kick")->pitch;     // 36, also "bd", "Bass drum", "底鼓"
//     music::findDrum(46)->id;            // "ohat"
#include <string_view>
#include <vector>

namespace bitlody::music {

struct DrumSound {
    int pitch;                  // General MIDI note number
    const char* id;             // written in the notation: "kick", "ohat"
    const char* name;
    const char* nameZh;
    const char* aliases;        // other spellings, separated by spaces
};

const std::vector<DrumSound>& drumSounds();                    // ordered as on a drum sheet: kick, snare, hats, toms, cymbals, percussion
const DrumSound* findDrum(int pitch) noexcept;                 // nullptr outside 35..81
const DrumSound* findDrum(std::string_view name) noexcept;     // id, name or alias; upper case, spaces, "-" and "_" make no difference

// Pitches the generators and tests refer to by name.
namespace drum {
inline constexpr int kick = 36, rim = 37, snare = 38, clap = 39, hat = 42, tom3 = 43, pedalHat = 44, openHat = 46, tom2 = 47, crash = 49, tom1 = 50, china = 52,
                     ride = 51, tambourine = 54, cowbell = 56, conga = 63, shaker = 70;
}

}  // namespace bitlody::music
