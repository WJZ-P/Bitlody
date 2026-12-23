#pragma once
// Keyboard shortcuts: which key does what. Menus, tooltips and the command palette show them, panels and the
// window ask here what a key means, and people can change them.
//
//     bool PianoRoll::keyPressed(const juce::KeyPress& key) { return runShortcut(ui, key, scope::roll); }
//
// Most shortcuts run a command. The others are things that only a panel or the window itself can do, such as
// zooming or opening a dialog; the view that can do them says how:
//
//     class PianoRoll final : public View, public ShortcutTarget {
//         std::function<void()> actionFor(const std::string& id) override {
//             if (id == "view.zoom_in") return [this] { zoom(1.25); };
//             return {};
//         }
//
// Then the key works, and so do menus made with shortcutItem() and the palette.
#include "api/Session.h"
#include "core/Signal.h"
#include "ui/Overlay.h"
#include "ui/UiContext.h"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace bitlody::ui {

// A key with its modifiers, written the same way on all platforms: "ctrl+shift+z", "alt+left", "f5", "num*".
// "ctrl" is the main modifier, Cmd on a Mac; "control" is the Ctrl key that a Mac has besides.
struct KeyCombo {
    int code = 0;                                   // as in juce::KeyPress: capitals for letters, own codes for the number pad
    bool main = false, shift = false, alt = false, control = false;

    static std::optional<KeyCombo> parse(std::string_view text);
    static KeyCombo from(const juce::KeyPress& key);        // evens out what differs between platforms and keyboards
    std::string describe() const;                           // the way parse() reads it
    std::string text(bool mac) const;                       // the way people know it: "Ctrl+Shift+Z", "⇧⌘Z"
    friend bool operator==(const KeyCombo& a, const KeyCombo& b) noexcept { return a.code == b.code && a.main == b.main && a.shift == b.shift && a.alt == b.alt && a.control == b.control; }
};

// Where a shortcut works. The narrower one wins: while a proposal of an AI is showing Esc rejects it, otherwise it
// clears the selection; the arrow keys mean something else in the piano roll than in the arrangement.
namespace scope {
enum Scope : unsigned {
    everywhere = 1,
    arrangement = 2, roll = 4, steps = 8, audio = 16, mixer = 32,       // the panel that has the keyboard
    proposal = 64                                                       // a proposal is waiting for a decision; add it to the panel
};
}  // namespace scope

enum class ShortcutGroup { transport, edit, tools, view, program, tracks, notes };
const char* nameOf(ShortcutGroup group, bool chinese);

struct Shortcut {
    std::string id;                                 // "edit.undo"
    std::string command;                            // what it runs; empty: see above
    Json params;
    std::string title, titleZh;
    ShortcutGroup group = ShortcutGroup::program;
    unsigned scopes = scope::everywhere;
    std::vector<KeyCombo> keys;                     // as they are now; menus show the first one
    std::vector<KeyCombo> defaults;
};

class Shortcuts {
public:
    // `mac` chooses the defaults and the spelling; only tests pass it.
    explicit Shortcuts(Settings& settings, bool mac = isMac());
    static bool isMac() noexcept;

    const std::vector<Shortcut>& all() const noexcept { return all_; }
    const Shortcut* byId(std::string_view id) const;

    // What a key means to whoever has these scopes; shortcuts that work everywhere are always included. While the
    // computer keyboard plays notes, letters and digits belong to it, and Shift reaches what they normally do.
    const Shortcut* find(const juce::KeyPress& key, unsigned scopes, bool typingKeyboard = false) const;
    const Shortcut* find(const KeyCombo& key, unsigned scopes) const;

    // ---- For menus and tooltips. Empty when there is no key.
    std::string text(std::string_view id) const;                                            // "Ctrl+Z"
    std::string textForCommand(std::string_view command, const Json& params = {}) const;    // the same for what a menu item runs
    std::string tip(std::string text, std::string_view id) const;                           // a View::tooltip with the key: "Undo\tCtrl+Z"

    // ---- Changing them. Saved in the settings under "shortcuts".
    void set(std::string_view id, std::vector<KeyCombo> keys);                              // none: the action has no key any more
    void reset(std::string_view id);
    void resetAll();
    struct Conflict { const Shortcut *first, *second; KeyCombo key; };
    std::vector<Conflict> conflicts() const;                                                // keys for which one shortcut hides another
    std::vector<const Shortcut*> alsoOn(const KeyCombo& key, std::string_view exceptId) const;   // who would be in the way of a new key
    Signal<> changed;

private:
    void readSettings();
    static bool collide(const Shortcut& a, const Shortcut& b) noexcept;

    Settings& settings_;
    const bool mac_;
    std::vector<Shortcut> all_;
    Connection settingsChanged_;
};

// Implemented by panels and by the window for shortcuts that are no commands. The view that has the keyboard is asked
// first, then the views around it. A view may also take over a shortcut that has a command.
class ShortcutTarget {
public:
    virtual ~ShortcutTarget() = default;
    virtual std::function<void()> actionFor(const std::string& id) = 0;     // null: not here, or not possible right now
};

// The shortcuts of the window that `ui` belongs to.
Shortcuts& shortcuts(UiContext& ui);

// Does what a key means. False when it means nothing here; then let the key travel on.
bool runShortcut(UiContext& ui, const juce::KeyPress& key, unsigned scopes);
// The same for a click on a menu item or button.
bool runShortcut(UiContext& ui, std::string_view id);
bool canRunShortcut(UiContext& ui, std::string_view id);

// A menu item that does the same as a shortcut, with its title and key. Greyed out when nobody can do it right now.
MenuItem shortcutItem(UiContext& ui, std::string_view id, std::string icon = {});

}  // namespace bitlody::ui
