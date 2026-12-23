// Callbacks may delete the control that calls them: a command rebuilds the panel, a click closes the
// dialog. Nothing may touch the control afterwards. (Run with the address sanitizer to be sure.)
#include "Rig.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

// A control that dies in its own callback.
struct Trap {
    template <class V, class... Args>
    V& set(int w, int h, Args&&... args) {
        auto& v = r.add<V>(100, 100, w, h, std::forward<Args>(args)...);
        view = &v;
        return v;
    }
    void spring() {
        ++sprung;
        REQUIRE(view != nullptr);
        r.remove(*view);
        view = nullptr;
    }
    // What may still come after the click that deleted it.
    void rest() {
        r.input.drag(130, 130);
        r.input.release(130, 130);
        r.input.move(120, 110);
        r.input.wheel(120, 110, 0.0f, 0.4f);
        r.input.wheel(120, 110, 0.0f, 0.4f, kAlt);
        r.key(juce::KeyPress::returnKey);
        r.settle();
    }
    Rig r;
    View* view = nullptr;
    int sprung = 0;
};

ParamSpec mix() { return ParamSpec::percent("mix", "Mix", "混合", 30.0); }

}  // namespace

TEST_CASE("buttons and switches die when clicked") {
    for (int way = 0; way < 6; ++way) {
        Trap t;
        auto& b = t.set<Button>(80, 26, Caption{"Close"});
        if (way == 1) b.fireOnPress = true;
        if (way == 2) b.repeats = true;
        if (way == 3) {
            b.toggles = true;
            b.onToggle = [&](bool) { t.spring(); };
            b.onClick = [] { FAIL("the button is gone"); };
        } else if (way == 4) {
            b.onMenu = [&](float, float) { t.spring(); };
        } else {
            b.onClick = [&] { t.spring(); };
        }
        if (way == 5) {
            b.enterFocus();
            t.r.key(juce::KeyPress::spaceKey);
        } else {
            t.r.input.press(120, 110, way == 4 ? kRight : juce::ModifierKeys());
            t.r.run(0.1);
            t.r.input.release(120, 110);
        }
        INFO("way " << way);
        CHECK(t.sprung == 1);
        t.rest();
    }
    {
        Trap t;
        t.set<TogglePill>(20, 20, "M", &Theme::mute).onToggle = [&](bool) { t.spring(); };
        t.r.input.press(110, 110);
        t.rest();
        CHECK(t.sprung == 1);
    }
    {
        Trap t;
        t.set<Switch>(60, 20).onToggle = [&](bool) { t.spring(); };
        t.r.input.press(110, 110);
        t.rest();
        CHECK(t.sprung == 1);
    }
    {
        Trap t;
        t.set<LedDot>(20, 20).onToggle = [&](bool) { t.spring(); };
        t.r.input.press(110, 110);
        t.rest();
        CHECK(t.sprung == 1);
    }
    for (const bool cross : {false, true}) {
        Trap t;
        auto& c = t.set<Chip>(90, 22, Caption{"Bass"});
        c.toggles = !cross;
        c.onToggle = [&](bool) { t.spring(); };
        c.onRemove = [&] { t.spring(); };
        t.r.input.click(cross ? 182.0f : 120.0f, 111);
        t.rest();
        CHECK(t.sprung == 1);
    }
}

TEST_CASE("a button that is held while it repeats") {
    Trap t;
    auto& b = t.set<Button>(80, 26, Caption{"+"});
    b.repeats = true;
    int count = 0;
    b.onClick = [&] { if (++count == 4) t.spring(); };
    t.r.input.press(120, 110);
    t.r.run(2.0);
    CHECK(count == 4);
    CHECK(t.sprung == 1);
    t.rest();
}

TEST_CASE("choices die with the choice") {
    {
        Trap t;
        t.set<Segmented>(200, 26, std::vector<Segmented::Item>{{"a", "", {"A"}}, {"b", "", {"B"}}}).onChange = [&](int) { t.spring(); };
        t.r.input.press(250, 110);
        t.rest();
        CHECK(t.sprung == 1);
    }
    {
        Trap t;
        t.set<Tabs>(200, 26, std::vector<Segmented::Item>{{"a", "", {"A"}}, {"b", "", {"B"}}}).onChange = [&](int) { t.spring(); };
        t.view->takeFocus();
        t.r.key(juce::KeyPress::rightKey);
        t.rest();
        CHECK(t.sprung == 1);
    }
    for (int way = 0; way < 3; ++way) {
        Trap t;
        auto& d = t.set<Dropdown>(100, 26, std::vector<Dropdown::Option>{{{"One"}}, {{"Two"}}});
        d.onChange = [&](int) { t.spring(); };
        d.wheelChanges = true;
        if (way == 0) {
            t.r.click(d);
            t.r.overlay.choose("Two");
        } else if (way == 1) {
            t.r.wheel(d, 50, 13, -1.0f);
        } else {
            d.enterFocus();
            t.r.key(juce::KeyPress::downKey);
        }
        INFO("way " << way);
        CHECK(t.sprung == 1);
        t.rest();
    }
    Trap t;                                      // the menu is still open when the dropdown goes
    auto& d = t.set<Dropdown>(100, 26, std::vector<Dropdown::Option>{{{"One"}}, {{"Two"}}});
    d.onChange = [](int) { FAIL("the dropdown is gone"); };
    t.r.click(d);
    t.spring();
    t.r.overlay.choose("Two");
    t.rest();
}

TEST_CASE("values die at every moment of a gesture") {
    for (int moment = 0; moment < 3; ++moment)
        for (int way = 0; way < 7; ++way) {
            Trap t;
            auto& k = t.set<Knob>(48, 50, mix());
            const auto when = [&](int m) { if (m == moment) t.spring(); };
            k.onBegin = [&, when] { when(0); };
            k.onChange = [&, when](double) { when(1); };
            k.onEnd = [&, when] { when(2); };
            switch (way) {
                case 0:
                    t.r.input.press(124, 120);
                    t.r.input.drag(124, 100);
                    t.r.input.drag(124, 90);
                    t.r.input.release(124, 90);
                    break;
                case 1: t.r.input.wheel(124, 120, 0.0f, 0.47f, kAlt); t.r.run(1.0); break;
                case 2: k.setValue(80.0); t.r.input.click(124, 120, {}, 2); break;
                case 3: k.setValue(80.0); t.r.input.click(124, 120, kAlt); break;
                case 4: k.enterFocus(); t.r.key(juce::KeyPress::upKey); t.r.run(1.0); break;
                case 5: k.enterFocus(); t.r.key(juce::KeyPress::endKey); break;
                case 6: k.typeValue(); t.r.type("77"); t.r.key(juce::KeyPress::returnKey); break;
                default: break;
            }
            INFO("moment " << moment << ", way " << way);
            CHECK(t.sprung == 1);
            t.r.overlay.close();
            t.rest();
        }
}

TEST_CASE("another control is deleted by the end of a gesture") {
    // Turning the wheel over b ends the gesture of a, and that rebuilds everything.
    Rig r;
    auto& a = r.add<Knob>(100, 100, 48, 50, mix());
    auto& b = r.add<Knob>(200, 100, 48, 50, mix());
    a.onEnd = [&] { r.remove(b); };
    b.onChange = [](double) { FAIL("gone"); };
    r.wheel(a, 24, 20, 1.0f, kAlt);
    r.wheel(b, 24, 20, 1.0f, kAlt);
    CHECK(r.views.size() == 1);
    r.settle();
}

TEST_CASE("number fields die while they are typed into") {
    for (int way = 0; way < 4; ++way) {
        Trap t;
        auto& n = t.set<NumberField>(100, 26, mix());
        n.id = "n";
        if (way != 3) n.onChange = [&](double) { t.spring(); };
        n.typeValue();
        t.r.type("77");
        if (way == 0) t.r.key(juce::KeyPress::returnKey);
        else if (way == 1) t.r.key(juce::KeyPress::tabKey);
        else if (way == 2) t.r.click(t.r.add<Button>(400, 100, 60, 26, Caption{"B"}));
        else t.spring();                         // with the editor open
        t.r.run(0.2);
        INFO("way " << way);
        CHECK(t.sprung == 1);
        t.rest();
    }
}

TEST_CASE("text fields die at every callback") {
    for (int way = 0; way < 8; ++way) {
        Trap t;
        auto& f = t.set<TextField>(150, 26);
        f.setText("old");
        auto& other = t.r.add<Button>(400, 100, 60, 26, Caption{"B"});
        if (way == 0) f.onChange = [&](const std::string&) { t.spring(); };
        else if (way <= 4) f.onCommit = [&](const std::string&) { t.spring(); };
        else if (way == 5) f.onCancel = [&] { t.spring(); };
        else if (way == 6) f.onKey = [&](const juce::KeyPress&) { t.spring(); return false; };
        else f.onChange = [&](const std::string& s) { if (s == "old") t.spring(); };
        f.startTyping();
        t.r.type("x");
        if (way == 1) t.r.key(juce::KeyPress::returnKey);
        if (way == 2) t.r.key('S', juce::ModifierKeys::commandModifier);
        if (way == 3) t.r.click(other);
        if (way == 4) t.r.key(juce::KeyPress::tabKey);
        if (way == 5 || way == 7) t.r.key(juce::KeyPress::escapeKey);
        t.r.run(0.2);
        INFO("way " << way);
        CHECK(t.sprung == 1);
        t.rest();
    }
    Trap t;                                      // by what an input method sends
    auto& f = t.set<TextField>(150, 26);
    f.startTyping();
    f.onChange = [&](const std::string&) { t.spring(); };
    t.r.input.type("你好");
    CHECK(t.sprung == 1);
    t.rest();
}

TEST_CASE("the button that is being clicked goes when the text is committed") {
    // The commit happens inside of the mouse event of the button.
    Rig r;
    auto& f = r.add<TextField>(100, 100, 100, 26);
    auto& b = r.add<Button>(300, 100, 60, 26, Caption{"Apply"});
    auto& knob = r.add<Knob>(400, 100, 48, 50, mix());
    auto& list = r.add<ListView>(500, 100, 100, 100);
    list.setRowCount(3);
    b.onClick = [] { FAIL("gone"); };
    char letter = 'a';
    for (View* victim : std::vector<View*>{&b, &knob, &list}) {
        f.onCommit = [&](const std::string&) { r.remove(*victim); };
        f.startTyping();
        r.type(std::string(1, letter++));
        const auto at = victim->getBounds().getTopLeft().toFloat() + juce::Point<float>(20.0f, 15.0f);
        r.input.click(at.x, at.y);
        r.run(0.1);
    }
    CHECK(r.views.size() == 1);
    r.settle();
}

TEST_CASE("search fields and areas") {
    for (int way = 0; way < 3; ++way) {
        Trap t;
        if (way == 2) {
            auto& a = t.set<TextArea>(200, 80);
            a.returnCommits = true;
            a.onCommit = [&](const std::string&) { t.spring(); };
            a.startTyping();
            t.r.type("hi");
            t.r.key(juce::KeyPress::returnKey);
        } else {
            auto& s = t.set<SearchField>(200, 26);
            s.startTyping();
            t.r.type("x");
            t.r.settle();
            s.onChange = [&](const std::string&) { t.spring(); };
            if (way == 0) t.r.key(juce::KeyPress::escapeKey);
            else t.r.click(s, 200 - 13, 13);
        }
        INFO("way " << way);
        CHECK(t.sprung == 1);
        t.rest();
    }
}

TEST_CASE("menus outlive what opened them") {
    Trap t;
    auto& f = t.set<TextField>(150, 26);
    f.setText("text");
    t.r.click(f, 20, 13, kRight);
    t.spring();
    t.r.overlay.choose("Select all");

    Trap u;
    u.set<Knob>(48, 50, mix());
    u.r.input.click(124, 120, kRight);
    u.spring();
    u.r.overlay.choose("Type a value…");
    CHECK(u.r.overlay.popup == nullptr);

    Trap v;                                      // the owner adds items, and is gone after that
    auto& k = v.set<Knob>(48, 50, mix());
    k.onMenuItems = [&](std::vector<MenuItem>&) { v.spring(); };
    v.r.input.click(124, 120, kRight);
    CHECK(v.sprung == 1);
    v.rest();
}

TEST_CASE("lists die at every callback") {
    for (int way = 0; way < 7; ++way) {
        Trap t;
        auto& list = t.set<ListView>(150, 100);
        list.rowAt = [](int i) {
            ListRow row;
            row.text = "Row " + std::to_string(i);
            row.trailing = "star";
            return row;
        };
        list.multiSelect = true;
        list.setRowCount(5);
        if (way <= 1) list.onSelect = [&] { t.spring(); };
        if (way == 2 || way == 3) list.onActivate = [&](int) { t.spring(); };
        if (way == 4) list.onTrailing = [&](int) { t.spring(); };
        if (way == 5) list.onRowMenu = [&](int, float, float) { t.spring(); };
        if (way == 6) list.dragItem = [&](int) { t.spring(); return std::optional<DragItem>(DragItem{}); };
        switch (way) {
            case 0: t.r.input.click(150, 115); break;
            case 1: list.enterFocus(); t.r.key(juce::KeyPress::downKey); break;
            case 2: t.r.input.click(150, 115, {}, 2); break;
            case 3: list.setCurrent(1); list.enterFocus(); t.r.key(juce::KeyPress::returnKey); break;
            case 4: t.r.input.click(232, 115); break;
            case 5: t.r.input.click(150, 115, kRight); break;
            case 6:
                t.r.input.press(150, 115);
                t.r.input.drag(160, 150);
                t.r.input.drag(170, 160);
                t.r.input.release(170, 160);
                break;
            default: break;
        }
        INFO("way " << way);
        CHECK(t.sprung == 1);
        t.rest();
    }
}

TEST_CASE("a list that is refilled by its own selection") {
    Rig r;
    auto& tree = r.add<TreeView>(100, 100, 200, 200);
    int items = 5;
    tree.childrenOf = [&](const std::string& folder) {
        std::vector<TreeItem> out;
        if (!folder.empty()) return out;
        for (int i = 0; i < items; ++i) {
            TreeItem item;
            item.key = std::to_string(i);
            item.row.text = item.key;
            item.folder = true;
            out.push_back(std::move(item));
        }
        return out;
    };
    tree.reload();
    tree.onSelect = [&] {
        items = 2;
        tree.reload();
    };
    r.click(tree, 50, 100);                      // the fifth row, which is gone after that
    CHECK(tree.rowCount() == 2);
    r.click(tree, 50, 100, kRight);
    r.settle();
}

TEST_CASE("pictures die while they are edited") {
    for (int way = 0; way < 6; ++way) {
        Trap t;
        auto& c = t.set<CurveDisplay>(212, 110);
        c.setNodes({{0.5f, 0.5f, "1"}});
        const auto die = [&](int) { t.spring(); };
        if (way == 0) c.onNodeBegin = die;
        if (way == 1) c.onNodeDrag = [&](int, float, float) { t.spring(); };
        if (way == 2) c.onNodeEnd = die;
        if (way == 3) c.onNodeReset = die;
        if (way == 4) c.onBackground = [&](float, float) { t.spring(); };
        if (way == 5) c.onNodeWheel = [&](int, float) { t.spring(); };
        const float x = way == 4 ? 130.0f : 206.0f, y = 155.0f;
        if (way == 5) {
            t.r.input.move(x, y);
            t.r.input.wheel(x, y, 0.0f, 0.47f);
            t.r.input.wheel(x, y, 0.0f, 0.47f, kAlt);
        } else if (way >= 3) {
            t.r.input.click(x, y, {}, 2);
        } else {
            t.r.input.press(x, y);
            t.r.input.drag(x + 10.0f, y);
            t.r.input.drag(x + 20.0f, y);
            t.r.input.release(x + 20.0f, y);
        }
        INFO("way " << way);
        CHECK(t.sprung == 1);
        t.rest();
    }
    Trap t;
    t.set<WaveformDisplay>(200, 60).onSeek = [&](float) { t.spring(); };
    t.r.input.press(150, 120);
    t.rest();
    CHECK(t.sprung == 1);
}

TEST_CASE("piano keys die with the note") {
    for (int way = 0; way < 4; ++way) {
        Trap t;
        auto& k = t.set<PianoKeys>(160, 100, false);
        if (way == 0) k.onNoteOn = [&](int, int) { t.spring(); };
        else k.onNoteOff = [&](int) { t.spring(); };
        t.r.input.press(110, 190);
        if (way == 1) t.r.input.release(110, 190);
        if (way == 2) t.r.input.drag(150, 190);  // to the next key
        if (way == 3) k.setVisible(false);
        INFO("way " << way);
        CHECK(t.sprung == 1);
        t.rest();
    }
    Rig r;                                       // no calls from the destructor
    auto& k = r.add<PianoKeys>(100, 100, 160, 100, false);
    k.onNoteOff = [](int) { FAIL("the owner may be gone as well"); };
    r.press(k, 10, 90);
    r.remove(k);
    r.settle();
}

TEST_CASE("splitters") {
    for (int way = 0; way < 4; ++way) {
        Trap t;
        auto& s = t.set<Splitter>(8, 200, true);
        if (way == 0) s.onBegin = [&] { t.spring(); };
        if (way == 1) s.onDrag = [&](float) { t.spring(); };
        if (way == 2) s.onEnd = [&] { t.spring(); };
        if (way == 3) s.onReset = [&] { t.spring(); };
        if (way == 3) {
            t.r.input.click(104, 150, {}, 2);
        } else {
            t.r.input.press(104, 150);
            t.r.input.drag(120, 150);
            t.r.input.release(120, 150);
        }
        INFO("way " << way);
        CHECK(t.sprung == 1);
        t.rest();
    }
}

TEST_CASE("everything can go at any time") {
    // In the middle of a press, of a glide, of a menu: only the destructors matter here.
    Rig r;
    ScopeBuffer sound;
    const auto die = [&](View& v) {
        r.frame();
        r.input.press(static_cast<float>(v.getX()) + 12.0f, static_cast<float>(v.getY()) + 12.0f);
        r.input.drag(static_cast<float>(v.getX()) + 20.0f, static_cast<float>(v.getY()) + 30.0f);
        r.frame();
        r.remove(v);
        r.input.release(120, 120);
        r.run(0.05);
    };
    die(r.add<Knob>(100, 100, 48, 50, mix()));
    die(r.add<Fader>(100, 100, 48, 150, *mixerParam("volume")));
    die(r.add<Slider>(100, 100, 100, 20, *mixerParam("pan")));
    die(r.add<NumberField>(100, 100, 100, 26, mix()));
    die(r.add<TextArea>(100, 100, 100, 50));
    die(r.add<SearchField>(100, 100, 100, 26));
    die(r.add<PianoKeys>(100, 100, 60, 200, true));
    die(r.add<LedMeter>(100, 100, 12, 100));
    die(r.add<ScopeDisplay>(100, 100, 100, 50, &sound));
    die(r.add<SpectrumDisplay>(100, 100, 100, 50, &sound));
    auto& page = r.add<ScrollView>(100, 100, 200, 100);
    auto sheet = std::make_unique<View>(r.ui);
    sheet->setSize(200, 1000);
    auto field = std::make_unique<TextField>(r.ui);
    field->setBounds(0, 0, 100, 26);
    sheet->addAndMakeVisible(*field);
    page.setContent(std::move(sheet));
    field->startTyping();
    page.setContent(nullptr);                    // the field outlives its page
    r.run(0.1);
    die(page);
    CHECK(r.views.empty());
}
