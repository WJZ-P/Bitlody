// What the keys and the menus do to the notes.
#include "Rig.h"

#include "core/Edit.h"
#include "ui/overlay/Shortcuts.h"
#include "ui/pianoroll/Actions.h"

using namespace bitlody;
using namespace bitlody::testing;

namespace {

std::initializer_list<Written> kLine() {
    static const std::initializer_list<Written> notes = {{0, 4 * kStep, 60}, {4 * kStep, 4 * kStep, 62}, {8 * kStep, 4 * kStep, 64}};
    return notes;
}

}  // namespace

TEST_CASE("arrow keys walk from note to note and move what is selected") {
    Rig r;
    r.open(kLine());
    r.click(r.at(2.0 * kStep, 60));
    CHECK(r.key("right"));
    CHECK(r.selected() == "62@960+960");
    CHECK(r.key("shift+right"));
    CHECK(r.selected() == "62@960+960 64@1920+960");
    CHECK(r.key("left"));
    CHECK(r.selected() == "60@0+960");
    CHECK(r.key("left"));                                    // there is none before it
    CHECK(r.selected() == "60@0+960");
    const auto before = r.steps();
    CHECK(r.key("up"));
    CHECK(r.key("shift+up"));
    CHECK(r.text() == "73@0+960 62@960+960 64@1920+960");
    CHECK(r.key("shift+down"));
    CHECK(r.key("down"));
    CHECK(r.key("ctrl+right"));
    CHECK(r.text() == "60@240+960 62@960+960 64@1920+960");  // a step to the right
    CHECK(r.key("ctrl+left"));
    CHECK(r.text() == "60@0+960 62@960+960 64@1920+960");
    CHECK(r.key("alt+shift+right"));
    CHECK(r.text() == "60@0+1200 62@960+960 64@1920+960");
    CHECK(r.key("alt+up"));
    CHECK(r.notes()[0].velocity == 105);
    CHECK(r.steps() > before);
}

TEST_CASE("without a selection the arrows and quantize mean all notes, and delete means nothing") {
    Rig r;
    r.open({{30, 4 * kStep, 60}, {4 * kStep - 40, 4 * kStep, 64}});
    r.panel->notes().takeFocus();
    CHECK(r.selected().empty());
    r.key("del");
    r.key("ctrl+x");
    CHECK(r.notes().size() == 2);
    CHECK(r.key("up"));
    CHECK(r.text() == "61@30+960 65@920+960");
    const auto before = r.steps();
    CHECK(r.key("q"));
    CHECK(r.text() == "61@0+960 65@960+960");
    CHECK(r.steps() == before + 1);
}

TEST_CASE("select all, nothing, cut, copy, paste and duplicate") {
    Rig r;
    r.open(kLine());
    r.panel->notes().takeFocus();
    CHECK(r.key("ctrl+a"));
    CHECK(r.editor().notes.size() == 3);
    CHECK(r.key("esc"));
    CHECK(r.editor().notes.empty());
    r.select({0, 1});
    CHECK(r.key("ctrl+c"));
    r.session->engine().setPosition(2 * kBar);
    r.settle();
    CHECK(r.key("ctrl+v"));
    CHECK(r.text() == "60@0+960 62@960+960 64@1920+960 60@7680+960 62@8640+960");
    CHECK(r.selected() == "60@7680+960 62@8640+960");
    CHECK(r.key("ctrl+x"));
    CHECK(r.notes().size() == 3);
    r.select({0, 1});
    CHECK(r.key("ctrl+d"));
    CHECK(r.notes().size() == 5);
    CHECK(r.selected() == "60@1920+960 62@2880+960");        // right behind, on whole beats
    CHECK(r.key("backspace"));
    CHECK(r.text() == "60@0+960 62@960+960 64@1920+960");
    CHECK(r.key("ctrl+z"));
    CHECK(r.notes().size() == 5);
}

TEST_CASE("notes are pasted where the user looks when the playhead is somewhere else") {
    Rig r;
    r.open(kLine(), 4, 8);
    r.select({0});
    r.key("ctrl+c");
    r.session->engine().setPosition(0);
    r.settle();
    r.roll().time.scrollTo(static_cast<double>(8 * kBar + 2 * kBar), false);
    r.settle();
    r.key("ctrl+v");
    CHECK(r.notes().size() == 4);
    for (const auto& n : r.notes())
        if (r.roll().isSelected(n.id)) CHECK(n.start >= 2 * kBar - kStep);
}

TEST_CASE("cutting at the playhead, joining, muting, legato") {
    Rig r;
    r.open({{0, 8 * kStep, 60}, {0, 2 * kStep, 64}});
    r.panel->notes().takeFocus();
    r.session->engine().setPosition(4 * kStep);
    r.settle();
    CHECK(r.key("ctrl+e"));
    CHECK(r.text() == "60@0+960 64@0+480 60@960+960");
    r.roll().select({});
    r.select({0, 2});
    CHECK(r.key("ctrl+j"));
    CHECK(r.text() == "60@0+1920 64@0+480");
    r.select({1});
    CHECK(r.key("alt+m"));
    CHECK(r.roll().selectedNotes()[0].muted);
    CHECK(r.key("alt+m"));
    CHECK_FALSE(r.roll().selectedNotes()[0].muted);
    r.open({{0, kStep, 60}, {4 * kStep, kStep, 62}, {8 * kStep, kStep, 64}});
    r.panel->notes().takeFocus();
    CHECK(r.key("ctrl+l"));
    CHECK(r.text() == "60@0+960 62@960+960 64@1920+240");
}

TEST_CASE("notes that leave the clip on one side come back on the other") {
    Rig r;
    r.open({{0, kStep, 60}, {15 * kStep, kStep, 62}}, 1);
    r.panel->notes().takeFocus();
    CHECK(r.key("ctrl+shift+right"));
    CHECK(r.text() == "62@0+240 60@240+240");
    CHECK(r.key("ctrl+shift+left"));
    CHECK(r.key("ctrl+shift+left"));
    CHECK(r.text() == "62@3360+240 60@3600+240");
    CHECK(r.clip().length == kBar);
}

TEST_CASE("steps of the scale are used while only its notes are wanted") {
    Rig r;
    r.command("key_set", {{"key", "C major"}});
    r.open({{0, kStep, 64}});
    r.panel->notes().takeFocus();
    r.editor().scaleSnap = true;
    r.key("up");
    CHECK(r.text() == "65@0+240");
    r.key("shift+up");
    CHECK(r.text() == "77@0+240");
    r.editor().scaleSnap = false;
    r.key("up");
    CHECK(r.text() == "78@0+240");
}

TEST_CASE("the loop goes around the selection, the playhead to its start") {
    Rig r;
    r.open(kLine(), 4, 2);
    r.select({1, 2});
    const auto before = r.steps();
    CHECK(r.key("p"));
    CHECK(r.song().loop.enabled);
    CHECK(r.song().loop.start == 2 * kBar + 960);
    CHECK(r.song().loop.end == 2 * kBar + 2880);
    CHECK(r.steps() == before);                              // the loop is not part of the history
    CHECK(r.key("l"));
    CHECK(r.session->engine().transport().tick == Catch::Approx(static_cast<double>(2 * kBar + 960)));
}

TEST_CASE("every shortcut of the piano roll is answered") {
    Rig r;
    r.open(kLine());
    r.select({0, 1});
    r.panel->notes().takeFocus();
    CHECK_FALSE(canRunShortcut(r.ui, "ai.compare"));         // nothing to compare with
    Proposal& proposal = r.session->proposals().begin("Shorter", Actor::ai("Claude"));
    REQUIRE(proposal.doc->edit(EditInfo("Shorter", proposal.author), [&](Project& p) { return edit::editNotes(p, r.editor().clip, [](MidiContent& m) -> Result<void> { m.notes.pop_back(); return {}; }); }).ok());
    proposal.state = Proposal::State::ready;
    r.session->proposals().touched(proposal);
    r.settle();
    for (const auto& s : shortcuts(r.ui).all()) {
        if ((s.scopes & scope::roll) == 0) continue;
        INFO(s.id);
        CHECK(canRunShortcut(r.ui, s.id));
    }
    REQUIRE(r.session->proposals().reject(proposal.id).ok());
    // The same without a clip: whatever needs one is off, nothing falls over.
    r.editor().clip = {};
    r.editor().notes.clear();
    r.editor().notify();
    r.settle();
    for (const auto& s : shortcuts(r.ui).all())
        if ((s.scopes & scope::roll) != 0)
            if (const auto action = r.panel->actionFor(s.id)) action();
    r.settle();
    CHECK(r.song().tracks.size() == 1);
}

TEST_CASE("menus: everything in the context menu can be done") {
    Rig r;
    r.open(kLine());
    r.select({0, 1});
    r.click(r.at(14.0 * kStep, 60), kRight);
    const auto items = r.menu();
    REQUIRE(items.size() > 10);
    int actions = 0;
    const std::function<void(const std::vector<MenuItem>&)> visit = [&](const std::vector<MenuItem>& list) {
        for (const auto& i : list) {
            if (i.text.empty()) continue;
            INFO(i.text);
            CHECK((i.action != nullptr || !i.submenu.empty() || !i.enabled));
            if (i.action) ++actions;
            visit(i.submenu);
        }
    };
    visit(items);
    CHECK(actions > 60);
    r.choose("Notes of the same pitch");
    CHECK(r.editor().notes.size() == 2);
    r.click(r.at(14.0 * kStep, 60), kRight);
    r.choose("Invert");
    CHECK(r.selected() == "64@1920+960");
    r.click(r.at(14.0 * kStep, 60), kRight);
    r.choose("50%");
    CHECK(r.notes()[2].chance == 50);
    r.click(r.at(14.0 * kStep, 60), kRight);
    r.choose("40");
    CHECK(r.notes()[2].velocity == 40);
    r.click(r.at(14.0 * kStep, 60), kRight);
    r.choose("Remove overlaps");
    CHECK(r.toasts.empty());
}

TEST_CASE("each entry of the transform menu works without a complaint") {
    const auto names = [] {
        Rig r;
        r.open(kLine());
        r.click("roll.transform");
        std::vector<std::string> out;
        const std::function<void(const std::vector<MenuItem>&)> visit = [&](const std::vector<MenuItem>& list) {
            for (const auto& i : list) {
                if (i.action) out.push_back(i.text);
                visit(i.submenu);
            }
        };
        visit(r.menu());
        return out;
    }();
    REQUIRE(names.size() > 15);
    for (const auto& name : names) {
        INFO(name);
        Rig r;
        r.open({{10, 4 * kStep, 60}, {10, 4 * kStep, 64}, {10, 4 * kStep, 67}, {4 * kStep, 4 * kStep, 62}, {6 * kStep, 4 * kStep, 62}});
        r.click("roll.transform");
        r.choose(name);
        CHECK(r.toasts.empty());
        CHECK_FALSE(r.notes().empty());
        if (r.find("roll.transform_panel") != nullptr) {
            r.click("roll.transform.apply");
            CHECK(r.find("roll.transform_panel") == nullptr);
        }
        CHECK_FALSE(r.doc().inGroup());
        while (r.steps() > 2) r.command("edit_undo");
        CHECK(r.text() == "60@10+960 64@10+960 67@10+960 62@960+960 62@1440+960");
    }
}

TEST_CASE("each entry of the generator menu writes notes into the clip") {
    const auto names = [] {
        Rig r;
        r.open(kLine());
        r.click("roll.generate");
        std::vector<std::string> out;
        const std::function<void(const std::vector<MenuItem>&, const std::string&)> visit = [&](const std::vector<MenuItem>& list, const std::string& path) {
            int n = 0;
            for (const auto& i : list) {
                if (i.action && i.enabled && n++ < 2) out.push_back(path + "/" + i.text);
                visit(i.submenu, path + "/" + i.text);
            }
        };
        visit(r.menu(), "");
        return out;
    }();
    REQUIRE(names.size() > 8);
    for (const auto& path : names) {
        INFO(path);
        Rig r;
        r.addClip(r.addTrack("Chords"), 0, 4, {{0, 4 * kBar, 57}, {0, 4 * kBar, 60}, {0, 4 * kBar, 64}});      // for the bass to follow
        r.open(kLine());
        r.click("roll.generate");
        auto items = r.menu();
        const std::vector<MenuItem>* list = &items;
        std::function<void()> action;
        for (std::size_t at = 1; at <= path.size();) {
            const std::size_t end = std::min(path.find('/', at), path.size());
            const std::string part = path.substr(at, end - at);
            const auto it = std::find_if(list->begin(), list->end(), [&](const MenuItem& i) { return i.text == part; });
            if (it == list->end()) {                         // the name itself has a slash in it
                at = path.size() + 1;
                break;
            }
            action = it->action;
            list = &it->submenu;
            at = end + 1;
        }
        if (!action) continue;
        r.ui.overlay->close();
        const auto before = r.text();
        action();
        r.settle();
        INFO((r.toasts.empty() ? std::string() : r.toasts.back()));
        CHECK(r.toasts.empty());
        CHECK(r.text() != before);
        CHECK_FALSE(r.notes().empty());
        r.click("roll.generate");
        r.choose("Another take");
        CHECK(r.toasts.empty());
        CHECK_FALSE(r.notes().empty());
    }
}
