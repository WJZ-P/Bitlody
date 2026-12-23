#include "app/NativeWindow.h"

#import <AppKit/AppKit.h>

namespace bitlody {

void colourTitleBar(juce::ComponentPeer& peer, juce::Colour background, juce::Colour, bool dark) {
    NSView* view = (__bridge NSView*) peer.getNativeHandle();
    NSWindow* window = view.window;
    if (window == nil) return;
    window.titlebarAppearsTransparent = YES;
    window.backgroundColor = [NSColor colorWithSRGBRed:background.getFloatRed() green:background.getFloatGreen() blue:background.getFloatBlue() alpha:1.0];
    window.appearance = [NSAppearance appearanceNamed:dark ? NSAppearanceNameDarkAqua : NSAppearanceNameAqua];
}

void releaseInputMethod(juce::ComponentPeer&) {}

}  // namespace bitlody
