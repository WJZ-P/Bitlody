#pragma once
// Walking through folders of the user: sample libraries, plug-in folders.
#include <juce_core/juce_core.h>

#include <functional>

namespace bitlody::host {

// True for a link to a folder that contains it: everything in there would be found once more on every level.
bool leadsInCircles(const juce::File& folder);

// Every visible file in a folder and in those inside it whose name fits ("*.wav;*.flac"), until visit() returns false.
void forEachFile(const juce::File& folder, const juce::String& patterns, const std::function<bool(const juce::File&)>& visit);

}  // namespace bitlody::host
