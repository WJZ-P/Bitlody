#pragma once
// Small touches that need the operating system.
#include <juce_gui_basics/juce_gui_basics.h>

namespace bitlody {

// A title bar in the colour of the theme.
void colourTitleBar(juce::ComponentPeer& peer, juce::Colour background, juce::Colour text, bool dark);

// Windows: takes the input method away from the window until a text field asks for it. Otherwise a
// Chinese or Japanese IME swallows single-letter shortcuts such as R, S and M. Call it for every new peer.
void releaseInputMethod(juce::ComponentPeer& peer);

}  // namespace bitlody
