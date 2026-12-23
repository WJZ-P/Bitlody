#include "Rig.h"

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace bitlody;
using namespace bitlody::testing;
using Catch::Approx;

namespace {

using Rows = std::vector<int>;
using Keys = std::vector<std::string>;

constexpr float kFirst = 4.0f + 23.0f / 2.0f;    // the middle of the first row

float middle(int row) { return kFirst + 23.0f * static_cast<float>(row); }

struct Files {
    explicit Files(ListView& l) : list(l) {
        list.rowAt = [this](int i) {
            ++asked;
            ListRow row;
            row.text = names[static_cast<std::size_t>(i)];
            row.header = !row.text.empty() && row.text.front() == '#';
            row.trailing = trailing;
            return row;
        };
        list.onSelect = [this] { ++selected; };
        list.onActivate = [this](int i) { activated.push_back(i); };
    }
    void show(std::vector<std::string> n) {
        names = std::move(n);
        list.setRowCount(static_cast<int>(names.size()));
    }
    ListView& list;
    std::vector<std::string> names;
    std::string trailing;
    int asked = 0, selected = 0;
    Rows activated;
};

std::vector<std::string> many(int n) {
    std::vector<std::string> out;
    for (int i = 0; i < n; ++i) out.push_back("Row " + std::to_string(i));
    return out;
}

// Drums [Kick [808, 909], Snare], Bass, Pads []
struct Library {
    explicit Library(TreeView& t) : tree(t) {
        tree.childrenOf = [this](const std::string& folder) {
            ++asked;
            std::vector<TreeItem> out;
            for (const auto& key : content[folder]) {
                TreeItem item;
                item.key = key;
                item.row.text = key.substr(key.rfind('/') + 1);
                item.folder = content.count(key) > 0;
                out.push_back(std::move(item));
            }
            return out;
        };
        tree.reload();
    }
    std::string shown() const {
        std::string out;
        for (int i = 0; i < tree.rowCount(); ++i) out += (i > 0 ? " " : "") + tree.itemAt(i).key;
        return out;
    }
    std::map<std::string, Keys> content{{"", {"Drums", "Bass", "Pads"}}, {"Drums", {"Drums/Kick", "Drums/Snare"}}, {"Drums/Kick", {"Drums/Kick/808", "Drums/Kick/909"}}, {"Pads", {}}};
    TreeView& tree;
    int asked = 0;
};

}  // namespace

// ------------------------------------------------------------------------------------------ mouse
TEST_CASE("a click selects, a double click opens") {
    Rig r;
    auto& list = r.add<ListView>(100, 100, 200, 200);
    Files f(list);
    f.show({"Kick", "Snare", "Hat"});
    CHECK(list.current() == -1);
    r.click(list, 50, middle(1));
    CHECK(list.selection() == Rows{1});
    CHECK(list.current() == 1);
    CHECK(list.hasFocus());
    CHECK(f.selected == 1);
    r.click(list, 50, middle(1));                // the same again is no news
    CHECK(f.selected == 1);
    r.click(list, 50, middle(2), {}, 2);
    CHECK(f.activated == Rows{2});
    r.click(list, 50, 150);                      // below the rows
    CHECK(list.selection().empty());
    CHECK(f.selected == 3);
}

TEST_CASE("several rows with Shift and Ctrl") {
    Rig r;
    auto& list = r.add<ListView>(100, 100, 200, 300);
    Files f(list);
    f.show(many(10));
    list.multiSelect = true;
    r.click(list, 50, middle(2));
    r.click(list, 50, middle(5), kShift);
    CHECK(list.selection() == Rows{2, 3, 4, 5});
    r.click(list, 50, middle(1), kShift);        // from the same anchor
    CHECK(list.selection() == Rows{1, 2});
    r.click(list, 50, middle(7), kCommand);
    CHECK(list.selection() == Rows{1, 2, 7});
    r.click(list, 50, middle(1), kCommand);
    CHECK(list.selection() == Rows{2, 7});
    r.press(list, 50, middle(7));                // perhaps a drag of both
    CHECK(list.selection() == Rows{2, 7});
    r.release(list, 50, middle(7));
    CHECK(list.selection() == Rows{7});

    list.multiSelect = false;
    r.click(list, 50, middle(3), kCommand);
    CHECK(list.selection() == Rows{3});
    r.click(list, 50, middle(5), kShift);
    CHECK(list.selection() == Rows{5});
}

TEST_CASE("headings are not for selecting") {
    Rig r;
    auto& list = r.add<ListView>(100, 100, 200, 300);
    Files f(list);
    f.show({"#Drums", "Kick", "Snare", "#Bass", "Sub", "#End"});
    list.multiSelect = true;
    r.click(list, 50, middle(0));
    CHECK(list.selection().empty());
    r.click(list, 50, middle(1));
    r.click(list, 50, middle(4), kShift);
    CHECK(list.selection() == Rows{1, 2, 4});
    r.click(list, 50, middle(2));
    r.key(juce::KeyPress::downKey);
    CHECK(list.current() == 4);
    r.key(juce::KeyPress::downKey);              // only a heading left
    CHECK(list.current() == 4);
    r.key(juce::KeyPress::homeKey);
    CHECK(list.current() == 1);
    r.key('A', juce::ModifierKeys::commandModifier);
    CHECK(list.selection() == Rows{1, 2, 4});
}

TEST_CASE("the icon at the end of a row") {
    Rig r;
    auto& list = r.add<ListView>(100, 100, 200, 200);
    Files f(list);
    f.trailing = "star";
    f.show({"Kick", "Snare"});
    Rows stars;
    list.onTrailing = [&](int i) { stars.push_back(i); };
    r.click(list, 200 - 6 - 12, middle(1));
    CHECK(stars == Rows{1});
    CHECK(list.selection().empty());
    r.click(list, 100, middle(1));
    CHECK(stars.size() == 1);
    CHECK(list.selection() == Rows{1});
}

TEST_CASE("the menu of a row") {
    Rig r;
    auto& list = r.add<ListView>(100, 100, 200, 200);
    Files f(list);
    f.show({"Kick", "Snare", "Hat"});
    list.multiSelect = true;
    std::vector<std::pair<int, Rows>> menus;
    list.onRowMenu = [&](int row, float, float) { menus.push_back({row, list.selection()}); };
    r.click(list, 50, middle(1), kRight);        // selects it first
    r.click(list, 50, middle(0), kCommand);
    r.click(list, 50, middle(1), kRight);        // part of the selection: keeps it
    r.click(list, 50, 150, kRight);
    REQUIRE(menus.size() == 3);
    CHECK(menus[0] == std::pair{1, Rows{1}});
    CHECK(menus[1] == std::pair{1, Rows{0, 1}});
    CHECK(menus[2].first == -1);
}

TEST_CASE("rows can be dragged out") {
    Rig r;
    auto& list = r.add<ListView>(100, 100, 200, 200);
    Files f(list);
    f.show({"Kick", "Snare", "#Bass", "Sub"});
    list.multiSelect = true;
    int asked = 0;
    list.dragItem = [&](int row) -> std::optional<DragItem> {
        ++asked;
        if (row == 3) return {};
        DragItem item;
        item.label = f.names[static_cast<std::size_t>(row)] + " +" + std::to_string(list.selection().size() - 1);
        return item;
    };
    r.click(list, 50, middle(0));
    r.click(list, 50, middle(1), kShift);
    r.press(list, 50, middle(0));
    CHECK(asked == 0);
    r.drag(list, 60, middle(0) + 30);
    r.drag(list, 70, middle(0) + 60);
    REQUIRE(r.overlay.dragged.size() == 1);
    CHECK(r.overlay.dragged[0].label == "Kick +1");
    r.release(list, 70, middle(0) + 60);
    CHECK(list.selection() == Rows{0, 1});       // both of them were dragged
    CHECK(asked == 1);

    r.overlay.dragged.clear();
    r.press(list, 50, middle(3));
    r.drag(list, 60, middle(3) + 30);
    r.drag(list, 60, middle(3) + 40);
    CHECK(r.overlay.dragged.empty());
    CHECK(asked == 2);                           // once per press
    r.release(list, 60, middle(3) + 40);
}

TEST_CASE("what is under the pointer") {
    Rig r;
    auto& list = r.add<ListView>(100, 100, 200, 100);
    Files f(list);
    f.show(many(50));
    Rows over;
    list.onHover = [&](int row) { over.push_back(row); };
    r.hover(list, 50, middle(1));
    r.frame();
    CHECK(over == Rows{1});
    r.wheel(list, 50, middle(1), -1.0f);         // the rows move away under it
    r.settle();
    CHECK(over.back() == 4);
    r.input.move(500, 500);
    r.settle();
    CHECK(over.back() == -1);
    CHECK(r.isIdle());
}

// ---------------------------------------------------------------------------------------- keyboard
TEST_CASE("arrows, pages and the ends") {
    Rig r;
    auto& list = r.add<ListView>(100, 100, 200, 4 + 23 * 6);
    Files f(list);
    f.show(many(100));
    list.enterFocus();
    r.key(juce::KeyPress::downKey);
    CHECK(list.current() == 0);
    r.key(juce::KeyPress::pageDownKey);
    CHECK(list.current() == 5);
    r.key(juce::KeyPress::endKey);
    CHECK(list.current() == 99);
    CHECK(list.selection() == Rows{99});
    r.settle();
    CHECK(list.rowArea(99).bottom() <= list.area().h);
    CHECK(list.rowArea(99).y > 0.0f);
    r.key(juce::KeyPress::downKey);
    CHECK(list.current() == 99);
    r.key(juce::KeyPress::pageUpKey);
    CHECK(list.current() == 94);
    r.key(juce::KeyPress::homeKey);
    r.key(juce::KeyPress::upKey);
    CHECK(list.current() == 0);
    r.settle();
    CHECK(list.rowArea(0).y >= 0.0f);
    r.key(juce::KeyPress::returnKey);
    CHECK(f.activated == Rows{0});
}

TEST_CASE("extending and picking with the keyboard") {
    Rig r;
    auto& list = r.add<ListView>(100, 100, 200, 300);
    Files f(list);
    f.show(many(10));
    list.multiSelect = true;
    const int shift = juce::ModifierKeys::shiftModifier, command = juce::ModifierKeys::commandModifier;
    list.enterFocus();
    list.setCurrent(3);
    r.key(juce::KeyPress::downKey, shift);
    r.key(juce::KeyPress::downKey, shift);
    CHECK(list.selection() == Rows{3, 4, 5});
    r.key(juce::KeyPress::upKey, shift);
    CHECK(list.selection() == Rows{3, 4});
    r.key(juce::KeyPress::downKey, command);     // moves without selecting
    r.key(juce::KeyPress::downKey, command);
    CHECK(list.selection() == Rows{3, 4});
    CHECK(list.current() == 6);
    r.key(juce::KeyPress::spaceKey, command);
    CHECK(list.selection() == Rows{3, 4, 6});
    r.key('A', command);
    CHECK(list.selection().size() == 10);
}

TEST_CASE("typing jumps to a name") {
    Rig r;
    auto& list = r.add<ListView>(100, 100, 200, 100);
    Files f(list);
    f.show({"Bass", "Kick 808", "Kick 909", "Snare", "主旋律", "Strings"});
    list.enterFocus();
    r.type("k");
    CHECK(list.current() == 1);
    r.type("ick 9");                             // a space inside of a name
    CHECK(list.current() == 2);
    r.run(1.2);
    r.type("s");
    CHECK(list.current() == 3);
    r.type("s");                                 // again: the next one
    CHECK(list.current() == 5);
    r.type("s");
    CHECK(list.current() == 3);
    r.run(1.2);
    r.type("主");
    CHECK(list.current() == 4);
    r.run(1.2);
    r.type("x");                                 // nothing: stays, but does not reach the shortcuts
    CHECK(list.current() == 4);
    CHECK(r.root.keys.empty());
    r.run(1.2);
    CHECK_FALSE(r.key(juce::KeyPress::spaceKey, 0, ' '));      // Space alone plays
    CHECK(r.root.keys.size() == 1);
    r.settle();
    CHECK(r.isIdle());

    list.typeToFind = false;
    CHECK_FALSE(r.key('K'));
}

TEST_CASE("keys in an empty list are for others") {
    Rig r;
    auto& list = r.add<ListView>(100, 100, 200, 100);
    Files f(list);
    list.emptyText = {"Nothing here", "空空如也"};
    list.enterFocus();
    CHECK_FALSE(r.key(juce::KeyPress::downKey));
    CHECK_FALSE(r.key('K'));
    r.click(list, 50, 50);
    CHECK(f.selected == 0);
    r.picture();
}

// ------------------------------------------------------------------------------------- many rows
TEST_CASE("a hundred thousand rows cost no more than ten") {
    Rig r;
    auto& list = r.add<ListView>(100, 100, 200, 230);
    Files f(list);
    f.show(many(100000));
    r.settle();
    f.asked = 0;
    r.picture();
    CHECK(f.asked < 20);
    list.reveal(99999, false);
    f.asked = 0;
    r.frame();
    r.picture();
    CHECK(f.asked < 50);
    // Far down the rows still sit where they belong.
    CHECK(list.rowArea(99999).bottom() == Approx(226.0f));
    CHECK(list.rowAtY(list.rowArea(99995).cy()) == 99995);
    r.click(list, 50, list.rowArea(99998).cy());
    CHECK(list.selection() == Rows{99998});
}

TEST_CASE("fewer rows than before") {
    Rig r;
    auto& list = r.add<ListView>(100, 100, 200, 100);
    Files f(list);
    f.show(many(50));
    list.multiSelect = true;
    list.setSelection({3, 40, 41, 40, -5, 900});
    CHECK(list.selection() == Rows{3, 40, 41});
    list.setCurrent(45);
    CHECK(list.selection() == Rows{45});
    list.setSelection({3, 40});
    r.settle();
    f.show(many(10));
    CHECK(list.selection() == Rows{3});
    CHECK(list.current() == 3);
    r.settle();
    CHECK(list.rowArea(9).bottom() <= 100.0f);
    f.show({});
    CHECK(list.selection().empty());
    CHECK(list.current() == -1);
    CHECK(f.selected == 0);                      // the owner knows
}

TEST_CASE("a list with a picture of its own") {
    Rig r;
    auto& list = r.add<ListView>(100, 100, 200, 100);
    list.setRowCount(3);
    list.setCurrent(1);
    r.settle();
    std::vector<float> chosen;
    list.paintRow = [&](Canvas& c, const ListView::RowPaint& p) {
        chosen.push_back(p.chosen);
        ListRow row;
        row.text = "Row";
        list.drawRow(c, p, row);
    };
    r.picture();
    CHECK(chosen == std::vector<float>{0.0f, 1.0f, 0.0f});
}

// ------------------------------------------------------------------------------------------- tree
TEST_CASE("folders open and close") {
    Rig r;
    auto& tree = r.add<TreeView>(100, 100, 200, 300);
    Library lib(tree);
    CHECK(lib.shown() == "Drums Bass Pads");
    CHECK(lib.asked == 1);                       // looks into a folder only when it is opened
    r.click(tree, 80, middle(0));
    CHECK(lib.shown() == "Drums Drums/Kick Drums/Snare Bass Pads");
    CHECK(lib.asked == 2);
    CHECK(tree.selectedKeys() == Keys{"Drums"});
    r.settle();
    r.click(tree, 80, middle(1));
    CHECK(tree.rowCount() == 7);
    tree.setCurrentKey("Bass");
    CHECK(tree.current() == 5);
    tree.setOpen("Drums", false);
    CHECK(lib.shown() == "Drums Bass Pads");
    CHECK(tree.selectedKeys() == Keys{"Bass"});  // the selection went with its row
    CHECK(tree.current() == 1);
    tree.setOpen("Drums", true);
    CHECK(tree.rowCount() == 7);                 // Kick is still open inside
    CHECK(tree.openFolders() == Keys{"Drums", "Drums/Kick"});
    r.settle();
    CHECK(r.isIdle());
}

TEST_CASE("closing a folder around the selection") {
    Rig r;
    auto& tree = r.add<TreeView>(100, 100, 200, 300);
    Library lib(tree);
    tree.setOpenFolders({"Drums", "Drums/Kick"});
    tree.setCurrentKey("Drums/Kick/909");
    tree.setOpen("Drums", false);
    CHECK(tree.selectedKeys() == Keys{"Drums"});
    CHECK(tree.current() == 0);
}

TEST_CASE("a tree from the keyboard") {
    Rig r;
    auto& tree = r.add<TreeView>(100, 100, 200, 300);
    Library lib(tree);
    Keys opened;
    tree.onActivate = [&](int row) { opened.push_back(tree.itemAt(row).key); };
    tree.enterFocus();
    r.key(juce::KeyPress::downKey);
    r.key(juce::KeyPress::rightKey);             // opens
    CHECK(tree.isOpen("Drums"));
    CHECK(tree.current() == 0);
    r.key(juce::KeyPress::rightKey);             // goes in
    CHECK(tree.current() == 1);
    r.key(juce::KeyPress::returnKey);            // Enter on a folder: opens
    CHECK(tree.isOpen("Drums/Kick"));
    r.key(juce::KeyPress::rightKey);
    r.key(juce::KeyPress::returnKey);
    CHECK(opened == Keys{"Drums/Kick/808"});
    r.key(juce::KeyPress::leftKey);              // to the folder around it
    CHECK(tree.current() == 1);
    r.key(juce::KeyPress::leftKey);
    CHECK_FALSE(tree.isOpen("Drums/Kick"));
    r.key(juce::KeyPress::leftKey);
    r.key(juce::KeyPress::leftKey);
    CHECK_FALSE(tree.isOpen("Drums"));
    r.key(juce::KeyPress::leftKey);              // nothing further out
    CHECK(tree.current() == 0);
    r.key(juce::KeyPress::endKey);
    r.key(juce::KeyPress::rightKey);             // an empty folder
    r.key(juce::KeyPress::rightKey);
    CHECK(tree.itemAt(tree.current()).key == "Pads");
}

TEST_CASE("reloading keeps what the user sees") {
    Rig r;
    auto& tree = r.add<TreeView>(100, 100, 200, 300);
    Library lib(tree);
    tree.setOpenFolders({"Drums"});
    tree.setCurrentKey("Drums/Snare");
    int selected = 0;
    tree.onSelect = [&] { ++selected; };
    lib.content[""] = {"Ambience", "Drums", "Bass"};
    lib.content["Drums"] = {"Drums/Clap", "Drums/Kick", "Drums/Snare"};
    tree.reload();
    CHECK(lib.shown() == "Ambience Drums Drums/Clap Drums/Kick Drums/Snare Bass");
    CHECK(tree.selectedKeys() == Keys{"Drums/Snare"});
    CHECK(tree.current() == 4);
    lib.content["Drums"] = {"Drums/Clap"};
    tree.reload();
    CHECK(tree.selectedKeys().empty());
    CHECK(selected == 0);
}

TEST_CASE("a double click on a folder is not two") {
    Rig r;
    auto& tree = r.add<TreeView>(100, 100, 200, 300);
    Library lib(tree);
    int activated = 0;
    tree.onActivate = [&](int) { ++activated; };
    r.click(tree, 80, middle(0), {}, 2);
    CHECK(tree.isOpen("Drums"));
    CHECK(activated == 0);
    r.click(tree, 80, middle(3), {}, 2);
    CHECK(activated == 1);
}

TEST_CASE("folders that contain themselves come to an end") {
    Rig r;
    auto& tree = r.add<TreeView>(100, 100, 200, 300);
    tree.childrenOf = [](const std::string&) {
        TreeItem item;
        item.key = "loop";
        item.row.text = "Loop";
        item.folder = true;
        return std::vector<TreeItem>{item};
    };
    tree.setOpenFolders({"loop"});
    CHECK(tree.rowCount() < 100);
    r.settle();
}

TEST_CASE("opening is drawn in every phase") {
    Rig r;
    auto& tree = r.add<TreeView>(100, 100, 200, 120);
    Library lib(tree);
    for (int i = 0; i < 40; ++i) lib.content["Drums"].push_back("Drums/" + std::to_string(i));
    r.settle();
    for (const bool open : {true, false, true}) {
        tree.setOpen("Drums", open);
        for (int i = 0; i < 14; ++i) {
            r.frame();
            r.picture();
        }
    }
    r.settle();
    CHECK(tree.rowCount() == 45);
}
