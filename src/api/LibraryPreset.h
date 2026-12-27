#pragma once
// Saved sounds and the exact Kontakt file-to-rack association used by the browser,
// library_search, preset_save and instrument_load.
#include "core/Model.h"
#include "core/Result.h"

#include <juce_core/juce_core.h>

#include <string>
#include <vector>

namespace bitlody {

struct LibraryPreset {
    std::string name, category;
    Device device;
    juce::File instrumentFile;                   // explicit link, never part of a song device
};

std::vector<LibraryPreset> readLibraryPresets(const juce::File& folder);
Result<const LibraryPreset*> linkedInstrumentPreset(const std::vector<LibraryPreset>& presets, const PluginRef& plugin, const juce::File& file);

}  // namespace bitlody
