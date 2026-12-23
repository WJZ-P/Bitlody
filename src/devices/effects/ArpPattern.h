#pragma once
// The step pattern of the "arp" effect, as it is stored in the device state under "steps". Shared by the
// processor and by the step editor of the panel.
//
//     {"steps": [1, 0, 0.6, {"vel": 0.8, "pitch": 12, "length": 2}]}
//
// A number is the velocity of the step (0 = rest), an object can also transpose it by semitones and
// stretch the gate. The pattern has up to 64 steps and repeats. Without "steps" every step sounds.
#include "core/Json.h"

#include <array>
#include <functional>
#include <string>

namespace bitlody {

struct ArpStep {
    float velocity = 1.0f;      // factor for the velocity, 0 = rest
    int pitch = 0;              // semitones, -48..48
    float length = 1.0f;        // factor for the gate, 0.05..16
};

struct ArpPattern {
    static constexpr int kMaxSteps = 64;
    std::array<ArpStep, kMaxSteps> steps{};
    int count = 1;              // never 0
};

// Values out of range are limited. Anything that makes no sense is left out and explained to report, which may be null.
ArpPattern parseArpPattern(const Json& state, const std::function<void(const std::string&)>& report = nullptr);
Json arpPatternToJson(const ArpPattern& pattern);   // the array for "steps"

}  // namespace bitlody
