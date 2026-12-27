#pragma once
// Everything a view needs, passed down by reference: the session, the theme, drawing resources,
// language, frame timing and the shared services of the window.
#include "api/Session.h"
#include "gfx/Canvas.h"
#include "ui/Theme.h"
#include "ui/Strings.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace bitlody::ui {

class Overlay;         // menus, dialogs, tooltips, toasts, drag images (Overlay.h)
class Particles;       // sparkles and dust (Particles.h)
class SongWatch;       // what has just changed and what an AI proposes (SongWatch.h)

struct Language { const char *id, *name; };
const std::vector<Language>& languages();           // each with its own name

struct UiContext {
    UiContext(Session& s, gfx::Resources& g);
    ~UiContext();

    Session& session;
    gfx::Resources& gfx;
    const Theme* theme;
    bool chinese = true;                            // Simplified or Traditional
    bool reducedMotion = false;
    // One of languages(). Texts are only written in English and Simplified Chinese; Traditional is made when they are drawn.
    void setLanguage(const std::string& id);
    std::string label(std::string_view key) const { return Strings::desktop().get(key, language()); }
    std::string language() const { return !chinese ? "en" : traditional_ ? "zh-Hant" : "zh"; }
    // For the few texts that others draw: titles of windows and of the dialogs of the system.
    std::string shown(const std::string& text) const { return std::string(gfx.text.shown(text)); }

    // Picks the text for the current language: ui.tr("Play", "播放")
    const char* tr(const char* english, const char* zh) const noexcept { return chinese ? zh : english; }
    const std::string& tr(const std::string& english, const std::string& zh) const noexcept { return chinese && !zh.empty() ? zh : english; }

    // ---- Frames. Nothing is drawn unless somebody asks: call requestFrame() after any visible change and
    // from tick() while an animation runs. Playing and metering views ask for every frame.
    double now = 0.0;                                // seconds, time of the frame being produced
    void requestFrame() noexcept { frameRequested = true; }
    bool frameRequested = true;

    // ---- Pointer and focus as the interface sees them. Kept by PointerTracker for real input and by
    // InputSimulator for synthetic input; do not ask JUCE directly, or tests and AIs see something else.
    juce::Component::SafePointer<juce::Component> hovered, pressed, focused;

    const std::unique_ptr<SongWatch> watch;

    // ---- Services, set by MainView. The hint is the line below the menus.
    Overlay* overlay = nullptr;
    Particles* particles = nullptr;
    std::string hint;
    void setHint(std::string text) { if (hint != text) { hint = std::move(text); requestFrame(); } }
    bool hintCut = true;             // that line has no room for all of it, or is not there: then the status bar shows it
    // Opens the AI panel with some objects of the song as the subject ("c12", "d7", "t3") and a text to start
    // with. Set by the AI panel; while it is empty leave out menu items such as "Ask the AI...".
    std::function<void(std::vector<std::string> subject, std::string text)> askAi;
    // What only the window can do, for buttons and menus of the panels. Set by MainView; does nothing where a
    // panel is shown alone.
    struct Window {
        std::function<void(const std::string& page)> onSettings;    // page: "" (the last one) "audio" "midi" "plugins" "appearance" "ai" "shortcuts" "about"
        std::function<void()> onExport, onImport, onOpenSong, onSaveSongAs, onWelcome, onSafeOpen, onRecover, onRelink;
        std::function<void(const juce::File& song)> onOpenFile;
        std::function<void(DeviceId plugin)> onPluginWindow;
        void showSettings(const std::string& page = {}) const { if (onSettings) onSettings(page); }
        void showExport() const { if (onExport) onExport(); }
        void importFiles() const { if (onImport) onImport(); }      // audio and MIDI, asks for the files
        void openSong() const { if (onOpenSong) onOpenSong(); }     // asks for the file
        void openFile(const juce::File& song) const { if (onOpenFile) onOpenFile(song); }           // asks about changes that are not saved
        void saveSongAs() const { if (onSaveSongAs) onSaveSongAs(); }
        void showWelcome() const { if (onWelcome) onWelcome(); }
        void showPlugin(DeviceId device) const { if (onPluginWindow) onPluginWindow(device); }      // the window of its own
    } window;

    // Shorthands
    Document& doc() noexcept { return session.document(); }
    const Project& project() noexcept { return session.document().project(); }
    Engine& engine() noexcept { return session.engine(); }
    EditorState& editor() noexcept { return session.editor(); }
    // Runs a command as the user; errors appear as a toast. Returns whether it worked.
    bool run(const std::string& command, Json params = Json::object()) { return session.run(command, std::move(params)).ok(); }
    // The same when the answer is needed.
    CommandResult ask(const std::string& command, Json params = Json::object()) { return session.run(command, std::move(params)); }
    // Direct edit for gestures (drags), where going through JSON for every mouse move would be silly.
    // Use a mergeKey and call doc().endGesture() on mouse up. The label is shown in the undo history, so
    // write it with tr().
    bool edit(const std::string& label, const std::string& mergeKey, const std::function<void(Project&)>& fn) {
        return session.document().edit(EditInfo(label, Actor::user(), mergeKey), [&](Project& p) -> Result<void> { fn(p); return {}; }).ok();
    }

    // For work that would make the window stutter, such as reading files: `job` runs on another thread and must
    // not touch the song or any view; `done` follows on the message thread, unless the window is gone by then.
    void inBackground(std::function<void()> job, std::function<void()> done);

private:
    struct Jobs;
    std::unique_ptr<Jobs> jobs_;
    bool traditional_ = false;
};

}  // namespace bitlody::ui
