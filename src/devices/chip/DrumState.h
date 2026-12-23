#pragma once
// The JSON state of the drum machine in the form the audio thread reads.
#include "devices/chip/ChipInstruments.h"

#include <array>
#include <cstdint>
#include <string>

namespace bitlody::chip {

struct DrumPad {
    float tune = 0.0f;              // semitones
    float decay = 1.0f;             // factor
    float tone = 0.0f, punch = 0.0f, noise = 0.0f;      // -1..1, 0 = as the kit has it
    float left = 1.0f, right = 1.0f;                    // level and pan
    float velocity = 0.7f;          // sensitivity 0..1
    int choke = 0;
    AudioDataPtr sample;            // null: synthesised
    double start = 0.0, end = 1.0;  // part of the file, 0..1
    bool reverse = false;
};

struct DrumState {
    std::array<DrumPad, kDrumPads> pads;
    std::array<std::int8_t, 128> padOfNote{};           // -1 = silent
};

// Loads samples through the host. Never fails: what cannot be used is reported and left out.
DrumState parseDrumState(const Json& state, const DeviceHost& host);

// Text for DeviceSpec::stateHelp.
std::string drumStateHelp();

}  // namespace bitlody::chip
