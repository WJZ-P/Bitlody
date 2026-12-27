#pragma once
// Import an instrument's .vstpreset in a disposable host. Only the plug-in state returns to the song.
#include "core/Model.h"
#include "core/Result.h"

#include <juce_core/juce_core.h>

#include <string>

namespace bitlody::host {

bool isKontakt(const PluginRef& plugin);

// Background thread. The reference must come from the local plug-in catalog, never the song file.
Result<std::string> loadVst3Preset(const PluginRef& plugin, const juce::File& file,
                                   const juce::File& program, const juce::File& settings);

// Private helper process, like --scan-plugin. No song or audio device is opened.
void runInstrumentImport(const juce::StringArray& args);

}  // namespace bitlody::host
