#include "app/NativeWindow.h"

#if JUCE_WINDOWS
#include <windows.h>

#include <dwmapi.h>
#include <imm.h>

namespace bitlody {

void colourTitleBar(juce::ComponentPeer& peer, juce::Colour background, juce::Colour text, bool dark) {
    const auto hwnd = static_cast<HWND>(peer.getNativeHandle());
    const auto set = [hwnd](DWORD attribute, DWORD value) { DwmSetWindowAttribute(hwnd, attribute, &value, sizeof(value)); };
    // By number, because older SDKs do not know the names. Windows 10 ignores 35 and 36.
    set(20, dark ? 1u : 0u);                                                            // DWMWA_USE_IMMERSIVE_DARK_MODE
    set(35, RGB(background.getRed(), background.getGreen(), background.getBlue()));     // DWMWA_CAPTION_COLOR
    set(36, RGB(text.getRed(), text.getGreen(), text.getBlue()));                       // DWMWA_TEXT_COLOR
}

void releaseInputMethod(juce::ComponentPeer& peer) { ImmAssociateContext(static_cast<HWND>(peer.getNativeHandle()), nullptr); }

}  // namespace bitlody
#elif !JUCE_MAC
namespace bitlody {
void colourTitleBar(juce::ComponentPeer&, juce::Colour, juce::Colour, bool) {}
void releaseInputMethod(juce::ComponentPeer&) {}
}  // namespace bitlody
#endif
