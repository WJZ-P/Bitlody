#pragma once
// The JSON state of the chip synth in the form the audio thread reads: drawn wave and macro lists.
#include "devices/Device.h"
#include "devices/chip/ChipOscillator.h"

#include <array>
#include <cstddef>
#include <functional>
#include <string>

namespace bitlody::chip {

// A list of values that is stepped through while a note sounds.
struct Sequence {
    static constexpr int kMaxSteps = 64;
    std::array<float, static_cast<std::size_t>(kMaxSteps)> values{};
    int size = 1;                   // at least 1
    int loop = 0;                   // step to return to after the last one
};

struct ChipState {
    WaveTable wave{};               // -1..1 without its mean
    Sequence arp;                   // semitones
    Sequence duty;                  // pulse widths 0..1
};

// Never fails: what cannot be used is reported and replaced by its default.
ChipState parseChipState(const Json& state, const std::function<void(const std::string&)>& report);

// Text for DeviceSpec::stateHelp.
std::string chipStateHelp();

}  // namespace bitlody::chip
