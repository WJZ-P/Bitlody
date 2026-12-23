// The table of shortcuts, how keys are written and read, what people can change, and what a key does in the end.
#include "Rig.h"

#include "ui/overlay/CommandPalette.h"
#include "ui/overlay/Shortcuts.h"

#include <algorithm>
#include <set>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

KeyCombo key(const std::string& text) {
    const auto k = KeyCombo::parse(text);
    INFO(text);
    REQUIRE(k.has_value());
    return *k;
}
juce::KeyPress press(int code, int mods = 0, juce::juce_wchar character = 0) { return juce::KeyPress(code, juce::ModifierKeys(mods), character); }

constexpr int kCommand = juce::ModifierKeys::commandModifier, kShift = juce::ModifierKeys::shiftModifier, kAlt = juce::ModifierKeys::altModifier;

std::string nameOfFound(const Shortcuts& s, const juce::KeyPress& k, unsigned scopes = scope::everywhere, bool typing = false) {
    const Shortcut* found = s.find(k, scopes, typing);
    return found == nullptr ? "" : found->id;
}

// A panel that can zoom, but not all the time.
struct Zoomer final : Probe, ShortcutTarget {
    using Probe::Probe;
    std::function<void()> actionFor(const std::string& id) override {
        if (id == "view.zoom_in" && possible) return [this] { ++zoomed; };
        if (id == "edit.undo" && ownUndo) return [this] { ++undone; };
        return {};
    }
    bool possible = true, ownUndo = false;
    int zoomed = 0, undone = 0;
};

}  // namespace

TEST_CASE("Keys are read and written", "[overlay][shortcuts]") {
    CHECK(key("ctrl+shift+z").text(false) == "Ctrl+Shift+Z");
    CHECK(key("ctrl+shift+z").text(true) == "⇧⌘Z");
    CHECK(key("Alt+Left").text(false) == "Alt+←");
    CHECK(key("alt+left").text(true) == "⌥←");
    CHECK(key("control+ctrl+f").text(true) == "⌃⌘F");
    CHECK(key("ctrl++").text(false) == "Ctrl++");
    CHECK(key("num*").text(false) == "Num *");
    CHECK(key("space").text(false) == "Space");
    CHECK(key("cmd+,").describe() == "ctrl+,");
    CHECK(shortcutText("ctrl+z") == key("ctrl+z").text(Shortcuts::isMac()));
    CHECK(shortcutText("not a key") == "not a key");
    CHECK(shortcutText("ctrl") == (Shortcuts::isMac() ? "⌘" : "Ctrl"));                  // only held
    CHECK(shortcutText("ctrl+alt") == (Shortcuts::isMac() ? "⌥⌘" : "Ctrl+Alt"));
    CHECK_FALSE(KeyCombo::parse("").has_value());
    CHECK_FALSE(KeyCombo::parse("ctrl+").has_value());
    CHECK_FALSE(KeyCombo::parse("ctrl+hello").has_value());

    Settings settings{juce::File()};
    for (const bool mac : {false, true})
        for (const auto& s : Shortcuts(settings, mac).all())
            for (const auto& k : s.keys) {
                INFO(s.id << " " << k.describe());
                CHECK(KeyCombo::parse(k.describe()) == k);
                CHECK_FALSE(k.text(mac).empty());
            }
}

TEST_CASE("The table is complete: both languages, no id twice, no key twice", "[overlay][shortcuts]") {
    Settings settings{juce::File()};
    for (const bool mac : {false, true}) {
        const Shortcuts s(settings, mac);
        CHECK(s.all().size() > 100);
        std::set<std::string> ids;
        for (const auto& row : s.all()) {
            INFO(row.id << (mac ? " on macOS" : " on Windows"));
            CHECK(ids.insert(row.id).second);
            CHECK_FALSE(row.title.empty());
            CHECK_FALSE(row.titleZh.empty());
            CHECK_FALSE(row.keys.empty());
            CHECK(row.scopes != 0);
        }
        for (const auto& c : s.conflicts()) FAIL_CHECK(c.first->id << " and " << c.second->id << " are both on " << c.key.describe() << (mac ? " on macOS" : " on Windows"));
    }
}

TEST_CASE("A key means what fits the place best", "[overlay][shortcuts]") {
    Settings settings{juce::File()};
    const Shortcuts s(settings, false);
    using K = juce::KeyPress;
    CHECK(nameOfFound(s, press(K::spaceKey)) == "transport.play");
    CHECK(nameOfFound(s, press('Z', kCommand)) == "edit.undo");
    CHECK(nameOfFound(s, press('z', kCommand)) == "edit.undo");
    CHECK(nameOfFound(s, press('Y', kCommand)) == "edit.redo");
    CHECK(nameOfFound(s, press('Z', kCommand | kShift)) == "edit.redo");
    CHECK(nameOfFound(s, press(K::upKey), scope::arrangement) == "track.previous");
    CHECK(nameOfFound(s, press(K::upKey), scope::roll) == "note.up");
    CHECK(nameOfFound(s, press(K::upKey)) == "");
    CHECK(nameOfFound(s, press(K::escapeKey), scope::roll) == "edit.select_none");
    CHECK(nameOfFound(s, press(K::escapeKey), scope::roll | scope::proposal) == "ai.reject");
    CHECK(nameOfFound(s, press(K::tabKey), scope::arrangement) == "");
    CHECK(nameOfFound(s, press(K::tabKey), scope::arrangement | scope::proposal) == "ai.accept");
    CHECK(nameOfFound(s, press(K::F11Key)) == "view.fullscreen");
    CHECK(nameOfFound(s, press('Q', kCommand)) == "");      // no program that closes by accident
}

TEST_CASE("Keyboards differ: characters behind Shift and AltGr", "[overlay][shortcuts]") {
    Settings settings{juce::File()};
    const Shortcuts s(settings, false);
    CHECK(nameOfFound(s, press('[', 0, '[')) == "loop.start_here");
    CHECK(nameOfFound(s, press('[', kShift, '{')) == "transport.to_loop_start");
    CHECK(nameOfFound(s, press('{', kShift, '{')) == "transport.to_loop_start");       // as macOS reports it
    CHECK(nameOfFound(s, press('7', kShift, '/')) == "transport.loop");                // German: "/" is Shift+7
    CHECK(nameOfFound(s, press('8', juce::ModifierKeys::ctrlModifier | kAlt, '[')) == "loop.start_here");       // AltGr+8
    CHECK(nameOfFound(s, press('/', kCommand, '/')) == "shortcuts.open");
}

TEST_CASE("While the computer keyboard plays notes, letters are notes", "[overlay][shortcuts]") {
    Settings settings{juce::File()};
    const Shortcuts s(settings, false);
    CHECK(nameOfFound(s, press('M')) == "track.mute");
    CHECK(nameOfFound(s, press('M'), scope::everywhere, true) == "");
    CHECK(nameOfFound(s, press('M', kShift), scope::everywhere, true) == "track.mute");
    CHECK(nameOfFound(s, press(juce::KeyPress::spaceKey), scope::everywhere, true) == "transport.play");
    CHECK(nameOfFound(s, press('Z', kCommand), scope::everywhere, true) == "edit.undo");
}

TEST_CASE("Texts for menus and tooltips", "[overlay][shortcuts]") {
    Settings settings{juce::File()};
    const Shortcuts s(settings, false);
    CHECK(s.text("edit.undo") == "Ctrl+Z");
    CHECK(s.text("no.such.thing") == "");
    CHECK(s.textForCommand("edit_undo") == "Ctrl+Z");
    CHECK(s.textForCommand("ui_show", {{"panel", "mixer"}}) == "Ctrl+4");
    CHECK(s.textForCommand("ui_show") == "");               // which panel?
    CHECK(s.textForCommand("") == "");
    CHECK(s.tip("Undo", "edit.undo") == "Undo\tCtrl+Z");
    CHECK(s.tip("Something", "no.such.thing") == "Something");
}

TEST_CASE("People can change shortcuts; the settings remember it", "[overlay][shortcuts]") {
    Settings settings{juce::File()};
    Shortcuts s(settings, false);
    int changes = 0;
    const Connection connection = s.changed.connect([&] { ++changes; });
    CHECK(s.alsoOn(key("ctrl+d"), "edit.undo").size() == 1);
    CHECK(s.alsoOn(key("up"), "note.up").empty());          // in the arrangement it does not get in the way

    s.set("edit.undo", {key("ctrl+d"), key("alt+backspace")});
    CHECK(changes == 1);
    CHECK(s.text("edit.undo") == "Ctrl+D");
    CHECK(nameOfFound(s, press('Z', kCommand)) == "");
    REQUIRE(s.conflicts().size() == 1);
    CHECK(s.conflicts()[0].key == key("ctrl+d"));
    CHECK(settings.get<Json>("shortcuts", {}) == Json{{"edit.undo", {"ctrl+d", "alt+backspace"}}});
    CHECK(Shortcuts(settings, false).text("edit.undo") == "Ctrl+D");       // in the next session

    s.set("transport.play", {});                            // no key at all
    CHECK(s.text("transport.play") == "");
    CHECK(nameOfFound(s, press(juce::KeyPress::spaceKey)) == "");
    s.reset("transport.play");
    CHECK(s.text("transport.play") == "Space");
    CHECK_FALSE(settings.get<Json>("shortcuts", {}).contains("transport.play"));
    s.resetAll();
    CHECK(s.text("edit.undo") == "Ctrl+Z");
    CHECK(s.conflicts().empty());
    s.set("no.such.thing", {key("a")});
    CHECK(settings.get<Json>("shortcuts", {}).empty());
}

TEST_CASE("A settings file that somebody has broken does no harm", "[overlay][shortcuts]") {
    Settings settings{juce::File()};
    settings.set("shortcuts", {{"edit.undo", {"ctrl+u", 7, "nonsense"}}, {"edit.redo", "ctrl+r"}, {"gone.forever", {"a"}}});
    Shortcuts s(settings, false);
    CHECK(s.text("edit.undo") == "Ctrl+U");
    CHECK(s.text("edit.redo") == "Ctrl+Y");
    settings.set("shortcuts", 42);
    CHECK(s.text("edit.undo") == "Ctrl+Z");
    s.set("edit.undo", {key("f12")});
    CHECK(s.text("edit.undo") == "F12");
}

// ------------------------------------------------------------------------------------ what a key does
TEST_CASE("A shortcut runs its command", "[overlay][shortcuts]") {
    Rig rig;
    rig.command("loop_set", "Set loop", "设置循环", {optional("start", schema::text("Where it begins"))});
    CHECK(runShortcut(rig.ui, press('[', 0, '['), scope::everywhere));
    REQUIRE(rig.commandsRun.size() == 1);
    CHECK(rig.commandsRun[0].first == "loop_set");
    CHECK(rig.commandsRun[0].second == Json{{"start", "playhead"}});
    CHECK_FALSE(runShortcut(rig.ui, press('W'), scope::everywhere));       // means nothing
    CHECK_FALSE(runShortcut(rig.ui, "transport.stop"));                    // no such command here
    CHECK_FALSE(canRunShortcut(rig.ui, "transport.stop"));
    CHECK(canRunShortcut(rig.ui, "loop.start_here"));
}

TEST_CASE("Views say how to do what is no command, from the inside out", "[overlay][shortcuts]") {
    Rig rig;
    rig.command("edit_undo", "Undo", "撤销");
    Zoomer& panel = rig.add<Zoomer>(0, 0, 400, 300, "panel");
    Probe inner(rig.ui, "inner");
    panel.addAndMakeVisible(inner);
    CHECK_FALSE(runShortcut(rig.ui, "view.zoom_in"));       // nobody has the keyboard who could
    rig.ui.focused = &inner;
    CHECK(runShortcut(rig.ui, press('H'), scope::roll));
    CHECK(panel.zoomed == 1);
    panel.possible = false;
    CHECK_FALSE(runShortcut(rig.ui, press('H'), scope::roll));

    CHECK(runShortcut(rig.ui, "edit.undo"));
    CHECK(rig.commandsRun.size() == 1);
    panel.ownUndo = true;                                   // a view comes before the command
    CHECK(runShortcut(rig.ui, "edit.undo"));
    CHECK(rig.commandsRun.size() == 1);
    CHECK(panel.undone == 1);
}

TEST_CASE("Menu items made from shortcuts", "[overlay][shortcuts][menu]") {
    Rig rig;
    Zoomer& panel = rig.add<Zoomer>(0, 0, 400, 300, "panel");
    rig.ui.focused = &panel;
    const auto zoom = shortcutItem(rig.ui, "view.zoom_in", "magnifying-glass-plus"), stop = shortcutItem(rig.ui, "transport.stop");
    CHECK(zoom.text == "Zoom in");
    CHECK(zoom.shortcut == "H");
    CHECK(zoom.enabled);
    CHECK_FALSE(stop.enabled);
    rig.overlay().showMenu({zoom, stop}, panel, {10, 10, 20, 20});
    rig.settle();
    rig.click("menu.0");                                    // while the menu had the keyboard the panel had not
    CHECK(panel.zoomed == 1);
    rig.ui.chinese = true;
    CHECK(shortcutItem(rig.ui, "view.zoom_in").text == "水平放大");
}

TEST_CASE("The palette opens with its shortcut, everywhere", "[overlay][shortcuts][palette]") {
    Rig rig;
    CHECK(runShortcut(rig.ui, press('K', kCommand), scope::roll));
    CHECK(rig.find("palette") != nullptr);
}
