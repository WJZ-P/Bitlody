#pragma once
// Makes a running plug-in usable as a device: buses, MIDI, position, parameters, state, protection of the
// mix. PluginHost::create() uses it for real plug-ins; tests pass a juce::AudioPluginInstance of their own.
#include "host/PluginHost.h"

#include <memory>

namespace bitlody::host {

// Message thread. The result still needs prepare().
std::unique_ptr<PluginProcessor> wrapPlugin(std::unique_ptr<juce::AudioPluginInstance> instance);

}  // namespace bitlody::host
