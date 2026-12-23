#include "Rig.h"

#include <cmath>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace bitlody;
using namespace bitlody::testing;
using Catch::Approx;

namespace {

ParamSpec mix() { return ParamSpec::percent("mix", "Mix", "混合", 30.0); }
ParamSpec cutoff() { return ParamSpec::freq("cutoff", "Cutoff", "截止", 20.0, 20000.0, 1000.0).tip("Frequencies above it are removed."); }
ParamSpec wave() { return ParamSpec::choice("wave", "Wave", "波形", {"saw", "square", "sine"}, 1, {"锯齿", "方波", "正弦"}); }

// Everything a control tells, in order.
struct Diary {
    explicit Diary(ValueControl& c) {
        c.onBegin = [this] { log.push_back("begin"); };
        c.onChange = [this](double v) {
            values.push_back(v);
            if (log.empty() || log.back() != "change") log.push_back("change");
        };
        c.onEnd = [this] { log.push_back("end"); };
    }
    std::vector<std::string> log;
    std::vector<double> values;
};

using Log = std::vector<std::string>;

}  // namespace

// ------------------------------------------------------------------------------------------ knob
TEST_CASE("dragging a knob up turns it up") {
    Rig r;
    auto& k = r.add<Knob>(100, 300, 48, 50, mix());
    Diary d(k);
    CHECK(k.value() == 30.0);
    r.press(k, 24, 20);
    CHECK(d.log.empty());                        // holding it is no change
    r.drag(k, 24, 0);                            // 20 of 200 units
    CHECK(k.value() == Approx(40.0));
    CHECK(d.values.size() == 1);
    CHECK(r.overlay.bubble == "40%");
    r.drag(k, 24, -300);
    CHECK(k.value() == 100.0);
    r.drag(k, 24, -290);                         // past the end: turning back works at once
    CHECK(k.value() == Approx(95.0));
    CHECK(d.log == Log{"begin", "change"});
    r.release(k, 24, -290);
    CHECK(d.log == Log{"begin", "change", "end"});
    CHECK(r.overlay.bubble.empty());
}

TEST_CASE("a click on a knob changes nothing") {
    Rig r;
    auto& k = r.add<Knob>(100, 300, 48, 50, mix());
    Diary d(k);
    r.click(k);
    CHECK(d.log.empty());
    CHECK(k.value() == 30.0);
}

TEST_CASE("Shift is ten times finer, without a jump when it comes and goes") {
    Rig r;
    auto& k = r.add<Knob>(100, 300, 48, 50, mix());
    r.press(k, 24, 20);
    r.drag(k, 24, 0, kShift);
    CHECK(k.value() == Approx(31.0));
    r.drag(k, 24, -20);
    CHECK(k.value() == Approx(41.0));
    r.drag(k, 24, -40, kShift);
    CHECK(k.value() == Approx(42.0));
    r.release(k, 24, -40);
}

TEST_CASE("the curve of the parameter decides") {
    Rig r;
    auto& k = r.add<Knob>(100, 300, 48, 50, cutoff());
    k.setValue(20.0);
    r.press(k, 24, 20);
    r.drag(k, 24, -80);                          // half of the way: half of the octaves
    CHECK(k.value() == Approx(std::sqrt(20.0 * 20000.0)));
    CHECK(k.valueText() == "632 Hz");
    r.release(k, 24, -80);
}

TEST_CASE("resetting") {
    Rig r;
    auto& k = r.add<Knob>(100, 300, 48, 50, mix());
    Diary d(k);
    k.setValue(80.0);
    r.click(k, 24, 20, {}, 2);
    CHECK(k.value() == 30.0);
    CHECK(d.log == Log{"begin", "change", "end"});
    for (const auto mods : {kCommand, kAlt}) {
        k.setValue(80.0);
        r.click(k, 24, 20, mods);
        CHECK(k.value() == 30.0);
    }
    d.log.clear();
    r.click(k, 24, 20, {}, 2);                   // it is there already
    CHECK(d.log.empty());
}

TEST_CASE("the wheel makes one gesture out of many notches") {
    Rig r;
    auto& k = r.add<Knob>(100, 300, 48, 50, mix());
    Diary d(k);
    r.wheel(k, 24, 20, 1.0f, kAlt);
    CHECK(k.value() == Approx(32.0));
    CHECK(r.overlay.bubble == "32%");
    r.run(0.3);
    r.wheel(k, 24, 20, 1.0f, kAlt);
    r.wheel(k, 24, 20, -1.0f, kAltShift);
    CHECK(k.value() == Approx(33.8));
    r.run(0.4);
    CHECK(d.log == Log{"begin", "change"});
    r.run(0.4);
    CHECK(d.log == Log{"begin", "change", "end"});
    CHECK(r.overlay.bubble.empty());
    CHECK(r.settle() < 120);
    CHECK(r.isIdle());

    r.wheel(k, 24, 20, 1.0f, kCommand);          // zoom, not for the knob
    CHECK(r.root.wheels == 1);
    CHECK(k.value() == Approx(33.8));
}

TEST_CASE("pressing ends a gesture of the wheel") {
    Rig r;
    auto& k = r.add<Knob>(100, 300, 48, 50, mix());
    Diary d(k);
    r.wheel(k, 24, 20, 1.0f, kAlt);
    r.press(k, 24, 20);
    CHECK(d.log == Log{"begin", "change", "end"});
    r.drag(k, 24, 10);
    r.release(k, 24, 10);
    CHECK(d.log == Log{"begin", "change", "end", "begin", "change", "end"});
}

TEST_CASE("only one control is being changed at a time") {
    Rig r;
    auto& a = r.add<Knob>(100, 300, 48, 50, mix());
    auto& b = r.add<Knob>(200, 300, 48, 50, mix());
    Diary first(a), second(b);
    r.wheel(a, 24, 20, 1.0f, kAlt);
    CHECK(first.log == Log{"begin", "change"});
    r.wheel(b, 24, 20, 1.0f, kAlt);
    CHECK(first.log == Log{"begin", "change", "end"});
    CHECK(second.log == Log{"begin", "change"});
    CHECK(r.overlay.bubble == "32%");
    r.run(1.0);
    CHECK(second.log.back() == "end");
    CHECK(first.log.size() == 3);
}

TEST_CASE("whole numbers and choices move in steps") {
    Rig r;
    auto& k = r.add<Knob>(100, 300, 48, 50, ParamSpec::whole("bars", "Bars", "小节", 1, 8, 4));
    Diary d(k);
    r.press(k, 24, 20);
    for (int y = 19; y > -150; --y) r.drag(k, 24, static_cast<float>(y));
    r.release(k, 24, -149);
    CHECK(d.values == std::vector<double>{5, 6, 7, 8});

    auto& c = r.add<Knob>(200, 300, 48, 50, wave());
    CHECK(c.valueText() == "square");
    r.wheel(c, 24, 20, 1.0f, kAlt);
    CHECK(c.value() == 2.0);
    r.wheel(c, 24, 20, 1.0f, kAlt);
    CHECK(c.value() == 2.0);
    r.wheel(c, 24, 20, -0.5f, kAlt);                   // a fine wheel: half a step does nothing yet
#if ! JUCE_MAC
    CHECK(c.value() == 2.0);
#endif
    r.wheel(c, 24, 20, -0.5f, kAlt);
    CHECK(c.value() < 2.0);
    r.ui.chinese = true;
    CHECK(c.valueText() == (c.value() == 1.0 ? "方波" : "锯齿"));
}

TEST_CASE("a signed value rests at its centre") {
    Rig r;
    auto& k = r.add<Knob>(100, 300, 48, 50, *mixerParam("pan"));
    k.setValue(-0.05);
    r.press(k, 24, 20);
    int zeros = 0;
    for (int y = 19; y >= 0; --y) {
        r.drag(k, 24, static_cast<float>(y));
        if (k.value() == 0.0) ++zeros;
    }
    r.release(k, 24, 0);
    CHECK(zeros >= 4);                           // easy to hit
    CHECK(k.value() > 0.05);                     // but not a trap

    k.setValue(-0.03);
    r.wheel(k, 24, 20, 1.0f, kAlt);
    CHECK(k.value() == 0.0);                     // the wheel does not skip it
    r.wheel(k, 24, 20, 1.0f, kAlt);
    CHECK(k.value() == Approx(0.04));
}

TEST_CASE("a knob can be turned in circles") {
    Rig r;
    r.session.settings().set("ui.knob_drag", "circular");
    auto& k = r.add<Knob>(100, 300, 60, 60, ParamSpec::percent("mix", "Mix", "混合", 0.0));
    k.showsLabel = false;
    r.press(k, 10, 50);                          // lower left
    r.drag(k, 10, 10);                           // upper left: 90 of 270 degrees
    CHECK(k.value() == Approx(100.0 / 3.0).margin(0.5));
    r.drag(k, 50, 10);
    r.drag(k, 50, 50);
    CHECK(k.value() == Approx(100.0).margin(0.5));
    r.release(k, 50, 50);
    r.session.settings().set("ui.knob_drag", "vertical");
}

TEST_CASE("values from outside glide in and never call back") {
    Rig r;
    auto& k = r.add<Knob>(100, 300, 48, 50, mix());
    Diary d(k);
    r.settle();
    k.setValue(90.0);
    CHECK(k.value() == 90.0);
    CHECK(d.log.empty());
    CHECK(r.settle() > 5);                       // on its way
    k.setValue(90.0);
    CHECK_FALSE(r.ui.frameRequested);            // nothing new
    k.setValue(1.0e9);
    CHECK(k.value() == 100.0);
    k.setValue(std::numeric_limits<double>::quiet_NaN());
    CHECK(k.value() == 30.0);
    r.settle();
}

TEST_CASE("a value that arrives while the knob is in the hand waits") {
    Rig r;
    auto& k = r.add<Knob>(100, 300, 48, 50, mix());
    r.press(k, 24, 20);
    r.drag(k, 24, 0);
    k.setValue(77.0);                            // an AI, for example
    CHECK(k.value() == Approx(40.0));
    r.drag(k, 24, -20);
    CHECK(k.value() == Approx(50.0));
    r.release(k, 24, -20);
    CHECK(k.value() == 77.0);
}

TEST_CASE("changing it from code is a gesture of its own") {
    Rig r;
    auto& k = r.add<Knob>(100, 300, 48, 50, mix());
    Diary d(k);
    k.change(55.0);
    k.change(55.0);
    CHECK(d.log == Log{"begin", "change", "end"});
    CHECK(d.values == std::vector<double>{55.0});
}

TEST_CASE("another parameter") {
    Rig r;
    auto& k = r.add<Knob>(100, 300, 48, 50, mix());
    CHECK(k.tooltip == "Mix");
    k.setSpec(cutoff());
    CHECK(k.value() == 1000.0);
    CHECK(k.tooltip == "Cutoff\nFrequencies above it are removed.");
    r.ui.chinese = true;
    r.ui.requestFrame();
    r.settle();
    CHECK(k.tooltip == "截止\nFrequencies above it are removed.");
    CHECK(k.hintText().find("截止  1.00 kHz") == 0);
}

TEST_CASE("disabled controls do not move") {
    Rig r;
    auto& k = r.add<Knob>(100, 300, 48, 50, mix());
    Diary d(k);
    k.setEnabled(false);
    r.press(k, 24, 20);
    r.drag(k, 24, -40);
    r.release(k, 24, -40);
    r.wheel(k, 24, 20, 1.0f, kAlt);
    CHECK(k.value() == 30.0);
    CHECK(r.root.wheels == 1);
    CHECK(d.log.empty());
}

// --------------------------------------------------------------------------- keyboard and typing
TEST_CASE("a knob from the keyboard") {
    Rig r;
    auto& k = r.add<Knob>(100, 300, 48, 50, mix());
    Diary d(k);
    k.enterFocus();
    CHECK(r.key(juce::KeyPress::upKey));
    CHECK(k.value() == Approx(32.0));
    CHECK(r.key(juce::KeyPress::leftKey, juce::ModifierKeys::shiftModifier));
    CHECK(k.value() == Approx(31.8));
    CHECK(r.key(juce::KeyPress::pageUpKey));
    CHECK(k.value() == Approx(51.8));
    r.run(0.8);
    CHECK(d.log == Log{"begin", "change", "end"});
    CHECK(r.key(juce::KeyPress::endKey));
    CHECK(k.value() == 100.0);
    CHECK(r.key(juce::KeyPress::homeKey));
    CHECK(k.value() == 0.0);
    CHECK(r.key(juce::KeyPress::deleteKey));
    CHECK(k.value() == 30.0);
    CHECK_FALSE(r.key('Z', juce::ModifierKeys::commandModifier));
}

TEST_CASE("typing a value into the popup") {
    Rig r;
    auto& k = r.add<Knob>(100, 300, 48, 50, cutoff());
    Diary d(k);
    k.enterFocus();
    r.type("2");                                 // begins right away
    REQUIRE(r.overlay.popup != nullptr);
    auto* box = dynamic_cast<TextField*>(r.input.findById("value_entry"));
    REQUIRE(box != nullptr);
    CHECK(box->text() == "2");
    r.type(".5khz");
    r.key(juce::KeyPress::returnKey);
    CHECK(k.value() == Approx(2500.0));
    CHECK(d.log == Log{"begin", "change", "end"});
    CHECK(r.overlay.popup == nullptr);

    k.typeValue();
    box = dynamic_cast<TextField*>(r.input.findById("value_entry"));
    REQUIRE(box != nullptr);
    CHECK(box->text() == "2.50 kHz");
    CHECK(box->selection() == std::pair{0, 8});  // the first key replaces it
    r.type("much");
    r.key(juce::KeyPress::returnKey);
    CHECK(box->isInvalid());
    CHECK(r.overlay.popup != nullptr);
    r.key(juce::KeyPress::backspaceKey);
    CHECK_FALSE(box->isInvalid());
    CHECK(k.value() == Approx(2500.0));
    r.overlay.close();
}

TEST_CASE("the popup outlives the knob") {
    Rig r;
    auto& k = r.add<Knob>(100, 300, 48, 50, mix());
    k.typeValue();
    r.remove(k);
    r.type("50");
    r.key(juce::KeyPress::returnKey);            // nobody to tell
    REQUIRE(r.overlay.popup != nullptr);
    CHECK(dynamic_cast<TextField&>(*r.input.findById("value_entry")).isInvalid());
}

TEST_CASE("the menu of a value") {
    Rig r;
    auto& k = r.add<Knob>(100, 300, 48, 50, mix());
    k.setValue(42.0);
    k.onMenuItems = [](std::vector<MenuItem>& items) {
        MenuItem m;
        m.text = "MIDI learn";
        items.push_back(std::move(m));
    };
    r.click(k, 24, 20, kRight);
    CHECK(r.overlay.has("MIDI learn"));
    r.overlay.choose("Copy value");
    CHECK(r.copied == "42%");
    r.click(k, 24, 20, kRight);
    r.overlay.choose("Reset to 30%");
    CHECK(k.value() == 30.0);
    r.copied = " 64 % ";
    r.click(k, 24, 20, kRight);
    r.overlay.choose("Paste value");
    CHECK(k.value() == 64.0);
    r.copied = "a poem";
    r.click(k, 24, 20, kRight);
    r.overlay.choose("Paste value");
    CHECK(k.value() == 64.0);

    auto& c = r.add<Knob>(200, 300, 48, 50, wave());
    c.enterFocus();
    r.key(juce::KeyPress::returnKey);            // names are picked, not typed
    r.overlay.choose("sine");
    CHECK(c.value() == 2.0);
}

// ---------------------------------------------------------------------------------- slider, fader
TEST_CASE("a slider jumps to the click and follows from there") {
    Rig r;
    auto& s = r.add<Slider>(100, 300, 112, 20, ParamSpec::percent("zoom", "Zoom", "缩放", 0.0));      // 6 + 100 + 6
    Diary d(s);
    r.press(s, 56, 10);
    CHECK(s.value() == Approx(50.0));
    r.drag(s, 81, 60);                           // only sideways counts
    CHECK(s.value() == Approx(75.0));
    r.drag(s, 500, 10);
    CHECK(s.value() == 100.0);
    r.drag(s, 81, 10);
    CHECK(s.value() == Approx(75.0));
    r.release(s, 81, 10);
    CHECK(d.log == Log{"begin", "change", "end"});

    r.settle();
    r.press(s, 84, 10);                          // on the grip, a little beside its middle: no jump
    CHECK(s.value() == Approx(75.0));
    r.drag(s, 74, 10);
    CHECK(s.value() == Approx(65.0));
    r.drag(s, 64, 10, kShift);
    CHECK(s.value() == Approx(64.0));
    r.drag(s, 54, 10);
    CHECK(s.value() == Approx(54.0));
    r.release(s, 54, 10);
}

TEST_CASE("pan catches the centre") {
    Rig r;
    auto& s = r.add<Slider>(100, 300, 112, 20, *mixerParam("pan"));
    s.setValue(-1.0);
    r.settle();
    r.press(s, 6, 10);
    r.drag(s, 54, 10);
    CHECK(s.value() == 0.0);
    r.drag(s, 60, 10);
    CHECK(s.value() == Approx(0.08));
    r.release(s, 60, 10);
}

TEST_CASE("a fader moves with the pointer") {
    Rig r;
    auto& f = r.add<Fader>(100, 300, 50, 218, *mixerParam("volume"));         // 200 units to go
    Diary d(f);
    CHECK(f.yOf(12.0) == Approx(9.0f));
    CHECK(f.yOf(-96.0) == Approx(209.0f));
    f.setValue(-20.0);
    const float start = f.yOf(-20.0);
    r.press(f, 25, 200);                         // far from the handle: it stays
    CHECK(d.log.empty());
    r.drag(f, 25, 210);
    CHECK(f.yOf(f.value()) == Approx(start + 10.0f).margin(0.01));
    r.drag(f, 25, 0);
    CHECK(f.value() == 12.0);
    r.release(f, 25, 0);
    CHECK(d.log == Log{"begin", "change", "end"});
    r.click(f, 25, 100, {}, 2);
    CHECK(f.value() == 0.0);
    CHECK(r.overlay.bubble.empty());
}

TEST_CASE("the fader rests at 0 dB") {
    Rig r;
    auto& f = r.add<Fader>(100, 300, 50, 218, *mixerParam("volume"));
    f.setValue(-3.0);
    r.press(f, 25, 100);
    int zeros = 0;
    for (int y = 99; y > 60; --y) {
        r.drag(f, 25, static_cast<float>(y));
        if (f.value() == 0.0) ++zeros;
    }
    r.release(f, 25, 61);
    CHECK(zeros >= 4);
    CHECK(f.value() > 1.0);
}

// ---------------------------------------------------------------------------------- number field
namespace {

NumberField& tempo(Rig& r) {
    auto& n = r.add<NumberField>(100, 300, 100, 26, ParamSpec::linear("tempo", "Tempo", "速度", 20.0, 400.0, 120.0, "BPM"));
    n.steps = {1.0, 0.01};
    n.format = [](double v) {
        const auto hundredths = static_cast<int>(std::lround(v * 100.0));
        const auto rest = std::to_string(hundredths % 100);
        return std::to_string(hundredths / 100) + "." + (rest.size() < 2 ? "0" : "") + rest;
    };
    return n;
}

}  // namespace

TEST_CASE("every part of a number has its own step") {
    Rig r;
    auto& n = tempo(r);
    CHECK(n.valueText() == "120.00");
    r.wheel(n, 35, 13, 1.0f, kAlt);                    // over the 120
    CHECK(n.value() == Approx(121.0));
    r.wheel(n, 65, 13, 1.0f, kAlt);                    // over the decimals
    CHECK(n.value() == Approx(121.01));
    r.wheel(n, 35, 13, -1.0f, kAltShift);           // Shift: the finer one
    CHECK(n.value() == Approx(121.0));
    CHECK(n.valueText() == "121.00");

    r.press(n, 35, 13);
    r.drag(n, 35, 1);                            // 4 units per step
    r.drag(n, 35, -11);
    r.drag(n, 95, -11);                          // it went upwards first: sideways means nothing now
    r.release(n, 95, -11);
    CHECK(n.value() == Approx(127.0));
}

TEST_CASE("a number can be dragged sideways, too") {
    Rig r;
    auto& n = tempo(r);
    Diary d(n);
    r.press(n, 35, 13);
    r.drag(n, 40, 13);
    r.drag(n, 80, 14);
    r.release(n, 80, 14);
    CHECK(n.value() == Approx(131.0));
    CHECK(d.log == Log{"begin", "change", "end"});
}

TEST_CASE("a double click types the number") {
    Rig r;
    auto& n = tempo(r);
    n.id = "tempo";
    Diary d(n);
    CHECK_FALSE(n.isTyping());
    r.click(n, 35, 13, {}, 2);
    CHECK(n.isTyping());
    REQUIRE(r.input.findById("tempo.entry") != nullptr);
    CHECK(r.overlay.popup == nullptr);
    r.type("96");
    r.key(juce::KeyPress::returnKey);
    CHECK_FALSE(n.isTyping());
    CHECK(n.value() == 96.0);
    CHECK(d.log == Log{"begin", "change", "end"});

    r.click(n, 35, 13, {}, 2);
    r.type("fast");
    r.key(juce::KeyPress::returnKey);
    CHECK(n.isTyping());                         // red, and waits for something better
    r.key(juce::KeyPress::escapeKey);
    CHECK_FALSE(n.isTyping());
    CHECK(n.value() == 96.0);

    n.enterFocus();
    r.type("1");                                 // a digit begins in the field as well
    CHECK(n.isTyping());
    r.type("44");
    auto& other = r.add<Button>(300, 300, 60, 26, Caption{"Other"});
    r.click(other);                              // leaving the field takes it over
    r.run(0.1);
    CHECK(n.value() == 144.0);
    CHECK_FALSE(n.isTyping());

    n.typeValue();
    r.type("quick");
    r.click(other);
    r.run(0.1);
    CHECK_FALSE(n.isTyping());                   // nothing to make of it
    CHECK(n.value() == 144.0);
}

TEST_CASE("the unit is shown or not") {
    Rig r;
    auto& n = r.add<NumberField>(100, 300, 100, 26, ParamSpec::linear("tempo", "Tempo", "速度", 20.0, 400.0, 120.0, "BPM"));
    n.id = "n";
    n.showsUnit = false;
    n.typeValue();
    CHECK(dynamic_cast<TextField&>(*r.input.findById("n.entry")).text() == "120");
}

TEST_CASE("a number field without steps works like a knob") {
    Rig r;
    auto& n = r.add<NumberField>(100, 300, 100, 26, mix());
    r.press(n, 50, 13);
    r.drag(n, 50, 9);
    r.drag(n, 50, -7);
    r.release(n, 50, -7);
    CHECK(n.value() == Approx(40.0));
    r.wheel(n, 50, 13, 1.0f, kAlt);
    CHECK(n.value() == Approx(42.0));
}

// ------------------------------------------------------------------------------------- appearance
TEST_CASE("live values and learning keep the picture moving only as long as needed") {
    Rig r;
    auto& k = r.add<Knob>(100, 300, 48, 50, mix());
    r.settle();
    k.setLive(50.0);
    CHECK(r.ui.frameRequested);
    r.settle();
    k.setLive(50.0);
    CHECK_FALSE(r.ui.frameRequested);
    k.setLive({});
    CHECK(r.ui.frameRequested);
    r.settle();

    k.setLearning(true);
    r.run(0.5);
    CHECK(r.ui.frameRequested);                  // pulses
    k.setLearning(false);
    r.settle();
    r.ui.reducedMotion = true;
    k.setLearning(true);
    r.settle();
    CHECK(r.isIdle());                           // only lit
}

TEST_CASE("the wheel scrolls the page also over a knob, and turns the knob only with Alt") {
    Rig r;
    auto& view = r.add<ScrollView>(0, 0, 300, 200);
    auto sheet = std::make_unique<View>(r.ui);
    sheet->setSize(300, 1000);
    Knob k(r.ui, mix());
    k.setBounds(100, 90, 60, 60);
    sheet->addAndMakeVisible(k);
    view.setContent(std::move(sheet));
    r.settle();
    const auto at = [&] { return r.root.getLocalPoint(&k, juce::Point<float>(30.0f, 30.0f)); };
    const float before = at().y;
    r.wheel(k, 30, 30, -1.0f);
    r.frame();
    CHECK(view.isScrolling());
    r.settle();
    CHECK_FALSE(view.isScrolling());
    CHECK(at().y < before - 20.0f);
    CHECK(k.value() == 30.0);
    REQUIRE(at().y > 0.0f);
    const float now = at().y;
    r.wheel(k, 30, 30, 1.0f, kAlt);
    r.settle();
    CHECK(k.value() == Approx(32.0));
    CHECK(at().y == now);
    k.setVisible(false);
}

TEST_CASE("the wheel and the keys lead out of silence") {
    Rig r;
    auto& f = r.add<Fader>(100, 300, 30, 200, *mixerParam("volume"));
    f.setValue(f.spec().min);
    r.wheel(f, 15, 100, 1.0f, kAlt);
    CHECK(f.value() > -60.0);
    CHECK(f.value() < -40.0);
    f.setValue(f.spec().min);
    r.settle();
    r.wheel(f, 15, 100, -1.0f, kAlt);
    CHECK(f.value() == f.spec().min);
}
