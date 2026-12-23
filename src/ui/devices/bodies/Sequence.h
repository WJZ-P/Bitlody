#pragma once
// A list of numbers in the state of a device, as columns to draw, with a field for how many there are. Used by
// the arpeggio and the pulse widths of the chip synth.
#include "ui/devices/Section.h"
#include "ui/devices/bodies/StepBars.h"
#include "ui/Overlay.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace bitlody::ui {

struct SequenceSpec {
    const char* key;                        // of the list in the state
    const char* loopKey;                    // of the step it goes back to
    std::vector<float> standard;            // the list when the state has none
    StepBars::Range range;
    int most = 64;
    Caption name;                           // for undo and menus
    std::function<std::string(int step, float value)> text;
    float fresh = 0.0f;                     // value of a new step
};

std::vector<float> readList(const Json& state, const char* key, const std::vector<float>& standard, int most);
double numberIn(const Json& state, const char* key, double fallback);
Json listToJson(const std::vector<float>& values);          // whole numbers as such, others with three digits

// "8 steps": how many there are, to drag or to type.
std::unique_ptr<View> createStepCount(DeviceLink& link, int most, std::function<int()> count, std::function<void(int)> resize);

// Puts the columns into a section as its picture and the number of steps beside the title.
StepBars& addSequence(DeviceLink& link, Section& section, SequenceSpec spec, Section::PictureSize size);

// Menu items that change all steps at once: up and down, reverse, mix up, all the same...
std::vector<MenuItem> sequenceMenu(UiContext& ui, StepBars& bars, StepBars::Range range, float standard);

}  // namespace bitlody::ui
