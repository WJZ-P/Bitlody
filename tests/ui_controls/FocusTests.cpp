#include "Rig.h"

#include <string>
#include <utility>
#include <vector>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

ParamSpec mix() { return ParamSpec::percent("mix", "Mix", "混合", 30.0); }

// A dialog: keeps Tab inside.
class Panel final : public View {
public:
    explicit Panel(UiContext& context) : View(context), first(context), second(context, {"OK", "好"}) {
        setFocusContainerType(FocusContainerType::keyboardFocusContainer);
        addAndMakeVisible(first);
        addAndMakeVisible(second);
        first.setBounds(10, 10, 100, 26);
        second.setBounds(10, 50, 100, 26);
    }
    bool keyPressed(const juce::KeyPress& key) override {
        if (key.isKeyCode(juce::KeyPress::escapeKey)) ++closed;
        return key.isKeyCode(juce::KeyPress::escapeKey);
    }
    TextField first;
    Button second;
    int closed = 0;
};

const int kShiftKey = juce::ModifierKeys::shiftModifier;

}  // namespace

TEST_CASE("Tab goes through the controls and around") {
    Rig r;
    auto& a = r.add<Knob>(10, 10, 48, 50, mix());
    r.add<LedMeter>(70, 10, 12, 50);             // nothing to do there
    auto& hidden = r.add<Button>(100, 10, 60, 26, Caption{"Hidden"});
    hidden.setVisible(false);
    auto& off = r.add<Button>(100, 10, 60, 26, Caption{"Off"});
    off.setEnabled(false);
    auto& b = r.add<Button>(200, 10, 60, 26, Caption{"B"});
    auto& c = r.add<TextField>(300, 10, 100, 26);
    CHECK(moveFocus(r.root, nullptr, true));
    CHECK(a.hasFocus());
    CHECK(r.key(juce::KeyPress::tabKey));
    CHECK(b.hasFocus());
    r.key(juce::KeyPress::tabKey);
    CHECK(c.hasFocus());
    r.key(juce::KeyPress::tabKey);
    CHECK(a.hasFocus());
    r.key(juce::KeyPress::tabKey, kShiftKey);
    CHECK(c.hasFocus());
    r.key(juce::KeyPress::tabKey, kShiftKey);
    CHECK(b.hasFocus());
    r.settle();
    CHECK(r.isIdle());                           // the ring stays without costing anything
}

TEST_CASE("Tab stays inside of a dialog, and Esc belongs to it") {
    Rig r;
    r.add<Knob>(10, 10, 48, 50, mix());
    auto& p = r.add<Panel>(100, 100, 200, 100);
    p.first.startTyping();
    r.key(juce::KeyPress::tabKey);
    CHECK(p.second.hasFocus());
    r.key(juce::KeyPress::tabKey);
    CHECK(p.first.hasFocus());
    CHECK(r.key(juce::KeyPress::escapeKey));
    CHECK(p.closed == 1);
    r.key(juce::KeyPress::tabKey);
    CHECK(r.key(juce::KeyPress::escapeKey));
    CHECK(p.closed == 2);
}

TEST_CASE("Tab commits a field and selects the next") {
    Rig r;
    auto& a = r.add<TextField>(10, 10, 100, 26);
    auto& b = r.add<TextField>(10, 50, 100, 26);
    b.setText("next");
    std::vector<std::string> commits;
    a.onCommit = [&](const std::string& t) { commits.push_back(t); };
    a.startTyping();
    r.type("one");
    r.key(juce::KeyPress::tabKey);
    CHECK(commits == std::vector<std::string>{"one"});
    CHECK(b.hasFocus());
    CHECK(b.selection() == std::pair{0, 4});
    CHECK(a.text() == "one");
}

TEST_CASE("the keyboard goes back to where it was") {
    Rig r;
    auto& panel = r.add<View>(0, 0, 300, 300);   // the piano roll, say
    panel.takeFocus();
    auto& f = r.add<TextField>(400, 10, 100, 26);
    r.click(f);
    CHECK(f.hasFocus());
    r.key(juce::KeyPress::escapeKey);
    CHECK(panel.hasFocus());

    f.startTyping();
    r.key(juce::KeyPress::tabKey);               // along a chain, and still back to the panel
    r.key(juce::KeyPress::escapeKey);
    CHECK(panel.hasFocus());

    f.startTyping();
    panel.setVisible(false);                     // not there any more
    r.key(juce::KeyPress::escapeKey);
    CHECK_FALSE(f.hasFocus());
    CHECK_FALSE(panel.hasFocus());
}

TEST_CASE("clicking a button leaves the keyboard alone") {
    Rig r;
    auto& panel = r.add<View>(0, 0, 300, 300);
    panel.takeFocus();
    r.click(r.add<Button>(400, 10, 60, 26, Caption{"B"}));
    r.click(r.add<Switch>(400, 50, 60, 26));
    auto& k = r.add<Knob>(400, 100, 48, 50, mix());
    r.press(k, 24, 20);
    r.drag(k, 24, 0);
    r.release(k, 24, 0);
    CHECK(panel.hasFocus());
    auto& list = r.add<ListView>(500, 10, 100, 100);
    list.setRowCount(3);
    r.click(list, 50, 15);
    CHECK(list.hasFocus());                      // lists are for the keyboard
}

TEST_CASE("Tab into a list begins with its first row") {
    Rig r;
    auto& list = r.add<ListView>(500, 10, 100, 100);
    list.rowAt = [](int i) {
        ListRow row;
        row.text = "Row";
        row.header = i == 0;
        return row;
    };
    list.setRowCount(3);
    CHECK(moveFocus(r.root, nullptr, true));
    CHECK(list.current() == 1);
}

TEST_CASE("nothing to go to") {
    Rig r;
    CHECK_FALSE(moveFocus(r.root, nullptr, true));
    auto& only = r.add<Button>(10, 10, 60, 26, Caption{"Only"});
    CHECK(moveFocus(r.root, nullptr, false));
    CHECK(only.hasFocus());
    CHECK(r.key(juce::KeyPress::tabKey));
    CHECK(only.hasFocus());
}
