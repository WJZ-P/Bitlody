#include <juce_gui_basics/juce_gui_basics.h>

#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>

namespace bitlody::host {

// Windows 11 rounds the corners of all windows, macOS only those with a system title bar. The layer also
// clips the view of the plug-in, which knows nothing of round corners.
void roundWindowCorners(juce::ComponentPeer& peer, float radius) {
    NSView* const view = (__bridge NSView*) peer.getNativeHandle();
    view.wantsLayer = YES;
    view.layer.cornerRadius = radius;
    view.layer.masksToBounds = YES;
    view.window.opaque = NO;
    view.window.backgroundColor = NSColor.clearColor;
    [view.window invalidateShadow];
}

}  // namespace bitlody::host
