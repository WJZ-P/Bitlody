// The menu bar: what is in it, that all of it does something, and how it behaves with the mouse and the keys.
#include "Rig.h"

#include "ui/overlay/Shortcuts.h"

#include <set>
#include <utility>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

using Items = std::vector<MenuItem>;

void check(const Items& items, const std::string& where) {
    CHECK_FALSE(items.empty());
    CHECK_FALSE((items.front().separator || items.back().separator));
    bool line = false;
    for (const auto& i : items) {
        INFO(where << " > " << i.text);
        CHECK_FALSE((line && i.separator));
        line = i.separator;
        if (i.separator) continue;
        CHECK_FALSE(i.text.empty());
        CHECK((!i.enabled || i.action != nullptr || !i.submenu.empty()));       // no dead items
        if (!i.submenu.empty()) check(i.submenu, where + " > " + i.text);
    }
}

std::vector<std::pair<const char*, Items>> all(Rig& r) {
    MenuBar& m = r.bar->menus();
    return {{"File", m.fileItems()}, {"Edit", m.editItems()}, {"Add", m.addItems()}, {"View", m.viewItems()}, {"Tools", m.toolItems()}, {"Help", m.helpItems()}};
}

}  // namespace

TEST_CASE("every menu item has a text and does something") {
    Rig r;
    for (const bool chinese : {false, true})
        for (const bool song : {false, true}) {
            r.ui.chinese = chinese;
            if (song && r.song().tracks.empty()) r.addTrack("Lead");
            for (const auto& [name, items] : all(r)) check(items, name);
        }
}

TEST_CASE("menus show the keys that the shortcuts have right now") {
    Rig r;
    auto& keys = shortcuts(r.ui);
    const auto undo = [&] { return Rig::item(r.bar->menus().editItems(), "Undo")->shortcut; };
    CHECK(undo() == keys.text("edit.undo"));
    CHECK_FALSE(undo().empty());
    keys.set("edit.undo", {*KeyCombo::parse("f9")});
    CHECK(undo() == "F9");
    r.frames(2);
    CHECK(r.find("topbar.undo")->tooltip.find("F9") != std::string::npos);      // tooltips of buttons as well
}

TEST_CASE("a recent song is opened by the window, which asks about changes first") {
    Rig r;
    const juce::File folder = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("bitlody-topbar-test-" + juce::Uuid().toString());
    const juce::File song = folder.getChildFile("Night Bus.bitlody");
    REQUIRE(r.session->saveSong(song).ok());
    r.session->newSong();
    juce::File asked;
    r.ui.window.onOpenFile = [&](const juce::File& file) { asked = file; };
    const auto items = r.bar->menus().fileItems();
    const MenuItem* const item = Rig::item(items, "Open recent>Night Bus");
    CHECK(item != nullptr);
    if (item != nullptr) item->action();
    CHECK(asked == song);
    CHECK((item != nullptr && item->shortcut.rfind("120 BPM", 0) == 0));
    folder.deleteRecursively();
}

TEST_CASE("the texts follow the state of the song") {
    Rig r;
    Items edit = r.bar->menus().editItems();
    CHECK_FALSE(Rig::item(edit, "Undo")->enabled);
    CHECK_FALSE(Rig::item(edit, "Redo")->enabled);
    r.addTrack("Lead", false);
    edit = r.bar->menus().editItems();
    REQUIRE(Rig::item(edit, "Undo: ") != nullptr);
    Rig::item(edit, "Undo: ")->action();
    CHECK(r.song().tracks.empty());
    REQUIRE(Rig::item(r.bar->menus().editItems(), "Redo: ") != nullptr);

    r.session->editor().grid = kTicksPerBeat;
    CHECK(Rig::item(r.bar->menus().editItems(), "Snap and grid>1/4")->checked);
}

TEST_CASE("theme and language from the view menu") {
    Rig r;
    Items view = r.bar->menus().viewItems();
    CHECK(Rig::item(view, "Language>English")->checked);
    Rig::item(view, "Language>中文")->action();
    CHECK(r.ui.chinese);
    r.frames(2);                                            // the titles take other widths
    CHECK(r.where("menu.file").w > 10.0f);
    view = r.bar->menus().viewItems();
    const auto* themes = Rig::item(view, "主题");
    REQUIRE(themes != nullptr);
    REQUIRE(themes->submenu.size() == allThemes().size());
    themes->submenu.back().action();
    CHECK(r.ui.theme->id == allThemes().back().id);
    CHECK(r.session->settings().get("ui.theme", std::string()) == allThemes().back().id);
}

TEST_CASE("with one menu open the others follow the pointer and the arrow keys") {
    Rig r;
    r.click("menu.file");
    r.frames(10);
    CHECK(r.ui.overlay->isOpenFor(*r.find("menu.file")));
    r.hover("menu.view");
    r.frames(10);
    CHECK(r.ui.overlay->isOpenFor(*r.find("menu.view")));
    CHECK_FALSE(r.ui.overlay->isOpenFor(*r.find("menu.file")));
    r.key("right");
    r.frames(10);
    CHECK(r.ui.overlay->isOpenFor(*r.find("menu.tools")));
    r.key("esc");
    r.settle();
    for (const char* id : {"menu.file", "menu.edit", "menu.add", "menu.view", "menu.tools", "menu.help"}) CHECK_FALSE(r.ui.overlay->isOpenFor(*r.find(id)));
}

TEST_CASE("the information about the song") {
    Rig r;
    REQUIRE(Rig::item(r.bar->menus().fileItems(), "Song info") != nullptr);
    Rig::item(r.bar->menus().fileItems(), "Song info")->action();
    r.frames(20);
    REQUIRE(r.shows("song_info.name"));
    r.type("Night Bus");                                    // the name is selected, so typing replaces it
    const auto steps = r.steps();
    r.click("dialog.1");
    r.settle();
    CHECK(r.song().name == "Night Bus");
    CHECK(r.steps() == steps + 1);

    // Opened and left without a change: no step.
    Rig::item(r.bar->menus().fileItems(), "Song info")->action();
    r.frames(20);
    r.click("dialog.1");
    r.settle();
    CHECK(r.steps() == steps + 1);

    // What an AI writes into the notes while the dialog is open stays there.
    Rig::item(r.bar->menus().fileItems(), "Song info")->action();
    r.frames(20);
    r.type("Day Bus");
    REQUIRE(r.doc().edit(EditInfo("Notes", Actor::ai("Claude")), [](Project& p) -> Result<void> { p.notes = "The verse is in D."; return {}; }));
    r.click("dialog.1");
    r.settle();
    CHECK(r.song().name == "Day Bus");
    CHECK(r.song().notes == "The verse is in D.");
}

TEST_CASE("the menu for adding things") {
    Rig r;
    const TrackId t = r.addTrack("Lead");
    const auto run = [&](const char* text) {
        const Items items = r.bar->menus().addItems();
        const auto* i = Rig::item(items, text);
        INFO(text);
        REQUIRE(i != nullptr);
        REQUIRE(i->enabled);
        i->action();
    };
    CHECK_FALSE(Rig::item(r.bar->menus().addItems(), "Repeat the selected time")->enabled);
    r.session->editor().rangeStart = 0;
    r.session->editor().rangeEnd = 4 * kTicksPerBeat;
    run("Section over the selected time");
    CHECK(r.song().markers.size() == 1);
    run("Repeat the selected time");
    CHECK(r.song().contentEnd() == 5 * 4 * kTicksPerBeat);
    r.engine().setPosition(8 * kTicksPerBeat);
    r.frames(1);
    run("Tempo change at the playhead");
    CHECK(r.song().tempo.size() == 2);
    CHECK(r.song().tempo.back().pos == 8 * kTicksPerBeat);
    run("Insert an empty bar");
    CHECK(r.song().tempo.back().pos == 12 * kTicksPerBeat);
    r.session->editor().track = t;
    r.session->editor().notify();
    run("Effect on Lead");
    r.frames(10);
    CHECK(r.ui.overlay->isOpenFor(*r.find("menu.add")));
    CHECK(r.errors.empty());
}

TEST_CASE("the shortcuts that only the bar knows") {
    Rig r;
    r.addTrack("Lead");
    std::set<std::string> known;
    for (const char* id : {"transport.edit_tempo", "transport.edit_position", "transport.follow", "typing_keyboard", "view.browser", "view.ai_panel", "view.dock", "song.export", "grid.snap", "grid.triplets", "grid.adaptive", "grid.16"}) {
        INFO(id);
        CHECK(shortcuts(r.ui).byId(id) != nullptr);         // the ids are those of the table
        CHECK(r.bar->actionFor(id) != nullptr);
    }
    CHECK(r.bar->actionFor("edit.copy") == nullptr);
    r.bar->actionFor("grid.8")();
    CHECK(r.session->editor().grid == kTicksPerBeat / 2);
    r.bar->takeFocus();
    CHECK(r.key("space"));                                  // keys work while the bar has the keyboard
    r.play(0.1);
    CHECK(r.engine().transport().playing);
}
