#pragma once
// The panels of the main window. Each lives in its own folder under src/ui/ and is created here.
//
// What the window does for a panel: it remembers which one was used last. That panel gets the keys nobody else wanted,
// and is asked for actions (ShortcutTarget in overlay/Shortcuts.h), also when the click was on a menu in the top bar.
#include "core/Types.h"
#include "ui/View.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace bitlody::ui {

std::unique_ptr<View> createTopBar(UiContext&);          // menus, transport, displays          (topbar/)
std::unique_ptr<View> createBrowser(UiContext&);         // instruments, samples, plug-ins      (browser/)
std::unique_ptr<View> createArrangement(UiContext&);     // timeline with track headers         (arrange/)
std::unique_ptr<View> createPianoRoll(UiContext&);       //                                     (pianoroll/)
std::unique_ptr<View> createStepGrid(UiContext&);        //                                     (stepgrid/)
std::unique_ptr<View> createMixer(UiContext&);           //                                     (mixer/)
std::unique_ptr<View> createDeviceChain(UiContext&);     // instruments and effects of a track  (devices/)
std::unique_ptr<View> createAudioEditor(UiContext&);     // audio clip editor                   (audioclip/)
std::unique_ptr<View> createAiPanel(UiContext&);         // chat, activity, proposals           (ai/)
std::unique_ptr<View> createStatusBar(UiContext&);       //                                     (statusbar/)
std::unique_ptr<View> createGallery(UiContext&);         // every widget in every state         (gallery/)
// The content of the settings dialog, opened at a page of UiContext::Window::onSettings; "" is the last one.
std::unique_ptr<View> createSettings(UiContext&, const std::string& page = {});
// The content of the dialog that greets a new user.
std::unique_ptr<View> createWelcome(UiContext&);

// Creates any of them by name ("top_bar", "arrangement", "piano_roll"...), or the whole window ("main").
std::unique_ptr<View> createPanel(const std::string& name, UiContext&);
const std::vector<std::string>& panelNames();

// ---- Optional: what a panel can do for the window. The window asks with dynamic_cast.

// Panels that show objects of the song. Used to point the user to something ("show me") and to place the cursor of an
// AI. Ids may be empty; the most precise one counts: device, clip, track.
class Locator {
public:
    virtual ~Locator() = default;
    // Where the object is, in the coordinates of this view, or nothing when it is not on show. With `scrollThere` the
    // panel first brings it into view; the answer is the place where it is going to be.
    virtual std::optional<RectF> locate(TrackId track, ClipId clip, DeviceId device, bool scrollThere) = 0;
};

// Panels of the dock can put their tools into the tab bar, to the right of the tabs, which saves a row of the window.
// While a proposal of an AI is waiting, the dock has the buttons that decide about it at the right end of the same bar,
// so panels only draw the preview.
class DockTools {
public:
    virtual ~DockTools() = default;
    // Belongs to the panel. The dock shows it while the panel is showing: metrics::dockTabs high, as wide as there is room.
    virtual View* dockTools() = 0;
};

// Who keeps the windows of the plug-ins: the device chain. Others open them with UiContext::Window::showPlugin().
class PluginWindowHost {
public:
    virtual ~PluginWindowHost() = default;
    virtual void openPluginWindow(DeviceId device) = 0;
    virtual void closePluginWindow(DeviceId device) = 0;
};

// Fixed sizes in units
namespace metrics {
inline constexpr int topBar = 56;
inline constexpr int statusBar = 22;
inline constexpr int gap = 6;                // between panels; the handles for resizing are in there
inline constexpr int browserWidth = 232;     // these three are defaults: they can be dragged
inline constexpr int aiPanelWidth = 316;
inline constexpr int dockHeight = 400;       // on a window of usual size; a large one gives it more, a small one less
inline constexpr int dockTabs = 36;
inline constexpr int minWidth = 1100, minHeight = 640;       // of a window in which everything has room
}  // namespace metrics

}  // namespace bitlody::ui
