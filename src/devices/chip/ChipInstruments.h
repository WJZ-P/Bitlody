#pragma once
// The instruments of this folder. Everything needed to play, edit and automate them is in their
// DeviceSpec; the rest of this header is for editors that draw a special panel for them: the waves
// of the chip synth and the pads of the drum machine.
#include "devices/Device.h"

#include <array>
#include <string>
#include <vector>

namespace bitlody {

DeviceSpec chipSynthSpec();         // "chip"
DeviceSpec fmSynthSpec();           // "fm"
DeviceSpec drumMachineSpec();       // "drums"

// ------------------------------------------------------------------------------------- chip synth
struct ChipWaveInfo {
    const char* id;                 // accepted as the value of "wave" in the device state
    const char* name;
    const char* nameZh;
    const char* steps;              // 32 hexadecimal digits, one level 0..15 per step
};
const std::vector<ChipWaveInfo>& chipWaves();

// The 32 levels (0..15) a chip synth plays with this state: the drawn wave, a named one or the default.
std::array<int, 32> chipWaveSteps(const Json& state);

// ----------------------------------------------------------------------------------- drum machine
inline constexpr int kDrumPads = 16;

enum class DrumGroup { kick, snare, hats, toms, percussion };       // which level knob of the device applies

struct DrumPadInfo {
    const char* id;                 // key below "pads" in the device state, e.g. "closed_hat"
    int note;                       // the General MIDI note that plays the pad unless the state says otherwise
    const char* name;
    const char* nameZh;
    DrumGroup group;
    double pan;                     // default position -1..1
    int choke;                      // default choke group, 0 = none
};
const std::array<DrumPadInfo, kDrumPads>& drumPads();

// The numbers a pad can be given in the device state: the ids are the JSON keys. "pan" and "choke"
// have another default on some pads, see DrumPadInfo.
const std::vector<ParamSpec>& drumPadParams();

// What the pads play with a state: their own settings on top of the defaults.
struct DrumPadSettings {
    int note = 60;
    std::string name;               // given by the user, otherwise empty
    double tune = 0.0, decay = 100.0, tone = 50.0, punch = 50.0, noise = 50.0, level = 0.0, pan = 0.0, velocity = 70.0;     // units as in drumPadParams()
    int choke = 0;
    std::string sample;             // media id ("f4") or file path, empty = the synthesised sound of the kit
    double start = 0.0, end = 100.0;    // percent of the file
    bool reverse = false;
};
std::array<DrumPadSettings, kDrumPads> drumPadSettings(const Json& state);

}  // namespace bitlody
