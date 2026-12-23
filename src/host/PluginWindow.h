#pragma once
// Native windows for the interfaces of plug-ins: a slim title bar, and the plug-in's own editor below it.
// Plug-ins without an editor, or whose editor does not open, get JUCE's list of sliders instead.
//
//     PluginWindows windows(&mainWindow);
//     windows.onKey = [&](const juce::KeyPress& key) { return ...; };     // the space bar etc.
//     windows.show(device.id, processor, options);                        // opens it or brings it to the front
//
// A window closes by itself before its plug-in dies. Everything here belongs to the message thread.
#include "core/Json.h"
#include "core/Signal.h"
#include "core/Types.h"
#include "host/PluginHost.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>

namespace bitlody {

// How the title bar looks. This module does not know the themes, so the app fills it in from its own; the
// defaults are the Slate theme.
struct PluginWindowStyle {
    juce::Colour bar{0xff3b4852}, barInactive{0xff333f48}, line{0xff212a30}, raised{0xff495863};
    juce::Colour text{0xffe6edf1}, textDim{0xffafbdc6}, accent{0xffffb36b}, danger{0xfff08080};
    juce::Colour panel{0xff333f48}, inset{0xff2a343c};      // for the list of sliders
    juce::Font font{juce::FontOptions(13.0f)};
    float radius = 4.0f;                                    // of buttons and fields
    bool chinese = false;
    std::function<std::string(const std::string&)> shown;   // last change to a text before it is drawn; may be empty
    juce::String say(const char* english, const char* zh) const;
    bool reducedMotion = false;                             // no animations
};

struct PluginWindowOptions {
    std::string title;                          // name of the plug-in
    std::string subtitle;                       // e.g. of its track
    juce::Colour colour;                        // of the track, shown as a dot. Transparent = none
    PluginWindowStyle style;
    // Where and how it opens. PluginWindows prefers what it remembers of the device.
    std::optional<juce::Point<int>> position;   // of the top left corner on the desktop
    bool pinned = true;                         // stays above the main window
    bool ownEditor = true;                      // false: the list of sliders
};

class PluginWindow final : public juce::DocumentWindow {
public:
    // Invisible until open(). mainWindow may be null; then there is nothing to be pinned to.
    PluginWindow(PluginProcessor& plugin, PluginWindowOptions options, juce::Component* mainWindow);
    ~PluginWindow() override;

    // Puts it on the screen, or to the front. `focus`: it also gets the keyboard.
    void open(bool focus = true);
    bool shows(const PluginProcessor& plugin) const noexcept { return plugin_ == &plugin && !closing_; }

    // Called when the user has closed the window or the plug-in is about to die. It is hidden by then; delete it now.
    std::function<void()> onClosed;
    // Keys that nobody in the window has used, such as the space bar. Return true when they were for you.
    // Only presses are reported; juce::KeyPress::isKeyCurrentlyDown() tells when a key is up again. (On Windows a
    // plug-in that has the keyboard must pass on what it does not use. Those made with JUCE or iPlug do, a few keep all.)
    std::function<bool(const juce::KeyPress&)> onKey;
    // For touches that need the operating system, such as releasing the input method. Called for every native
    // window that is made for this one: at first, and when it is pinned or let go.
    std::function<void(juce::ComponentPeer&)> onNewPeer;

    void setTitle(const std::string& title, const std::string& subtitle);
    void setStyle(const PluginWindowStyle& style);
    void setPinned(bool pinned);
    bool isPinned() const noexcept { return options_.pinned; }
    // Switches between the plug-in's own editor and the list of sliders.
    void showOwnEditor(bool own);
    bool showsOwnEditor() const noexcept { return options_.ownEditor; }

    // ---- juce::DocumentWindow
    void closeButtonPressed() override;
    void paint(juce::Graphics& g) override;
    void resized() override;
    juce::BorderSize<int> getContentComponentBorder() const override;
    void childBoundsChanged(juce::Component* child) override;
    void parentHierarchyChanged() override;
    void activeWindowStatusChanged() override;
    bool keyPressed(const juce::KeyPress& key) override;
    WindowControlKind findControlAtPoint(juce::Point<float> point) const override;
    // Plug-ins have a size of their own; the scale of the app's interface does not apply to them.
    float getDesktopScaleFactor() const override { return 1.0f; }

private:
    class TitleButton;
    class Limits;
    class Keys;
    class Look;

    void createEditor();
    void removeEditor();
    void place();
    bool handleKey(const juce::KeyPress& key);
    juce::String hint() const;

    PluginProcessor* plugin_;           // null once it has died
    PluginWindowOptions options_;
    juce::Component::SafePointer<juce::Component> mainWindow_;
    bool hasOwnEditor_ = true;          // until it turns out that there is none
    bool closing_ = false;
    std::uint32_t knownPeer_ = 0;
    std::unique_ptr<Look> look_;
    std::unique_ptr<Limits> limits_;
    std::unique_ptr<Keys> keys_;
    std::unique_ptr<TitleButton> close_, pin_, sliders_;
    Connection pluginDies_;
};

// All plug-in windows of the app, at most one per device. Remembers where each of them was.
class PluginWindows {
public:
    explicit PluginWindows(juce::Component* mainWindow = nullptr) : mainWindow_(mainWindow) {}

    // Opens the window of a device, or brings it to the front. When the device has another plug-in than
    // before, the window is made anew in the same place.
    void show(DeviceId device, PluginProcessor& plugin, PluginWindowOptions options, bool focus = true);
    void close(DeviceId device);
    void closeAll();
    PluginWindow* find(DeviceId device) const;          // null when it is closed
    void setStyle(const PluginWindowStyle& style);      // of all open windows
    Signal<DeviceId> changed;                           // a window was opened or closed

    // See PluginWindow. Set them before the first show().
    std::function<bool(const juce::KeyPress&)> onKey;
    std::function<void(juce::ComponentPeer&)> onNewPeer;

    // Places of the windows by device, to be kept with the song: {"d12": {"x": 80, "y": 60, "pinned": true, "own": true}}.
    // setLayout() is for windows that are opened from then on.
    Json layout() const;
    void setLayout(const Json& layout);

private:
    struct Place { juce::Point<int> position; bool pinned = true, ownEditor = true; };
    static Place placeOf(const PluginWindow& window) { return {window.getPosition(), window.isPinned(), window.showsOwnEditor()}; }

    juce::Component::SafePointer<juce::Component> mainWindow_;
    std::map<DeviceId, Place> places_;          // where they were last; open windows know it better
    std::map<DeviceId, std::unique_ptr<PluginWindow>> windows_;
};

}  // namespace bitlody
