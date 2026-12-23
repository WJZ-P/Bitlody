#include "Rig.h"

#include <string>
#include <vector>

using namespace bitlody;
using namespace bitlody::testing;

// ----------------------------------------------------------------------------------------- button
TEST_CASE("a button fires when it is let go inside") {
    Rig r;
    auto& b = r.add<Button>(10, 10, 80, 28, Caption{"Export", "导出"}, "export");
    int clicks = 0;
    b.onClick = [&] { ++clicks; };

    r.press(b, 10, 10);
    CHECK(clicks == 0);
    r.release(b, 12, 12);
    CHECK(clicks == 1);

    r.press(b, 10, 10);                          // changed my mind
    r.drag(b, 10, 90);
    r.release(b, 10, 90);
    CHECK(clicks == 1);

    r.press(b, 10, 10);                          // out and in again
    r.drag(b, 10, 90);
    r.drag(b, 11, 11);
    r.release(b, 11, 11);
    CHECK(clicks == 2);

    r.click(b, 10, 10, kRight);
    CHECK(clicks == 2);
    b.setEnabled(false);
    r.click(b);
    b.click();
    CHECK(clicks == 2);
}

TEST_CASE("a transport button fires when it goes down") {
    Rig r;
    auto& b = r.add<IconButton>(10, 10, 36, 36, "play.fill", Caption{"Play", "播放"});
    int clicks = 0;
    b.fireOnPress = true;
    b.onClick = [&] { ++clicks; };
    r.press(b, 5, 5, kCommand);
    CHECK(clicks == 1);
    CHECK(b.clickMods.isCommandDown());
    r.release(b, 5, 5);
    CHECK(clicks == 1);
}

TEST_CASE("a toggle shows its state first and then tells") {
    Rig r;
    auto& b = r.add<Button>(10, 10, 80, 28, Caption{"Snap", "吸附"}, "magnet-straight", Button::Look::flat);
    std::vector<std::string> log;
    b.toggles = true;
    b.onToggle = [&](bool on) { log.push_back(on && b.isOn() ? "on" : !on && !b.isOn() ? "off" : "wrong"); };
    b.onClick = [&] { log.push_back("click"); };
    r.click(b);
    r.click(b);
    CHECK(log == std::vector<std::string>{"on", "click", "off", "click"});

    b.setOn(true);
    CHECK(b.isOn());
    CHECK(log.size() == 4);                      // it was told, it does not tell
}

TEST_CASE("a stepper repeats while it is held") {
    Rig r;
    auto& b = r.add<Button>(10, 10, 40, 28, Caption{"+"});
    int clicks = 0;
    b.repeats = true;
    b.onClick = [&] { ++clicks; };
    r.press(b, 10, 10);
    CHECK(clicks == 1);                          // at once
    r.run(0.3);
    CHECK(clicks == 1);                          // a normal click must not count twice
    r.run(0.7);
    const int held = clicks;
    CHECK(held > 5);

    r.drag(b, 200, 10);                          // beside it nothing happens
    r.run(0.3);
    CHECK(clicks == held);
    r.drag(b, 10, 10);
    r.run(0.3);
    CHECK(clicks > held);

    const int before = clicks;
    b.setEnabled(false);                         // the end of the range was reached
    r.run(0.3);
    CHECK(clicks == before);
    b.setEnabled(true);
    r.release(b, 10, 10);
    r.run(0.3);
    CHECK(clicks == before);
}

TEST_CASE("buttons can be used from the keyboard") {
    Rig r;
    auto& b = r.add<Button>(10, 10, 80, 28, Caption{"OK"});
    int clicks = 0;
    b.onClick = [&] { ++clicks; };
    b.enterFocus();
    CHECK(r.key(juce::KeyPress::returnKey));
    CHECK(r.key(juce::KeyPress::spaceKey, 0, ' '));
    CHECK(clicks == 2);
    CHECK_FALSE(r.key(juce::KeyPress::returnKey, juce::ModifierKeys::commandModifier));
    CHECK_FALSE(r.key('S', juce::ModifierKeys::commandModifier));                       // goes on to the window
    CHECK(r.root.keys.size() == 2);
    CHECK(clicks == 2);
}

TEST_CASE("clicking a button leaves the keyboard where it is") {
    Rig r;
    auto& b = r.add<Button>(10, 10, 80, 28, Caption{"OK"});
    r.root.takeFocus();
    r.click(b);
    CHECK(r.root.hasFocus());
}

TEST_CASE("a right click asks for a menu") {
    Rig r;
    auto& b = r.add<Button>(10, 10, 80, 28, Caption{"OK"});
    float x = 0, y = 0;
    b.onMenu = [&](float mx, float my) {
        x = mx;
        y = my;
    };
    r.click(b, 20, 9, kRight);
    CHECK(x == 20.0f);
    CHECK(y == 9.0f);
}

TEST_CASE("texts follow the language") {
    Rig r;
    auto& b = r.add<Button>(10, 10, 80, 28, Caption{"Export", "导出"});
    auto& icon = r.add<IconButton>(10, 50, 30, 30, "repeat", Caption{"Loop\tL", "循环\tL"});
    r.settle();
    CHECK(b.hintText() == "Export");
    CHECK(icon.tooltip == "Loop\tL");
    const int english = b.idealWidth();

    r.ui.chinese = true;
    r.ui.requestFrame();
    r.settle();
    CHECK(b.hintText() == "导出");
    CHECK(icon.tooltip == "循环\tL");
    CHECK(b.idealWidth() != english);

    icon.tooltip = "Something else";             // written by hand: left alone from now on
    r.ui.chinese = false;
    r.ui.requestFrame();
    r.settle();
    CHECK(icon.tooltip == "Something else");
}

TEST_CASE("a changed text changes the width that is needed") {
    Rig r;
    auto& b = r.add<Button>(10, 10, 80, 28, Caption{"A"});
    const int before = b.idealWidth();
    b.setText({"A much longer text"});
    CHECK(b.idealWidth() > before);
    b.setIcon("plus");
    CHECK(b.idealWidth() > before);
}

// ---------------------------------------------------------------------------------- small switches
TEST_CASE("pills, switches and lights act on press") {
    Rig r;
    std::vector<bool> told;
    const auto tell = [&](bool on) { told.push_back(on); };
    auto& pill = r.add<TogglePill>(10, 10, 17, 20, "M", &Theme::mute, Caption{"Mute", "静音"});
    pill.onToggle = tell;
    r.press(pill, 5, 1);                         // the drawn pill is 16 high, but everything counts
    CHECK(pill.isOn());
    CHECK(told == std::vector<bool>{true});
    r.release(pill, 5, 1);
    CHECK(told.size() == 1);
    CHECK(pill.hintText() == "Mute");

    auto& sw = r.add<Switch>(10, 40, 120, 22, Caption{"Follow", "跟随"});
    sw.onToggle = tell;
    r.click(sw, 100, 10);                        // on its label
    CHECK(sw.isOn());
    CHECK(sw.hintText() == "Follow · on");
    r.click(sw, 10, 10);
    CHECK_FALSE(sw.isOn());
    CHECK(told == std::vector<bool>{true, true, false});

    auto& led = r.add<LedDot>(10, 80, 20, 20);
    r.click(led);
    CHECK_FALSE(led.isOn());                     // only shows something
    led.onToggle = tell;
    r.click(led);
    CHECK(led.isOn());
    CHECK(told.size() == 4);

    for (Control* c : {static_cast<Control*>(&pill), static_cast<Control*>(&sw), static_cast<Control*>(&led)}) c->setEnabled(false);
    r.click(pill);
    r.click(sw);
    r.click(led);
    CHECK(told.size() == 4);
}

TEST_CASE("switching on sparkles, where the switch is") {
    Rig r;
    auto& sw = r.add<Switch>(100, 40, 200, 22);  // no label: drawn in the middle
    r.click(sw);
    CHECK(r.particles.sparkles == 1);
    CHECK(r.particles.lastX > 190.0f);
    CHECK(r.particles.lastX < 220.0f);
    r.click(sw);
    CHECK(r.particles.sparkles == 1);            // off is quiet
    r.ui.reducedMotion = true;
    r.click(sw);
    CHECK(r.particles.sparkles == 1);
}

// ------------------------------------------------------------------------------------- one of several
namespace {
std::vector<Segmented::Item> tools() { return {{"select", "cursor", {}, {"Select\tV", "选择\tV"}}, {"draw", "pencil-simple", {}, {"Draw\tB", "绘制\tB"}}, {"cut", "scissors", {}, {"Cut\tC", "切割\tC"}}}; }
}  // namespace

TEST_CASE("the tool selector") {
    Rig r;
    auto& s = r.add<Segmented>(10, 10, 96, 26, tools(), 1);
    std::vector<int> told;
    s.onChange = [&](int i) { told.push_back(i); };
    CHECK(s.index() == 1);

    const auto centre = [&](int i) { return s.itemArea(i).cx(); };
    r.press(s, centre(2), 13);
    CHECK(s.index() == 2);                       // on press
    r.release(s, centre(2), 13);
    r.click(s, centre(2), 13);                   // it is the one already
    r.click(s, centre(0), 1);                    // the very edge belongs to it, too
    CHECK(told == std::vector<int>{2, 0});

    r.hover(s, centre(1), 13);
    CHECK(s.tooltip == "Draw\tB");
    CHECK(s.hintText() == "Draw\tB");
    r.hover(s, centre(2), 13);
    CHECK(s.tooltip == "Cut\tC");

    s.setIndex(1);
    CHECK(told.size() == 2);
    s.setIndex(77);
    CHECK(s.index() == 2);
    s.setItems({{"a", "", {"A"}}});
    CHECK(s.index() == 0);
    s.setItems({});
    CHECK(s.index() == 0);
    r.click(s);
    r.settle();
    CHECK(told.size() == 2);
}

TEST_CASE("the items share the whole width") {
    Rig r;
    auto& s = r.add<Segmented>(10, 10, 200, 26, std::vector<Segmented::Item>{{"n", "", {"Notes"}}, {"v", "", {"Velocity"}}, {"p", "piano-roll"}});
    CHECK(s.itemArea(0).x == Catch::Approx(2.0f));
    CHECK(s.itemArea(0).right() == Catch::Approx(s.itemArea(1).x));
    CHECK(s.itemArea(2).right() == Catch::Approx(198.0f));
    CHECK(s.itemArea(1).w > s.itemArea(0).w);
    CHECK(s.idealWidth() > 100);
}

TEST_CASE("arrow keys go through the choices") {
    Rig r;
    auto& s = r.add<Segmented>(10, 10, 96, 26, tools(), 0);
    int told = -1;
    s.onChange = [&](int i) { told = i; };
    s.enterFocus();
    CHECK(r.key(juce::KeyPress::rightKey));
    CHECK(told == 1);
    r.key(juce::KeyPress::rightKey);
    r.key(juce::KeyPress::rightKey);             // stays at the end
    CHECK(s.index() == 2);
    r.key(juce::KeyPress::leftKey);
    CHECK(told == 1);
}

TEST_CASE("tabs are as wide as they need, or narrower when there is no room") {
    Rig r;
    const std::vector<Segmented::Item> items = {{"roll", "piano-roll", {"Piano roll", "钢琴卷帘"}}, {"steps", "grid-four", {"Steps", "步进"}}, {"ai", "sparkle", {"AI"}, {}, "3"}};
    auto& t = r.add<Tabs>(10, 10, 600, 26, items);
    CHECK(t.itemArea(2).right() == Catch::Approx(static_cast<float>(t.idealWidth())).margin(1.0));
    r.click(t, 500, 13);                         // beside them
    CHECK(t.index() == 0);
    r.click(t, t.itemArea(1).cx(), 13);
    CHECK(t.index() == 1);

    t.setSize(120, 26);
    CHECK(t.itemArea(2).right() == Catch::Approx(120.0f));
    r.settle();
}

// -------------------------------------------------------------------------------------- dropdown
TEST_CASE("a dropdown opens a menu with its options") {
    Rig r;
    auto& d = r.add<Dropdown>(10, 10, 110, 26, std::vector<Dropdown::Option>{{{"Sawtooth", "锯齿"}, "wave-sawtooth"}, {{"Square", "方波"}, "wave-square"}, {{"Sine", "正弦"}}}, 1);
    std::vector<int> told;
    d.onChange = [&](int i) { told.push_back(i); };
    r.press(d, 10, 10);                          // at once, as menus do
    REQUIRE(r.overlay.menu.size() == 3);
    CHECK(r.overlay.menu[1].checked);
    CHECK_FALSE(r.overlay.menu[0].checked);
    CHECK(r.overlay.menu[0].icon == "wave-sawtooth");
    r.release(d, 10, 10);
    r.overlay.choose("Sine");
    CHECK(d.index() == 2);
    CHECK(told == std::vector<int>{2});
    CHECK(d.hintText() == "Sine");

    r.click(d);
    r.overlay.choose("Sine");                    // the same one again
    CHECK(told.size() == 1);
    d.setIndex(0);
    CHECK(told.size() == 1);
    d.setIndex(-1);
    CHECK(d.index() == -1);
    CHECK(d.hintText().empty());
    r.settle();
}

TEST_CASE("a menu that outlives its dropdown does nothing") {
    Rig r;
    auto& d = r.add<Dropdown>(10, 10, 110, 26, std::vector<Dropdown::Option>{{"A"}, {"B"}});
    int told = 0;
    d.onChange = [&](int) { ++told; };
    r.click(d);
    r.remove(d);
    r.overlay.choose("B");
    CHECK(told == 0);
}

TEST_CASE("the wheel changes a dropdown only where that is wanted") {
    Rig r;
    auto& d = r.add<Dropdown>(10, 10, 110, 26, std::vector<Dropdown::Option>{{"A"}, {"B"}, {"C"}});
    std::vector<int> told;
    d.onChange = [&](int i) { told.push_back(i); };
    r.wheel(d, 10, 10, -1.0f);
    CHECK(d.index() == 0);
    CHECK(r.root.wheels == 1);                   // scrolls what is around it
    d.wheelChanges = true;
    r.wheel(d, 10, 10, -1.0f);
    CHECK(told == std::vector<int>{1});
    r.wheel(d, 10, 10, -5.0f);
    r.wheel(d, 10, 10, -1.0f);
    CHECK(told == std::vector<int>{1, 2});       // stops at the end
    r.wheel(d, 10, 10, 1.0f);
    CHECK(told.back() == 1);
    CHECK(r.root.wheels == 1);
}

TEST_CASE("a dropdown from the keyboard") {
    Rig r;
    auto& d = r.add<Dropdown>(10, 10, 110, 26, std::vector<Dropdown::Option>{{"A"}, {"B"}});
    d.enterFocus();
    CHECK(r.key(juce::KeyPress::downKey));
    CHECK(d.index() == 1);
    CHECK(r.key(juce::KeyPress::downKey));
    CHECK(d.index() == 1);
    CHECK(r.key(juce::KeyPress::returnKey));
    CHECK(r.overlay.isOpenFor(d));
}

TEST_CASE("a dropdown with a menu of its own") {
    Rig r;
    auto& d = r.add<Dropdown>(10, 10, 110, 26, std::vector<Dropdown::Option>{});
    int opened = 0;
    d.makeMenu = [&] {
        ++opened;
        MenuItem m;
        m.text = "Audio 1";
        return std::vector<MenuItem>{m};
    };
    d.setText({"Audio input", "音频输入"});
    CHECK(d.hintText() == "Audio input");
    r.click(d);
    CHECK(opened == 1);
    CHECK(r.overlay.has("Audio 1"));
    r.overlay.close();
    d.makeMenu = [] { return std::vector<MenuItem>(); };
    r.click(d);
    CHECK_FALSE(r.overlay.isOpenFor(d));         // an empty menu is none
}

TEST_CASE("the choices of a parameter become options") {
    const auto options = Dropdown::optionsOf(ParamSpec::choice("wave", "Wave", "波形", {"saw", "square"}, 0, {"锯齿", "方波"}));
    REQUIRE(options.size() == 2);
    CHECK(options[1].text == Caption{"square", "方波"});
    CHECK(Dropdown::optionsOf(ParamSpec::percent("mix", "Mix", "混合", 50)).empty());
}
